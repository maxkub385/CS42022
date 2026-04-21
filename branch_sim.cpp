#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <memory>

#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include "json.hpp"
using json = nlohmann::json;

static inline bool is_pow2(std::size_t x) { return x && ((x & (x - 1)) == 0); }
static inline unsigned log2_pow2(std::size_t x) { unsigned s = 0; while (x > 1) { x >>= 1; ++s; } return s; }

static inline std::uint64_t parse_hex(const char* p, const char* end) {
    std::uint64_t v = 0;
    while (p < end) {
        unsigned char c = (unsigned char)*p;
        if      (c >= '0' && c <= '9') v = (v << 4) | (c - '0');
        else if (c >= 'a' && c <= 'f') v = (v << 4) | (10 + c - 'a');
        else if (c >= 'A' && c <= 'F') v = (v << 4) | (10 + c - 'A');
        else break;
        ++p;
    }
    return v;
}

struct BranchRecord {
    std::uint64_t pc;
    std::uint64_t target;
    char kind;
    bool direct;
    bool conditional;
    bool taken;
};

// Trace reader using mmap. Parses each line and passes it to the callback.
template <class Fn>
static void read_trace(const char* path, Fn&& fn) {
    int fd = ::open(path, O_RDONLY);
    if (fd < 0) { std::cerr << "error: cannot open trace file\n"; std::exit(1); }

    struct stat st{};
    if (::fstat(fd, &st) != 0) { ::close(fd); std::exit(1); }
    if (st.st_size == 0) { ::close(fd); return; }

    void* mapped = ::mmap(nullptr, (std::size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mapped == MAP_FAILED) { ::close(fd); std::exit(1); }

    const char* p = (const char*)mapped;
    const char* end = p + (std::size_t)st.st_size;

    while (p < end) {
        const char* nl = (const char*)std::memchr(p, '\n', (std::size_t)(end - p));
        const char* le = nl ? nl : end;

        if (le - p < 10) { p = nl ? (nl + 1) : end; continue; }

        const char* fields[6];
        const char* field_ends[6];
        int nf = 0;
        const char* fp = p;

        while (nf < 6 && fp < le) {
            while (fp < le && *fp == ' ') ++fp;
            if (fp >= le) break;
            fields[nf] = fp;
            while (fp < le && *fp != ' ') ++fp;
            field_ends[nf] = fp;
            ++nf;
        }

        if (nf == 6) {
            BranchRecord rec;
            rec.pc         = parse_hex(fields[0], field_ends[0]);
            rec.target     = parse_hex(fields[1], field_ends[1]);
            rec.kind       = *fields[2];
            rec.direct     = (*fields[3] == '1');
            rec.conditional = (*fields[4] == '1');
            rec.taken      = (*fields[5] == '1');
            fn(rec);
        }

        p = nl ? (nl + 1) : end;
    }

    ::munmap(mapped, (std::size_t)st.st_size);
    ::close(fd);
}

static std::vector<BranchRecord> load_trace(const char* path) {
    std::vector<BranchRecord> trace;
    read_trace(path, [&](const BranchRecord& rec) { trace.push_back(rec); });
    return trace;
}

class Predictor {
public:
    virtual ~Predictor() = default;
    virtual std::string name() const = 0;
    virtual void reset() = 0;
    virtual bool predict_and_update(const BranchRecord& rec) = 0;

    std::pair<std::uint64_t, std::uint64_t> run(const std::vector<BranchRecord>& trace) {
        reset();
        std::uint64_t correct = 0, total = 0;
        for (const auto& rec : trace) {
            if (predict_and_update(rec)) ++correct;
            ++total;
        }
        return {correct, total};
    }
};

// Always predicts taken.
class AlwaysTaken : public Predictor {
public:
    std::string name() const override { return "always_taken"; }
    void reset() override {}
    bool predict_and_update(const BranchRecord& rec) override { return rec.taken; }
};

// Standard 2-bit saturating counter predictor. Smith (1981).
class TwoBit : public Predictor {
public:
    explicit TwoBit(std::size_t table_size)
        : table_size_(table_size), mask_(table_size - 1)
    {
        if (!is_pow2(table_size_) || table_size_ == 0) {
            std::cerr << "error: two-bit table size must be a power of two\n";
            std::exit(1);
        }
        counters_.assign(table_size_, 1);
    }

    std::string name() const override { return "two_bit_" + std::to_string(table_size_); }
    void reset() override { std::fill(counters_.begin(), counters_.end(), 1); }

    bool predict_and_update(const BranchRecord& rec) override {
        const std::size_t idx = (std::size_t)(rec.pc & mask_);
        std::uint8_t& ctr = counters_[idx];

        const bool prediction = (ctr >= 2);
        const bool correct = (prediction == rec.taken);

        if (rec.taken) { if (ctr < 3) ++ctr; }
        else           { if (ctr > 0) --ctr; }

        return correct;
    }

private:
    std::size_t table_size_;
    std::size_t mask_;
    std::vector<std::uint8_t> counters_;
};

// Gshare predictor. McFarling (1993).
// Indexes counter table by XOR-ing PC with global history register.
class Gshare : public Predictor {
public:
    explicit Gshare(std::size_t table_size)
        : table_size_(table_size),
          mask_(table_size - 1),
          history_mask_(table_size - 1)
    {
        if (!is_pow2(table_size_) || table_size_ == 0) {
            std::cerr << "error: gshare table size must be a power of two\n";
            std::exit(1);
        }
        counters_.assign(table_size_, 1);
        ghr_ = 0;
    }

    std::string name() const override { return "gshare_" + std::to_string(table_size_); }

    void reset() override {
        std::fill(counters_.begin(), counters_.end(), 1);
        ghr_ = 0;
    }

    bool predict_and_update(const BranchRecord& rec) override {
        const std::size_t idx = (std::size_t)((rec.pc ^ ghr_) & mask_);
        std::uint8_t& ctr = counters_[idx];

        const bool prediction = (ctr >= 2);
        const bool correct = (prediction == rec.taken);

        if (rec.taken) { if (ctr < 3) ++ctr; }
        else           { if (ctr > 0) --ctr; }

        ghr_ = ((ghr_ << 1) | (rec.taken ? 1ULL : 0ULL)) & history_mask_;
        return correct;
    }

private:
    std::size_t table_size_;
    std::size_t mask_;
    std::uint64_t history_mask_;
    std::uint64_t ghr_ = 0;
    std::vector<std::uint8_t> counters_;
};

// Agbias predictor. Ramirez, Larriba-Pey & Valero (2001).
// Two agree-scheme predictors (Sprangle et al., 1997) with gshare indexing:
// a small one for easy (biased) branches, a larger one for hard (unbiased).
// Shared GHR is only updated for hard branches.
class Agbias : public Predictor {
public:
    explicit Agbias(std::size_t hard_table_size, double threshold = 0.95)
        : hard_size_(hard_table_size),
          hard_mask_(hard_table_size - 1),
          hard_history_mask_(hard_table_size - 1),
          easy_size_(2048),
          easy_mask_(2048 - 1),
          easy_history_mask_(2048 - 1),
          threshold_(threshold)
    {
        if (!is_pow2(hard_size_) || hard_size_ == 0) {
            std::cerr << "error: agbias hard table size must be a power of two\n";
            std::exit(1);
        }
        hard_counters_.assign(hard_size_, 1);
        easy_counters_.assign(easy_size_, 1);
        ghr_ = 0;
    }

    std::string name() const override { return "agbias_" + std::to_string(hard_size_); }

    void reset() override {
        std::fill(hard_counters_.begin(), hard_counters_.end(), 1);
        std::fill(easy_counters_.begin(), easy_counters_.end(), 1);
        ghr_ = 0;
    }

    void build_profile(const std::vector<BranchRecord>& trace) {
        std::unordered_map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> counts;
        for (const auto& rec : trace) {
            auto& entry = counts[rec.pc];
            if (rec.taken) ++entry.first;
            else           ++entry.second;
        }

        profile_.clear();
        for (const auto& [pc, tc] : counts) {
            const std::uint64_t total = tc.first + tc.second;
            if (total == 0) continue;

            const double taken_ratio = (double)tc.first / (double)total;
            BranchProfile bp;
            bp.bias_taken = (taken_ratio >= 0.5);
            bp.easy = (taken_ratio >= threshold_ || taken_ratio <= (1.0 - threshold_));
            profile_[pc] = bp;
        }
    }

    bool predict_and_update(const BranchRecord& rec) override {
        auto it = profile_.find(rec.pc);

        bool bias_taken = true;
        bool easy = false;
        if (it != profile_.end()) {
            bias_taken = it->second.bias_taken;
            easy = it->second.easy;
        }

        // Counter predicts agree/disagree with profiled bias.
        bool prediction;
        if (easy) {
            const std::size_t idx = (std::size_t)((rec.pc ^ ghr_) & easy_mask_);
            std::uint8_t& ctr = easy_counters_[idx];

            prediction = (ctr >= 2) ? bias_taken : !bias_taken;

            const bool actual_agrees = (rec.taken == bias_taken);
            if (actual_agrees) { if (ctr < 3) ++ctr; }
            else               { if (ctr > 0) --ctr; }
        } else {
            const std::size_t idx = (std::size_t)((rec.pc ^ ghr_) & hard_mask_);
            std::uint8_t& ctr = hard_counters_[idx];

            prediction = (ctr >= 2) ? bias_taken : !bias_taken;

            const bool actual_agrees = (rec.taken == bias_taken);
            if (actual_agrees) { if (ctr < 3) ++ctr; }
            else               { if (ctr > 0) --ctr; }

            ghr_ = ((ghr_ << 1) | (rec.taken ? 1ULL : 0ULL)) & hard_history_mask_;
        }

        return (prediction == rec.taken);
    }

private:
    struct BranchProfile {
        bool bias_taken = true;
        bool easy = false;
    };

    std::size_t hard_size_;
    std::size_t hard_mask_;
    std::uint64_t hard_history_mask_;
    std::vector<std::uint8_t> hard_counters_;

    // Easy predictor wiht 2048 entries
    std::size_t easy_size_;
    std::size_t easy_mask_;
    std::uint64_t easy_history_mask_;
    std::vector<std::uint8_t> easy_counters_;

    std::uint64_t ghr_ = 0;
    double threshold_;
    std::unordered_map<std::uint64_t, BranchProfile> profile_;
};


int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    if (argc != 3) {
        std::cerr << "usage: " << argv[0] << " <config.json> <trace-file>\n";
        return 1;
    }

    json cfg;
    {
        std::ifstream cf(argv[1]);
        if (!cf) { std::cerr << "error: cannot open config file\n"; return 1; }
        cf >> cfg;
    }

    if (!cfg.contains("predictors") || !cfg["predictors"].is_array() || cfg["predictors"].empty()) {
        std::cerr << "error: config must contain a non-empty 'predictors' array\n";
        return 1;
    }

    std::vector<std::unique_ptr<Predictor>> predictors;
    bool has_profiled = false;

    for (const auto& pc : cfg["predictors"]) {
        const std::string type = pc["type"];

        if (type == "always_taken") {
            predictors.push_back(std::make_unique<AlwaysTaken>());
        } else if (type == "two_bit") {
            const std::size_t ts = pc.value("table_size", (std::size_t)1024);
            predictors.push_back(std::make_unique<TwoBit>(ts));
        } else if (type == "gshare") {
            const std::size_t ts = pc.value("table_size", (std::size_t)4096);
            predictors.push_back(std::make_unique<Gshare>(ts));
        } else if (type == "agbias") {
            has_profiled = true;
            const std::size_t ts = pc.value("table_size", (std::size_t)1024);
            const double thresh = pc.value("threshold", 0.95);
            predictors.push_back(std::make_unique<Agbias>(ts, thresh));
        } else {
            std::cerr << "error: unknown predictor type '" << type << "'\n";
            return 1;
        }
    }

    const std::vector<BranchRecord> trace = load_trace(argv[2]);

    if (trace.empty()) {
        std::cerr << "warning: no branches found in trace\n";
    }

    if (has_profiled) {
        for (auto& pred : predictors) {
            Agbias* ap = dynamic_cast<Agbias*>(pred.get());
            if (ap) ap->build_profile(trace);
        }
    }

    json out;
    out["trace_file"] = argv[2];
    out["total_branches"] = trace.size();
    out["predictors"] = json::array();

    for (auto& pred : predictors) {
        auto [correct, total] = pred->run(trace);
        const std::uint64_t mispredictions = total - correct;
        const double misprediction_rate = (total > 0)
            ? (double)mispredictions / (double)total * 100.0
            : 0.0;

        out["predictors"].push_back({
            {"name",               pred->name()},
            {"predictions",        total},
            {"correct",            correct},
            {"mispredictions",     mispredictions},
            {"misprediction_rate", misprediction_rate}
        });
    }

    std::cout << out.dump(2) << "\n";
    return 0;
}
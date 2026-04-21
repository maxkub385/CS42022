import json
import os
import sys

import matplotlib
matplotlib.use("Agg")  
import matplotlib.pyplot as plt
import matplotlib.ticker as mticker



RESULTS_DIR = "./results"
PLOTS_DIR = "./plots"

TRACES = ["gcc", "exchange2", "povray", "xz"]

TRACE_LABELS = {
    "gcc":       "gcc (compiler)",
    "exchange2": "exchange2 (Sudoku solver)",
    "povray":    "povray (ray tracer)",
    "xz":        "xz (compression)",
}

TABLE_SIZES = [512, 1024, 2048, 4096]

COLOURS = {
    "always_taken":     "#d62728",   
    "two_bit":          "#2176ae",   
    "gshare":           "#e07a2f",   
    "agbias":           "#2ca02c",   
}

def load_results():

    data = {}
    for trace in TRACES:
        path = os.path.join(RESULTS_DIR, f"{trace}.json")
        if not os.path.exists(path):
            print(f"warning: {path} not found, skipping {trace}")
            continue
        with open(path) as f:
            data[trace] = json.load(f)
    return data


def get_rate(result, predictor_name):

    for p in result["predictors"]:
        if p["name"] == predictor_name:
            return p["misprediction_rate"]
    return None

def plot_mispred_vs_tablesize(data):

    fig, axes = plt.subplots(2, 2, figsize=(10, 8), sharex=True)
    axes = axes.flatten()

    for idx, trace in enumerate(TRACES):
        if trace not in data:
            continue
        ax = axes[idx]
        result = data[trace]

        two_bit_rates = [get_rate(result, f"two_bit_{s}") for s in TABLE_SIZES]
        gshare_rates  = [get_rate(result, f"gshare_{s}") for s in TABLE_SIZES]
        agbias_rates  = [get_rate(result, f"agbias_{s}") for s in TABLE_SIZES]

        
        ax.plot(TABLE_SIZES, two_bit_rates, "o-", color=COLOURS["two_bit"],
                linewidth=2, markersize=6, label="2-bit")
        ax.plot(TABLE_SIZES, gshare_rates, "s-", color=COLOURS["gshare"],
                linewidth=2, markersize=6, label="Gshare")
        ax.plot(TABLE_SIZES, agbias_rates, "D-", color=COLOURS["agbias"],
                linewidth=2, markersize=6, label="Agbias")

        at_rate  = get_rate(result, "always_taken")

        ax.axhline(y=at_rate, color=COLOURS["always_taken"], linestyle="--",
                    linewidth=1.5, label="Always taken")

        ax.set_title(TRACE_LABELS.get(trace, trace), fontsize=11)
        ax.set_ylabel("Misprediction rate (%)")
        ax.set_xscale("log", base=2)
        ax.xaxis.set_major_formatter(mticker.ScalarFormatter())
        ax.set_xticks(TABLE_SIZES)
        ax.set_xlim(400, 5200)
        ax.grid(True, alpha=0.3)

        
        if idx == 0:
            ax.legend(fontsize=8, loc="upper right")

    
    for ax in axes[2:]:
        ax.set_xlabel("Table entries")

    fig.suptitle("Misprediction Rate vs Table Size", fontsize=13, y=0.98)
    fig.tight_layout(rect=[0, 0, 1, 0.95])

    path = os.path.join(PLOTS_DIR, "mispred_vs_tablesize.png")
    fig.savefig(path, dpi=300, bbox_inches="tight")
    print(f"  saved {path}")
    plt.close(fig)

def plot_grouped_bar(data):    
    predictor_keys = [
        ("always_taken",     "Always\ntaken"),
        ("two_bit_512",      "2-bit\n512"),
        ("two_bit_1024",     "2-bit\n1024"),
        ("two_bit_2048",     "2-bit\n2048"),
        ("two_bit_4096",     "2-bit\n4096"),
        ("gshare_512",       "Gshare\n512"),
        ("gshare_1024",      "Gshare\n1024"),
        ("gshare_2048",      "Gshare\n2048"),
        ("gshare_4096",      "Gshare\n4096"),
        ("agbias_512",       "Agbias\n512"),
        ("agbias_1024",      "Agbias\n1024"),
        ("agbias_2048",      "Agbias\n2048"),
        ("agbias_4096",      "Agbias\n4096"),
    ]

    def colour_for(key):
        if key.startswith("always_t"):   return COLOURS["always_taken"]
        if key.startswith("two_bit"):    return COLOURS["two_bit"]
        if key.startswith("gshare"):     return COLOURS["gshare"]
        if key.startswith("agbias"):     return COLOURS["agbias"]
        return "#333333"

    fig, axes = plt.subplots(2, 2, figsize=(14, 9))
    axes = axes.flatten()

    for idx, trace in enumerate(TRACES):
        if trace not in data:
            continue
        ax = axes[idx]
        result = data[trace]

        rates  = [get_rate(result, k) for k, _ in predictor_keys]
        labels = [lab for _, lab in predictor_keys]
        colours = [colour_for(k) for k, _ in predictor_keys]

        bars = ax.bar(range(len(rates)), rates, color=colours, edgecolor="white",
                       linewidth=0.5)
        ax.set_xticks(range(len(rates)))
        ax.set_xticklabels(labels, fontsize=6, ha="center")
        ax.set_ylabel("Misprediction rate (%)")
        ax.set_title(TRACE_LABELS.get(trace, trace), fontsize=11)
        ax.grid(True, axis="y", alpha=0.3)

        
        for bar, rate in zip(bars, rates):
            if rate is not None:
                ax.text(bar.get_x() + bar.get_width() / 2, bar.get_height() + 0.3,
                        f"{rate:.1f}", ha="center", va="bottom", fontsize=6)

    fig.suptitle("Misprediction Rates by Predictor and Trace", fontsize=13, y=0.98)
    fig.tight_layout(rect=[0, 0, 1, 0.95])

    path = os.path.join(PLOTS_DIR, "grouped_bar.png")
    fig.savefig(path, dpi=300, bbox_inches="tight")
    print(f"  saved {path}")
    plt.close(fig)





def plot_cross_trace(data):
    predictors = [
        ("always_taken",  "Always taken",   COLOURS["always_taken"]),
        ("two_bit_4096",  "2-bit (4096)",   COLOURS["two_bit"]),
        ("gshare_4096",   "Gshare (4096)",  COLOURS["gshare"]),
        ("agbias_4096",   "Agbias (4096)",  COLOURS["agbias"]),
    ]

    fig, ax = plt.subplots(figsize=(9, 5))

    n_traces = len(TRACES)
    n_preds  = len(predictors)
    bar_width = 0.18
    x_base = range(n_traces)

    for i, (pkey, plabel, pcol) in enumerate(predictors):
        rates = []
        for trace in TRACES:
            if trace in data:
                rates.append(get_rate(data[trace], pkey))
            else:
                rates.append(0)
        x_pos = [x + i * bar_width for x in x_base]
        bars = ax.bar(x_pos, rates, bar_width, label=plabel, color=pcol,
                       edgecolor="white", linewidth=0.5)
        for bar, rate in zip(bars, rates):
            if rate is not None and rate > 0:
                ax.text(bar.get_x() + bar.get_width() / 2, bar.get_height() + 0.3,
                        f"{rate:.1f}", ha="center", va="bottom", fontsize=8)

    ax.set_xticks([x + bar_width * (n_preds - 1) / 2 for x in x_base])
    ax.set_xticklabels([TRACE_LABELS.get(t, t) for t in TRACES], fontsize=9)
    ax.set_ylabel("Misprediction rate (%)")
    ax.set_title("Cross-Trace Comparison (4096-entry table)", fontsize=13)
    ax.legend(fontsize=9)
    ax.grid(True, axis="y", alpha=0.3)

    fig.tight_layout()

    path = os.path.join(PLOTS_DIR, "cross_trace.png")
    fig.savefig(path, dpi=300, bbox_inches="tight")
    print(f"  saved {path}")
    plt.close(fig)

def main():
    os.makedirs(PLOTS_DIR, exist_ok=True)

    print("Loading results...")
    data = load_results()

    if not data:
        print("error: no result files found in", RESULTS_DIR)
        sys.exit(1)

    print(f"Loaded {len(data)} trace(s): {', '.join(data.keys())}")
    print()
    print("Generating plots...")
    plot_mispred_vs_tablesize(data)
    plot_grouped_bar(data)
    plot_cross_trace(data)
    print()
    print(f"All plots saved to {PLOTS_DIR}/")


if __name__ == "__main__":
    main()
#!/bin/bash

PREDICTOR="./my-branch-predictor"
CONFIG="./config.json"
RESULTS_DIR="./results"
CUT_DIR="./traces_cut"

SKIP_LINES=1000000

TAKE_LINES=10000000

TRACES=(
    "gcc.out"
    "exchange2.out"
    "povray.out"
    "xz.out"
)

if [[ ! -x "$PREDICTOR" ]]; then
    echo "error: $PREDICTOR not found or not executable. Run 'make' first."
    exit 1
fi

if [[ ! -f "$CONFIG" ]]; then
    echo "error: $CONFIG not found."
    exit 1
fi

for trace in "${TRACES[@]}"; do
    if [[ ! -f "$trace" ]]; then
        echo "error: trace file '$trace' not found in current directory."
        exit 1
    fi
done

mkdir -p "$RESULTS_DIR"
mkdir -p "$CUT_DIR"


echo "=== Cutting traces ==="
for trace in "${TRACES[@]}"; do
    name="${trace%.out}"
    cut_file="$CUT_DIR/${name}.cut"

    if [[ -f "$cut_file" ]]; then
        echo "  $name: already cut, skipping."
        continue
    fi

    echo -n "  $name: cutting $TAKE_LINES lines (skipping first $SKIP_LINES)... "
    tail -n "+$((SKIP_LINES + 1))" "$trace" | head -n "$TAKE_LINES" > "$cut_file"
    actual=$(wc -l < "$cut_file")
    echo "done ($actual lines)."
done


echo ""
echo "=== Running experiments ==="
for trace in "${TRACES[@]}"; do
    name="${trace%.out}"
    cut_file="$CUT_DIR/${name}.cut"
    result_file="$RESULTS_DIR/${name}.json"

    echo -n "  $name: running predictor... "
    start_time=$(date +%s)
    "$PREDICTOR" "$CONFIG" "$cut_file" > "$result_file"
    end_time=$(date +%s)
    elapsed=$((end_time - start_time))
    echo "done (${elapsed}s)."
done


echo ""
echo "=== Results Summary ==="
echo ""
printf "%-20s %-25s %10s %12s %10s\n" "Trace" "Predictor" "Correct" "Mispred" "Rate (%)"
printf "%-20s %-25s %10s %12s %10s\n" "-----" "---------" "-------" "-------" "--------"

python3 -c "
import json, os, glob

print(f\"{'Trace':<20} {'Predictor':<25} {'Correct':>10} {'Mispred':>12} {'Rate (%)':>10}\")
print(f\"{'-----':<20} {'---------':<25} {'-------':>10} {'-------':>12} {'--------':>10}\")

for f in sorted(glob.glob('$RESULTS_DIR/*.json')):
    name = os.path.splitext(os.path.basename(f))[0]
    data = json.load(open(f))
    for p in data['predictors']:
        print(f\"{name:<20} {p['name']:<25} {p['correct']:>10} {p['mispredictions']:>12} {p['misprediction_rate']:>10.2f}\")
    print()
"

echo "Full JSON results saved to $RESULTS_DIR/"
echo "Cut traces saved to $CUT_DIR/"
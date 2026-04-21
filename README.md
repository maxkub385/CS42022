## Compilation
    make

## Usage
    ./my-branch-predictor <config.json> <trace-file>

## Example
    ./my-branch-predictor config.json trace.out

## Run experiment
    ./run.sh

    Cuts the trace files to traces of 10 milion lines and runs each predictor on the trace to obtain misprediction data

## Generate plots
    python plot.py

## Dependencies
    - json.hpp (included)
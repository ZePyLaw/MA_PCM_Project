#!/usr/bin/env bash
# Speed-up / efficiency measurements. Run it on the Xeon Phi, alone on
# the machine (check `who` and `uptime` first), inside tmux or nohup.
#
# Usage: scripts/bench.sh <file.tsp> <cities> [reps] [step] [max_threads]
#   reps         repetitions per point, sequential included (default 3)
#   step         thread step: 1, step, 2*step, ... max (default 16)
#   max_threads  default: number of CPUs (256 on the Xeon Phi)
# Environment:
#   DEPTH=3 BOUND=global MERGE=queued PIN=0   options of the parallel runs
#   EXPECTED=<length>   skip nothing, but check against this length
#   OUT=<dir>           output directory (default results/<date>-...)
#
# Protocol:
#   - reference = DirectTaskRunner (tsp -m direct), same binary, so same
#     compilation options; repeated `reps` times;
#   - parallel runs: thread counts in arithmetic progression, plus 1;
#     all (threads, rep) runs are executed in a random order, so that a
#     slow drift of the machine does not look like an effect of the
#     thread count;
#   - each run checks its length against the sequential one (tsp -e);
#   - the environment (CPU, compiler, flags, kernel, NUMA) is logged.
# Output: $OUT/runs.csv, $OUT/env.txt, $OUT/summary.dat and the PDF plots.

set -euo pipefail
cd "$(dirname "$0")/.."

FILE=${1:?usage: scripts/bench.sh <file.tsp> <cities> [reps] [step] [max_threads]}
N=${2:?cities missing}
REPS=${3:-3}
STEP=${4:-16}
MAX=${5:-$(nproc)}
DEPTH=${DEPTH:-3}
BOUND=${BOUND:-global}
MERGE=${MERGE:-queued}
PIN=${PIN:-0}
OUT=${OUT:-results/$(date +%Y%m%d-%H%M%S)-$(hostname -s)-n$N-d$DEPTH-$BOUND-$MERGE}

mkdir -p "$OUT"
make -s all
TSP=./build/tsp
PINOPT=""
[[ "$PIN" == 1 ]] && PINOPT="-p"

{
	echo "date: $(date -Is)"
	echo "host: $(hostname)"
	echo "kernel: $(uname -a)"
	echo "build: $(make -s print-flags)"
	echo "command: $0 $*"
	echo "options: file=$FILE cities=$N reps=$REPS step=$STEP max=$MAX depth=$DEPTH bound=$BOUND merge=$MERGE pin=$PIN"
	echo "--- users / load"
	who || true
	uptime || true
	echo "--- lscpu"
	lscpu 2>/dev/null || grep -m1 'model name' /proc/cpuinfo
	echo "--- numactl -H"
	numactl -H 2>/dev/null || echo "(numactl not available)"
} > "$OUT/env.txt"

CSV="$OUT/runs.csv"
$TSP -H > "$CSV"
run_id=0
append() { # replaces the rep column by a global run number
	run_id=$((run_id + 1))
	awk -F, -v OFS=, -v r="$run_id" '$1=="csv"{$10=r; print}' >> "$CSV"
}

echo "== sequential reference ($REPS runs)"
EXPECTED=${EXPECTED:-}
for r in $(seq 1 "$REPS"); do
	line=$($TSP "$FILE" -n "$N" -m direct -q ${EXPECTED:+-e "$EXPECTED"})
	echo "$line" | append
	[[ -z "$EXPECTED" ]] && EXPECTED=$(echo "$line" | cut -d, -f12)
	echo "  run $r: $(echo "$line" | cut -d, -f11) s, length $(echo "$line" | cut -d, -f12)"
done

THREADS="1 $(seq "$STEP" "$STEP" "$MAX" | tr '\n' ' ')"
PLAN=$(for t in $THREADS; do for r in $(seq 1 "$REPS"); do echo "$t"; done; done | shuf)
TOTAL=$(echo "$PLAN" | wc -l)
echo "== parallel: threads {$THREADS}, $REPS reps each, $TOTAL runs in random order"
i=0
for t in $PLAN; do
	i=$((i + 1))
	line=$($TSP "$FILE" -n "$N" -m parallel -t "$t" -d "$DEPTH" -b "$BOUND" \
		-g "$MERGE" -e "$EXPECTED" $PINOPT -q)
	echo "$line" | append
	echo "  [$i/$TOTAL] $t threads: $(echo "$line" | cut -d, -f11) s ($(echo "$line" | cut -d, -f13))"
done

scripts/summarize.sh "$CSV" > "$OUT/summary.dat"
echo "== summary ($OUT/summary.dat)"
cat "$OUT/summary.dat"
if command -v gnuplot >/dev/null; then
	gnuplot -e "datafile='$OUT/summary.dat'; outprefix='$OUT/'" scripts/plot.gp
	echo "plots: $OUT/speedup.pdf $OUT/efficiency.pdf"
else
	echo "gnuplot not found: run scripts/plot.gp elsewhere"
fi

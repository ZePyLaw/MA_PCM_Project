#!/usr/bin/env bash
# Bottleneck analysis: profiled parallel runs (tsp -P) for several
# thread counts, depths and pinning modes, plus a build WITHOUT the
# 64-byte alignment of TSPTask (false sharing test).
#
# Usage: scripts/profile.sh <file.tsp> <cities> "<threads>" "<depths>" [reps=1]
#   e.g. scripts/profile.sh data/dj38.tsp 15 "1 64 128 256" "4 5" 1
# Environment: PINS="0 1" (pinning modes), ALIGNS="64 8" (TSPTask
#   alignment builds), BOUND, MERGE.
# Output: results/profile-<date>/{prof.csv, workers-*.csv, table.txt}
#   prof.csv     one line per run (see profile_header() in src/main.cpp)
#   workers-*    one line per worker and run (timeline of each thread)
#   table.txt    readable table, printed at the end
# The profiled runs read the clock a few times per task: use them to
# understand, not as the reference times of the report.

set -euo pipefail
cd "$(dirname "$0")/.."
FILE=${1:?usage: scripts/profile.sh <file.tsp> <cities> "<threads>" "<depths>" [reps]}
N=${2:?}; THREADS=${3:?}; DEPTHS=${4:?}; REPS=${5:-1}
PINS=${PINS:-"0 1"}; ALIGNS=${ALIGNS:-"64 8"}
BOUND=${BOUND:-global}; MERGE=${MERGE:-queued}
OUT=${OUT:-results/profile-$(date +%Y%m%d-%H%M%S)-$(hostname -s)-n$N}
mkdir -p "$OUT"

for a in $ALIGNS; do
	make -s BUILD="build/align$a" DEFS="-DPCM_TASK_ALIGN=$a" "build/align$a/tsp"
done
first_align=${ALIGNS%% *}
TSP0=./build/align$first_align/tsp
"$TSP0" "$FILE" -n "$N" -m direct -q > "$OUT/direct.csv"
EXPECTED=$(cut -d, -f12 "$OUT/direct.csv")
SEQ=$(cut -d, -f11 "$OUT/direct.csv")
echo "sequential: $SEQ s, length $EXPECTED" | tee "$OUT/table.txt"

PROF="$OUT/prof.csv"
rm -f "$PROF"
for a in $ALIGNS; do for p in $PINS; do for d in $DEPTHS; do for t in $THREADS; do
	for r in $(seq 1 "$REPS"); do
		PINOPT=""; [[ "$p" == 1 ]] && PINOPT="-p"
		res=$(./build/align$a/tsp "$FILE" -n "$N" -m parallel -t "$t" -d "$d" -b "$BOUND" \
			-g "$MERGE" -e "$EXPECTED" $PINOPT -P "$OUT/workers-a$a-p$p-d$d-t$t-r$r.csv" -q)
		[[ -f "$PROF" ]] || echo "align,$(echo "$res" | grep '^prof,threads'),check" > "$PROF"
		check=$(echo "$res" | grep '^csv,' | cut -d, -f13)
		echo "$a,$(echo "$res" | grep '^prof,' | grep -v '^prof,threads'),$check" >> "$PROF"
		echo "  align $a pin $p depth $d threads $t: $(echo "$res" | grep '^csv,' | cut -d, -f11) s ($check)"
	done
done; done; done; done

# readable table
# prof.csv columns: 1 align, 2 "prof", 3 threads, 4 depth, 5 pin, 6 wall, 7 startup%,
# 8 busy%, 9 middle%, 10 tail%, 11 split%, 12 solve%, 13 push%, 14 merge%,
# 15 complete%, 16 spawn_ms, 17 first_ms, 18 imbalance, 19 retries/task,
# 20 empty/thread, 21 Mnodes/s, 22 check
{
	echo
	printf '%5s %7s %3s %5s %8s %7s %8s %6s %7s %6s %7s %8s %8s %9s %10s %8s %s\n' \
		align threads pin depth wall_s speedup startup% busy% middle% tail% solve% spawn_ms first_ms imbalance retry/task Mnodes/s check
	awk -F, -v seq="$SEQ" 'NR > 1 {
		printf "%5s %7s %3s %5s %8.3f %7.1f %8.1f %6.1f %7.1f %6.1f %7.1f %8.1f %8.1f %9.2f %10.3f %8.2f %s\n",
			$1, $3, $5, $4, $6, seq / $6, $7, $8, $9, $10, $12, $16, $17, $18, $19, $21, $22
	}' "$PROF"
} | tee -a "$OUT/table.txt"
echo "files: $OUT"

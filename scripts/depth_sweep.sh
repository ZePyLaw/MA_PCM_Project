#!/usr/bin/env bash
# Measures the effect of the split depth (task size) for a few thread counts.
#
# Usage: scripts/depth_sweep.sh <file.tsp> <cities> <expected> "<depths>" "<threads>" [reps=3]
#   e.g. scripts/depth_sweep.sh data/dj38.tsp 16 6656 "1 2 3 4 5 6" "64 128 256" 3
# Environment: BOUND, MERGE, PIN as in bench.sh.
# Prints: depth threads t_median t_min t_max tasks_median   and writes the raw CSV.

set -euo pipefail
cd "$(dirname "$0")/.."
FILE=${1:?usage}; N=${2:?}; EXPECTED=${3:?}; DEPTHS=${4:?}; THREADS=${5:?}; REPS=${6:-3}
BOUND=${BOUND:-global}; MERGE=${MERGE:-queued}; PIN=${PIN:-0}
OUT=${OUT:-results/depth-$(date +%Y%m%d-%H%M%S)-$(hostname -s)-n$N}
mkdir -p "$OUT"
make -s all
PINOPT=""; [[ "$PIN" == 1 ]] && PINOPT="-p"
CSV="$OUT/depth.csv"
./build/tsp -H > "$CSV"
PLAN=$(for d in $DEPTHS; do for t in $THREADS; do for r in $(seq 1 "$REPS"); do echo "$d:$t"; done; done; done | shuf)
for p in $PLAN; do
	d=${p%%:*}; t=${p##*:}
	./build/tsp "$FILE" -n "$N" -m parallel -t "$t" -d "$d" -b "$BOUND" -g "$MERGE" \
		-e "$EXPECTED" $PINOPT -q >> "$CSV"
done
echo "# depth threads t_median t_min t_max tasks_median" | tee "$OUT/depth.dat"
awk -F, '
function med(a, n,   i, j, t) { for (i = 2; i <= n; i++) { t = a[i]; for (j = i - 1; j >= 1 && a[j] > t; j--) a[j+1] = a[j]; a[j+1] = t }
	return (n % 2) ? a[(n+1)/2] : (a[n/2] + a[n/2+1]) / 2 }
$1 == "csv" && $2 == "parallel" { k = $6 " " $5; n = ++c[k]; tm[k, n] = $11; tk[k, n] = $15; keys[k] = 1 }
END { for (k in keys) { n = c[k]; mn = 1e300; mx = 0
	for (i = 1; i <= n; i++) { a[i] = tm[k, i]; b[i] = tk[k, i]; if (a[i] < mn) mn = a[i]; if (a[i] > mx) mx = a[i] }
	printf "%s %.6f %.6f %.6f %.0f\n", k, med(a, n), mn, mx, med(b, n) } }' "$CSV" | sort -n -k1,1 -k2,2 | tee -a "$OUT/depth.dat"

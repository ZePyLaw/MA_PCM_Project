#!/usr/bin/env bash
# Finds the problem size: runs the sequential reference (DirectTaskRunner)
# for N = first, first+1, ... until one run takes more than max seconds.
# The consigne asks for 10 to 15 minutes on the Xeon Phi.
#
# Usage: scripts/calibrate.sh <file.tsp> <first_n> [max_seconds=900]

set -euo pipefail
cd "$(dirname "$0")/.."
FILE=${1:?usage: scripts/calibrate.sh <file.tsp> <first_n> [max_seconds]}
N=${2:?first_n missing}
MAX=${3:-900}
make -s all
echo "# $(make -s print-flags)"
echo "# cities time_s length nodes"
while (( N <= 32 )); do
	line=$(./build/tsp "$FILE" -n "$N" -m direct -q)
	t=$(echo "$line" | cut -d, -f11)
	echo "$N $t $(echo "$line" | cut -d, -f12) $(echo "$line" | cut -d, -f14)"
	awk -v t="$t" -v m="$MAX" 'BEGIN { exit !(t > m) }' && break
	N=$((N + 1))
done

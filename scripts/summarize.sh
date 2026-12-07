#!/usr/bin/env bash
# Summarises a runs.csv produced by bench.sh (or by tsp -q).
#
# Usage: scripts/summarize.sh runs.csv > summary.dat
#
# The sequential time Tseq is the MEDIAN of the `direct` runs.
# For each thread count of the `parallel` runs, prints:
#   threads runs t_median t_min t_max
#   speedup speedup_low speedup_high      (Tseq / t_median, / t_max, / t_min)
#   efficiency eff_low eff_high           (speed-up / threads)
#   nodes_median                          (explored nodes, to compare the work)
#   bad                                   (runs whose length was wrong)
# Portable awk (no gawk extension).

set -euo pipefail
CSV=${1:?usage: scripts/summarize.sh runs.csv}

awk -F, '
function median(a, n,    i, j, t) {
	for (i = 2; i <= n; i++) {            # insertion sort
		t = a[i]
		for (j = i - 1; j >= 1 && a[j] > t; j--) a[j + 1] = a[j]
		a[j + 1] = t
	}
	return (n % 2) ? a[(n + 1) / 2] : (a[n / 2] + a[n / 2 + 1]) / 2
}
$1 != "csv" { next }
$2 == "direct" { seq[++ns] = $11; next }
$2 == "parallel" {
	t = $5 + 0
	k = ++cnt[t]
	time[t, k] = $11 + 0
	nodes[t, k] = $14 + 0
	if ($13 == "MISMATCH") bad[t]++
	if (!(t in seen)) { seen[t] = 1; order[++nt] = t }
}
END {
	if (ns == 0) { print "no direct run in the file" > "/dev/stderr"; exit 1 }
	tseq = median(seq, ns)
	printf "# Tseq (median of %d direct runs) = %.6f s\n", ns, tseq
	printf "# threads runs t_median t_min t_max speedup sp_low sp_high efficiency eff_low eff_high nodes_median bad\n"
	# thread counts in increasing order
	for (i = 2; i <= nt; i++) {
		v = order[i]
		for (j = i - 1; j >= 1 && order[j] > v; j--) order[j + 1] = order[j]
		order[j + 1] = v
	}
	for (i = 1; i <= nt; i++) {
		t = order[i]; n = cnt[t]
		mn = 1e300; mx = 0
		for (k = 1; k <= n; k++) {
			a[k] = time[t, k]; b[k] = nodes[t, k]
			if (a[k] < mn) mn = a[k]
			if (a[k] > mx) mx = a[k]
		}
		med = median(a, n); nmed = median(b, n)
		printf "%d %d %.6f %.6f %.6f %.4f %.4f %.4f %.4f %.4f %.4f %.0f %d\n",
			t, n, med, mn, mx,
			tseq / med, tseq / mx, tseq / mn,
			tseq / med / t, tseq / mx / t, tseq / mn / t,
			nmed, bad[t] + 0
	}
}' "$CSV"

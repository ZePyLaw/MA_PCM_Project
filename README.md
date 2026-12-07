# MA-PCM — TSP par branch-and-bound parallèle (structure lock-free)

Résultats : [result.md](result.md) (résumé) et
[result_detailed.md](result_detailed.md) (détails).

## Prérequis

Linux (ou WSL), GCC avec C++20, `make`. `gnuplot` seulement pour les graphes.

```bash
sudo apt install -y build-essential gnuplot   # Ubuntu / WSL
```

## Compiler et lancer tous les tests

```bash
./do-it              # compile (-O3), tests unitaires, vérifications TSP de bout en bout
./do-it --sanitize   # en plus : ThreadSanitizer et AddressSanitizer/UBSan
```

`do-it` s'arrête au premier échec et affiche `do-it: ALL TESTS PASSED` si tout passe.

## Commandes une par une

```bash
make                 # compile build/tsp et les tests
make test            # tests unitaires : test_stack, test_runner, test_intvecsort
make tsan-test       # tests sous ThreadSanitizer (build/tsan/)
make asan-test       # tests sous AddressSanitizer + UBSan (build/asan/)
make aba-demo        # test_stack SANS le compteur anti-ABA : doit échouer
make reference       # programmes séquentiels fournis (reference/tsptask-v4)
make clean
```

## Lancer le TSP

```bash
./build/tsp data/dj38.tsp -n 14                    # direct + partitionné + parallèle, comparés
./build/tsp data/dj38.tsp -n 15 -m direct          # séquentiel de référence seul
./build/tsp data/dj38.tsp -n 15 -m parallel -t 64 -d 4 -e 3171
```

| Option | Rôle (défaut) |
|---|---|
| `-n N` | garder les N premières villes (toutes, max 32) |
| `-m MODE` | `direct`, `partitioned`, `parallel` ou `all` (`all`) |
| `-t T` | nombre de threads (threads matériels) |
| `-d D` | profondeur de découpe en tâches (3) |
| `-b B` | borne `global` ou par `thread` (`global`) |
| `-g G` | merge `queued` (pris dans la pile) ou `inline` (`queued`) |
| `-e L` | longueur attendue : chaque exécution est vérifiée |
| `-r R` | répétitions (1) |
| `-p` | épingler le thread i sur le i-ème CPU |
| `-P FILE` | profilage : ligne `prof` (où part le temps) + une ligne par thread dans FILE (`-` = résumé seul) |
| `-q` / `-H` | seulement les lignes CSV / afficher l'en-tête CSV |

Code de sortie : 0 = correct, 2 = mauvaise longueur, 1 = erreur.

## Mesures (sur le Xeon Phi, machine réservée)

```bash
scripts/calibrate.sh data/dj38.tsp 15                     # trouve N pour 10 à 15 min en séquentiel
scripts/depth_sweep.sh data/dj38.tsp 15 3171 "3 4 5 6" "64 128 256" 3
scripts/bench.sh data/dj38.tsp 17 3 16 256                # speed-up : 1, 16, 32 … 256 threads, 3 répétitions
DEPTH=4 BOUND=thread scripts/bench.sh data/dj38.tsp 17    # mêmes mesures avec une borne par thread
scripts/profile.sh data/dj38.tsp 15 "16 64 128 256" "4 5"  # goulots : démarrage, calcul, attente, contention
```

Les runs profilés lisent l'horloge plusieurs fois par tâche : ils servent
à comprendre, pas à produire les temps de référence du rapport.

`bench.sh` écrit dans `results/<date>-…/` : `runs.csv`, `env.txt`,
`summary.dat`, puis `speedup.pdf` et `efficiency.pdf` si gnuplot est présent.
Sinon, générer les graphes ailleurs :

```bash
gnuplot -e "datafile='results/X/summary.dat'; outprefix='results/X/'" scripts/plot.gp
```

## Machine distante (phi-2)

Configuration SSH : voir la consigne. Le proxy utilise l'utilisateur
`pasin-pcm-2026`.

```bash
rsync -az --exclude build/ --exclude .git/ --exclude results/ ./ phi-2.maas:MA_PCM_Project/
ssh phi-2.maas 'cd MA_PCM_Project && ./do-it'
ssh phi-2.maas                     # puis lancer les mesures dans tmux
rsync -az phi-2.maas:MA_PCM_Project/results/ results/   # récupérer les résultats
```

Avant de mesurer : `who` et `uptime` pour vérifier qu'on est seul sur la machine.

## Organisation du code

| Fichier | Rôle |
|---|---|
| `src/tagged_index_stack.hpp` | pile de Treiber lock-free, tête = [tag 32 bits, index 32 bits] (anti-ABA) |
| `src/work_pool.hpp` | structure partagée : pile des tâches prêtes, frames recyclées, fermeture (terminaison) |
| `src/parallel_task_runner.hpp` | pool de threads, découpe, `merge()` unique après toutes les sous-tâches |
| `src/tsptask.hpp` | TSPTask : borne atomique globale ou par thread, sans mutex, allocateur `thread_local` |
| `src/intvecsorttask.hpp` | tri d'exemple, rendu thread-safe |
| `src/main.cpp` | programme `tsp` et ses options |
| `tests/` | tests de la pile, du runner, du tri parallèle |
| `scripts/` | calibration, balayage de profondeur, benchmark, résumé, graphes |

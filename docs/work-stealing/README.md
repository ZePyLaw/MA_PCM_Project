# MA-PCM — Journal des optimisations work-stealing (Chase–Lev)

**Campagnes : 8–10 décembre 2026 · Machine : `phi-2` (Intel Xeon Phi 7230)**\
**Dépôt de travail :** `MA_PCM_WorkStealing` · branche `feature/alex-work-stealing` · base `origin/feat/maxime` (`61c843a`) ; implémentation Chase–Lev commitée sous `a214da2`.\
**Objectif :** comparer la pile centrale optimisée par Maxime (`-m parallel`) à une répartition par *work-stealing* (`-m stealing`), et atteindre un speed-up de **×100** de façon répétable.

> **Statut : résultats expérimentaux.** Le code passe les tests fonctionnels présentés ci-dessous, mais cela ne remplace ni une preuve de correction concurrente ni les campagnes finales exigées par l'énoncé. Les trois références séquentielles (15, 16 et 17 villes) ne disposent ici que d'**une mesure chacune**. La réservation exclusive de `phi-2` pendant chaque campagne n'a pas été confirmée dans les traces conservées.

Ce dossier complète le [`README.md` principal](../../README.md) et le [`result.md` de Maxime](../../result.md) **sans les remplacer**. Les figures sont des fichiers PNG locaux, visibles directement sur GitHub et dans VS Code lorsque le ZIP est extrait en conservant l'arborescence.

[Expériences complémentaires du 10 décembre](EXPERIMENTS_2026-12-10.md)

## 1. Résumé des résultats

| Instance | Configuration | Mesure | Temps parallèle | Speed-up estimé | Vérification |
|---|---|---|---:|---:|---|
| 15 villes, `dj38` | Maxime, pile centrale, 128 threads, profondeur 4 | 1 essai (historique) | ≈ 0,72 s | ≈ **×58,2** (rapporté) | Voir `result.md` |
| 15 villes, `dj38` | Chase–Lev, 128 threads, profondeur 5 | **médiane de 5** | **0,514856 s** | **×81,25** | 5/5 `ok` |
| 15 villes, `dj38` | Chase–Lev, 256 threads, profondeur 5 | **médiane de 5** | **0,472147 s** | **×88,60** | 5/5 `ok` |
| 16 villes, `dj38` | Pile centrale, 256 threads, profondeur 5 | 1 essai | 2,647240 s | ×76,68 | `ok` |
| 16 villes, `dj38` | Chase–Lev, 256 threads, profondeur 5, sans pinning | **médiane de 5** | **2,116720 s** | **×95,90** | 5/5 `ok` |
| 16 villes, `dj38` | Chase–Lev, 256 threads, profondeur 5, avec pinning | **médiane de 5** | **2,132620 s** | **×95,18** | 5/5 `ok` |
| 16 villes, `dj38` | Chase–Lev, 256 threads, profondeur 6, `queued` | **médiane de 5** | **2,047970 s** | **×99,12** | 5/5 `ok` |
| **17 villes, `dj38`** | **Chase–Lev, 256 threads, profondeur 6, `queued`** | **médiane de 5** | **9,798130 s** | **×102,08** | **5/5 `ok`** |

**Références du `DirectTaskRunner` :** 15 villes = **41,83 s** (Maxime), 16 villes = **202,986 s**, 17 villes = **1000,23 s** (16 min 40 s, un essai). Le speed-up est calculé comme `temps_direct / temps_parallèle`. Les vitesses entre **deux tailles de TSP différentes ne sont pas directement comparables** pour isoler l'effet de l'ordonnanceur.

### Notre progression observée

![Progression jusqu'au franchissement de x100, différentes instances et profondeurs](figures/12_milestones_x100.png)

La figure historique des premières étapes reste disponible : [`06_progression.png`](figures/06_progression.png).

**Lecture correcte du graphique :** ces colonnes illustrent les meilleurs résultats obtenus à différentes étapes, avec des paramètres qui changent (villes, threads, profondeur, nombre de répétitions). Il **ne faut pas** attribuer toute leur progression à Chase–Lev ni lire la figure comme un essai contrôlé.

## 2. Ce qui a changé dans l'architecture

### Base développée par Maxime (préservée)

- `src/work_pool.hpp` : réserve et recycle les frames par indices, avec caches locaux et échanges par lots.
- `src/tagged_index_stack.hpp` : pile centrale atomique à indices et version pour limiter le risque ABA.
- `src/tsptask.hpp` et `src/worker_context.hpp` : calcul *branch-and-bound*, borne de meilleure distance globale atomique, état / meilleure solution par worker.
- `src/parallel_task_runner.hpp` : exécution `split()` / `solve()` / `merge()`, détection de terminaison par les frames, pool de threads, backoff et profilage.
- Scripts de benchmarks et tests existants.

### Apport expérimental : distribution Chase–Lev

- `src/chase_lev_deque.hpp` : **une deque bornée par worker** (8 192 entrées), propriétaire au bas (`push_bottom` / `pop_bottom`), autres workers au haut (`steal_top`).
- Le mode `-m stealing` laisse normalement chaque thread traiter ses propres tâches, puis tente des vols sur les deques d'autres threads s'il n'a plus de travail.
- Le CAS intervient notamment lorsqu'on vole ou lorsque le propriétaire et un voleur se disputent la dernière tâche.
- **Repli sur la pile centrale existante** lorsqu'une deque est pleine ; la tâche racine entre également via cette pile. Ce n'est donc pas une implémentation « 100 % deques locales ».
- `-m parallel` reste disponible et inchangé dans son principe afin d'effectuer les comparaisons **A/B dans le même exécutable**.
- Les frames, la borne globale et les garanties attendues de `merge()` sont conservées. Les colonnes de profilage CAS de la pile centrale **ne comptabilisent pas directement les vols Chase–Lev**.

**Point de vigilance :** la correction des ordres mémoire, des vols concurrents, de l'ABA et de la réutilisation des frames doit faire l'objet d'une revue approfondie. Le fait qu'un test ou un sanitizer réussisse ne prouve pas la sûreté de toutes les interleavings possibles.

## 3. Tests de correction réalisés

| Environnement | Test | Résultat |
|---|---|---|
| WSL2 Ubuntu | `make -j8 all` | Compilation avec GCC C++20 `-O3` : OK |
| WSL2 Ubuntu | `make test-stealing` | Test deque : **100 000 jobs reçus, 0 erreur** ; test runner : **PASSED** |
| WSL2 Ubuntu | Test runner artificiel | Arbres irrégulier, large, chaîne profonde et racine sans enfants ; 1, 2, 3, 8, 16, 32, 64 workers ; politiques `queued` et `inline` |
| WSL2 Ubuntu | TSP 11 villes (8 threads, profondeur 5) | Distance optimale **3014** dans les deux modes |
| `phi-2` | `make -j8 all` + `make test-stealing` | Compilation et tests **PASSED** |
| `phi-2` | TSP 11 villes | Distance optimale **3014**, y compris en mode `stealing` |
| `phi-2` | TSP 15 villes | Distance **3171** ; une partie des premiers essais n'utilisait pas `-e` et affichait `na` malgré cette distance |
| `phi-2` | TSP 16 villes | Distance **3226** ; essais de pinning, merge et profondeur 6 vérifiés `ok` |
| `phi-2` | TSP 17 villes | Distance **3249**, calcul direct terminé et cinq exécutions Chase–Lev, profondeur 6, 256 threads, toutes `ok` |

À ne pas confondre : compilation réussie et tests fonctionnels ne suffisent pas à qualifier l'ordonnanceur de production. Les nouvelles deques doivent notamment être éprouvées avec des tests intensifs et des outils de vérification appropriés.

## 4. Historique des expériences

### 4.1. Premier contrôle : 11 villes, 8 threads

En WSL2, un essai par mode à profondeur 5 donnait 0,0189104 s (`parallel`) contre 0,00684627 s (`stealing`) ; il s'agissait d'une **mesure exploratoire sur un autre environnement**, non utilisable comme référence Xeon Phi.

Sur `phi-2`, cinq essais par mode, `dj11.tsp`, profondeur 5, 8 threads :

| Indicateur | Pile centrale | Chase–Lev |
|---|---:|---:|
| Temps médian | 0,0364877 s | **0,0219718 s** |
| Min–max | 0,0359442–0,0419110 s | 0,0189898–0,0232089 s |
| Rapport des médianes | — | **×1,66** en faveur de Chase–Lev |
| Distance (5/5) | 3014 | 3014 |

Sur une instance aussi petite, la variabilité du système et le lancement des threads peuvent dominer. **Ce n'est pas notre mesure de speed-up finale.** Données : [`n11_8threads_5_repetitions.csv`](data/n11_8threads_5_repetitions.csv).

### 4.2. 15 villes : profondeur de découpe et contention

**Référence séquentielle historique : 41,83 s.** À 128 threads, mêmes options `global` + `queued`, comparaisons sur une seule exécution par point :

| Profondeur | Pile centrale | Chase–Lev | Gain relatif observé de Chase–Lev |
|---:|---:|---:|---:|
| 4 | 0,730904 s | **0,591580 s** | ×1,24 |
| 5 | 0,939605 s | **0,510874 s** | ×1,84 |

![Pile centrale contre Chase-Lev à 128 threads, profondeurs 4 et 5](figures/03_n15_128_comparaison.png)

**Interprétation :** la pile centrale devient plus lente lorsqu'on crée beaucoup plus de tâches à profondeur 5. Chase–Lev semble mieux tolérer cette granularité. Une partie du gain peut aussi venir d'un **ordre de visite différent** dans le branch-and-bound et donc d'un nombre de nœuds explorés différent ; ce n'est pas une mesure isolée de contention.

Au même moment, à 256 threads, `stealing` donne 0,774745 s à profondeur 4 contre **0,473633 s** à profondeur 5 (un essai par point). On choisit donc la profondeur 5 pour une première série répétée.

### 4.3. 15 villes : montée en charge (5 répétitions)

Mode Chase–Lev, profondeur 5, borne globale, merge `queued`, pas de pinning. Les **15 essais renvoient `ok` et 3171**.

| Threads | Min (s) | Médiane (s) | Max (s) | Speed-up estimé | Efficacité estimée |
|---:|---:|---:|---:|---:|---:|
| 128 | 0,509636 | **0,514856** | 0,520140 | ×81,25 | 63,5 % |
| 192 | 0,488986 | **0,493564** | 0,495848 | ×84,75 | 44,1 % |
| 256 | 0,465779 | **0,472147** | 0,475030 | ×88,60 | 34,6 % |

![Speed-up 15 villes en fonction des threads, avec référence idéale](figures/01_n15_speedup.png)

![Temps médian et dispersion 15 villes](figures/02_n15_temps.png)

![Efficacité selon le nombre de threads pour 15 villes](figures/07_n15_efficacite.png)

**Interprétation :** le temps diminue encore en passant de 128 à 256 threads, mais le gain reste limité à environ 8,3 % ; l'efficacité baisse parce que le nombre de threads double. Le problème de 15 villes ne prend que 41,83 s en direct et n'est pas assez grand pour les mesures finales spécifiées par l'énoncé.

Données : [`n15_chase_lev_5_repetitions.csv`](data/n15_chase_lev_5_repetitions.csv).

### 4.4. 16 villes : premier test grandeur supérieure

Référence `DirectTaskRunner`, même machine `phi-2` : **202,986 s**, circuit optimal **3226**, environ **739,6 millions de nœuds**. Une seule exécution séquentielle. La taille 16 reste en dessous des **10 à 15 minutes** demandées pour l'instance finale.

À 256 threads, profondeur 5, sans pinning, premier essai par mode :

| Mode | Temps | Speed-up estimé | Nœuds explorés | Optimum |
|---|---:|---:|---:|---:|
| Pile centrale | 2,647240 s | ×76,68 | 802 534 505 | 3226 `ok` |
| **Chase–Lev** | **2,130640 s** | **×95,27** | 708 019 690 | 3226 `ok` |

**Gain end-to-end :** environ ×1,24 sur cette paire de mesures, avec **environ 11,8 % de nœuds en moins** pour Chase–Lev. L'effet du scheduler ne peut donc pas être séparé de l'effet de l'élagage dans cette comparaison.

### 4.5. 16 villes : pinning CPU, 5 répétitions par configuration

Commande : 256 threads, profondeur 5, borne globale, merge `queued`, `-e 3226`, mode `stealing`. Les modes **sans** `-p` et **avec** `-p` sont alternés, cinq fois chacun. Les dix résultats valent `3226` et sont marqués `ok`.

| Essai | Sans pinning (s) | Avec pinning (s) |
|---:|---:|---:|
| 1 | 2,097730 | 2,154420 |
| 2 | 2,116720 | 2,145210 |
| 3 | 2,197750 | **2,073460** |
| 4 | 2,101670 | 2,089670 |
| 5 | 2,153410 | 2,132620 |
| **Médiane** | **2,116720** | 2,132620 |
| Min–max | 2,097730–2,197750 | 2,073460–2,154420 |
| Speed-up sur médiane | **×95,90** | ×95,18 |

![Évolution des durées sur les cinq essais avec et sans pinning](figures/05_n16_pinning_repetitions.png)

![Comparaison des speed-ups sur 16 villes](figures/04_n16_comparaison.png)

Le pinning produit le **meilleur temps isolé**, 2,073460 s (×97,90), mais sa **médiane est légèrement moins bonne** : +0,75 % de temps par rapport au mode sans pinning. Dans ces conditions, **aucun bénéfice médian du pinning n'est démontré** ; l'écart est petit face à la dispersion observée.

L'objectif ×100 correspondrait à **2,029860 s** avec cette référence séquentielle. Le temps médian sans pinning devrait diminuer d'environ **4,10 %** pour atteindre ce seuil. Ce sont des estimations, jusqu'à ce que la référence directe soit répétée et le protocole final verrouillé.

Données : [`n16_256_pinning_5_repetitions.csv`](data/n16_256_pinning_5_repetitions.csv).

### 4.6. 16 villes : politique de merge (`queued` / `inline`)

Test de deux politiques de `merge()` avec Chase–Lev, 256 threads, profondeur 5, borne globale, sans pinning. Cinq essais par politique, en alternance ; toutes les distances valent **3226** (`ok`).

| Politique | Min (s) | Médiane (s) | Max (s) | Speed-up estimé |
|---|---:|---:|---:|---:|
| **`queued`** | 2,07945 | **2,11701** | 2,16116 | ×95,88 |
| `inline` | 2,09007 | 2,12252 | 2,18760 | ×95,64 |

![Les cinq essais de merge queued et inline](figures/11_n16_merge.png)

**Décision :** écart médian d'environ **0,26 %**, inférieur aux fluctuations entre essais ; aucun bénéfice clair de `inline`. Nous conservons `queued`. La politique `inline` exécute directement le merge du parent après le dernier enfant ; `queued` le remet dans l'ordonnanceur. Le gain éventuel dépend du type de tâche, et pas uniquement du nombre de merges.

Données : [`n16_256_merge_5_repetitions.csv`](data/n16_256_merge_5_repetitions.csv).

### 4.7. 16 villes : profondeur 5 contre 6

Paramètres communs : Chase–Lev, 256 threads, borne globale, merge `queued`, pas de pinning. Cinq essais par profondeur, tous **3226** et `ok`. Le groupe à profondeur 5 reprend les cinq essais sans pinning du test de pinning (campagne précédente) ; ces groupes ne sont pas des essais appariés simultanés.

| Profondeur | Médiane (s) | Min–max (s) | Speed-up estimé | Tâches (ordre de grandeur) |
|---:|---:|---:|---:|---:|
| 5 | 2,11672 | 2,09773–2,19775 | ×95,90 | ≈ 306 000 |
| **6** | **2,04797** | **2,03370–2,05352** | **×99,12** | ≈ 2 203 000 |

![Temps médians et speedups de 16 villes aux profondeurs 5 et 6](figures/10_n16_profondeur.png)

**Interprétation :** à profondeur 6, le temps médian diminue d'environ **3,25 %** alors que le nombre de jobs augmente d'un facteur **≈ 7,2**. La granularité plus fine semble aider l'équilibrage ; cela ne signifie pas que créer davantage de jobs est toujours préférable. Le coût de création, de vol et de gestion de frames augmente aussi.

Données : [`n16_256_depth6_5_repetitions.csv`](data/n16_256_depth6_5_repetitions.csv) et [`n16_256_pinning_5_repetitions.csv`](data/n16_256_pinning_5_repetitions.csv).

### 4.8. 17 villes : milestone ×100 confirmée sur cinq exécutions parallèles

**Date de campagne : 10 décembre 2026.** Machine `phi-2` (Intel Xeon Phi 7230), GCC `-O3`, Chase–Lev, `dj38.tsp` réduit aux 17 premières villes, 256 threads, profondeur 6, `global`, `queued`, sans pinning, vérification automatique `-e 3249`.

Le `DirectTaskRunner` avait été exécuté une fois : **1000,23 s** (16 min 40,23 s), **3 484 404 819 nœuds**, optimum **3249**. Cette durée est **au-dessus de la plage de 10–15 minutes** demandée par l'énoncé. Pour le speed-up ×100, le temps parallèle doit être inférieur à **10,0023 s**.

| Essai | Temps Chase–Lev (s) | Speed-up estimé | Optimum |
|---:|---:|---:|---|
| 1 | 9,81707 | ×101,89 | 3249 `ok` |
| 2 | 9,79813 | ×102,08 | 3249 `ok` |
| 3 | 9,88168 | ×101,22 | 3249 `ok` |
| 4 | **9,75417** | **×102,54** | 3249 `ok` |
| 5 | 9,76347 | ×102,45 | 3249 `ok` |
| **Médiane** | **9,79813** | **×102,08** | **5/5 corrects** |

- Dispersion des temps : **9,75417–9,88168 s**, amplitude **0,12751 s** (≈ **1,3 %** du temps médian).
- Efficacité estimée à 256 threads : **102,08 / 256 ≈ 39,9 %**.
- Chaque exécution explore environ **3,279 milliards de nœuds**, crée **3,505 millions de jobs** et exécute **413 251 merges**. Il ne s'agit **pas** de 3,505 millions de frames résidentes simultanément : le pool recycle ses frames.
- La référence directe a été mesurée une seule fois : **×102,08 est une estimation du speed-up sur les médianes parallèles, pas une confirmation métrologique définitive**. Les cinq mesures parallèles franchissent néanmoins ×100 avec cette référence.

![Variabilité sur cinq exécutions à 17 villes, comparée au seuil x100](figures/08_n17_repetitions.png)

![Speed-up par répétition à 17 villes](figures/09_n17_speedup.png)

**Remarque scientifique :** en passant de 16 à 17 villes, l'ordre de visite et les possibilités d'élagage évoluent. La progression du speed-up entre tailles d'instance n'est pas une preuve directe que l'ordonnanceur est intrinsèquement plus rapide. La comparaison contrôlée reste celle entre `parallel` et `stealing` **sur la même instance**, avec répétitions.

Données : [`n17_256_depth6_5_repetitions.csv`](data/n17_256_depth6_5_repetitions.csv), [`n17_sequentiel_reference.csv`](data/n17_sequentiel_reference.csv) ; premier essai exploratoire : [`n17_depth6_exploratoire.csv`](data/n17_depth6_exploratoire.csv).

## 5. Reproduire nos expériences

### Compilation et tests

```bash
make -j8 all
make test-stealing
./build/tsp data/dj11.tsp -n 11 -m stealing -t 8 -d 5 -e 3014
```

### Comparaison des deux ordonnanceurs

```bash
# 16 cities, same parameters for both schedulers.
./build/tsp data/dj38.tsp -n 16 -m parallel -t 256 -d 5 -e 3226
./build/tsp data/dj38.tsp -n 16 -m stealing -t 256 -d 5 -e 3226
```

### Pinning CPU (sur la machine réservée)

```bash
# Alternate variants to reduce systematic order effects.
mkdir -p results
for rep in 1 2 3 4 5; do
    ./build/tsp data/dj38.tsp -n 16 -m stealing -t 256 -d 5 -e 3226 -q
    ./build/tsp data/dj38.tsp -n 16 -m stealing -t 256 -d 5 -e 3226 -p -q
done | tee results/stealing-n16-pinning.csv
```

### Reproduire la milestone du 10 décembre

```bash
# Long running benchmark: direct reference about 16m40s on phi-2.
./build/tsp data/dj38.tsp -n 17 -m direct -q

# Expected parallel result: 3249, 256 workers, split depth 6.
for rep in 1 2 3 4 5; do
    ./build/tsp data/dj38.tsp -n 17 -m stealing -t 256 -d 6 -e 3249 -q
done | tee results/stealing-n17-depth6-5reps.csv
```

**Règles expérimentales :** une seule instance TSP par campagne ; temps direct du `DirectTaskRunner` comme dénominateur du speed-up ; même compilation et mêmes options ; plusieurs répétitions ; courbes de speed-up **et d'efficacité** avec axes linéaires ; progression arithmétique des threads de 1 à 256 pour la campagne finale ; vérification automatique de la distance via `-e`. Réserver la machine et être seul pour les mesures.

### 5.1. Dernières expériences et décisions

Les expériences suivantes ont été réalisées le 10 décembre 2026
sur `phi-2`, avec `dj38.tsp`, 17 villes, 256 threads,
profondeur 6, borne globale et sans pinning.

| Expérience | Variante | Temps médian |
|---|---|---:|
| Ordre des enfants | Inverse, version stable | **9.74535 s** |
| Ordre des enfants | Direct, expérimental | 22.02790 s |
| Fusion | `queued` | 9.89910 s |
| Fusion | `inline` | 9.78705 s |

Chaque variante comporte trois répétitions et tous les résultats
sont corrects (`3249`, `ok`).

L'ordre direct est **2.26 fois plus lent** et
explore **2.27 fois plus de nœuds**.
Le choix de l'ordre inverse est donc confirmé pour cette instance.

L'écart entre `queued` et `inline` est faible au regard de
la variabilité observée. Nous conservons `queued`.

L'instrumentation de l'ordonnanceur a montré environ **99,24 %**
de récupérations locales parmi les tâches récupérées.
Ce chiffre provient d'une exécution instrumentée et ne doit
pas être interprété comme une mesure du temps CPU.

Les tests Chase-Lev ont été répétés cinq fois avec succès.
Les tests du runner couvrent quatre formes d'arbres,
sept nombres de threads, trois répétitions et les deux
politiques de fusion.

Une tentative à **20 villes**, 256 threads et profondeur 6,
a atteint la limite de **900,04 secondes** (`timeout`, code 124).
Aucun résultat optimal n'a été obtenu durant ce test.
Un dépassement de temps ne démontre pas un défaut de correction.

Les chiffres détaillés et les CSV originaux sont conservés dans
[les expériences complémentaires](EXPERIMENTS_2026-12-10.md).

**Configuration stable retenue :** Chase-Lev, borne globale,
profondeur 6 pour 17 villes, ordre inverse, fusion `queued`,
sans pinning.

[Test de charge à 20 villes](N20_STRESS_2026-12-10.md)

## 6. Réserves et prochaines étapes

1. **Référence séquentielle :** il n'existe qu'un seul temps direct par taille, y compris pour 17 villes (1000,23 s). Pour des chiffres de speed-up définitifs, refaire plusieurs mesures directes dans les mêmes conditions. **Attention :** une exécution prend ici environ **17 minutes**.
2. **Instance finale :** l'énoncé demande un temps direct de 10 à 15 min. L'instance 17 villes du `dj38.tsp` prend 16 min 40, légèrement trop longtemps. Trouver une variante du problème appropriée ou discuter avec le professeur de cette différence avant de figer la campagne finale.
3. **Courbes finales :** produire la montée en charge de 1 à 256 threads avec progression arithmétique (pas de 8 ou 16), avec au moins trois répétitions par point. Les figures actuelles de 17 villes portent sur **256 threads uniquement** ; elles ne remplacent pas les courbes finales demandées.
4. **Mesurer le coût de l'ordonnanceur :** ajouter des compteurs par worker de `pop_bottom()` réussis, `steal_top()` réussis/échoués et repli sur la pile centrale ; évaluer la contention, les temps d'inactivité et la capacité des deques. Mesurer aussi le coût de cette instrumentation.
5. **Validation de concurrence :** les tests répétés Chase-Lev et TaskRunner passent. Une réussite des tests ne remplace pas la revue des ordres mémoire et des interleavings possibles.
6. **Reproductibilité :** capturer les mesures directement sur `phi-2` en CSV avec commit Git, date, version du compilateur, options et réservation exclusive. Les CSV de ce dossier ont été **reconstitués à partir des sorties terminal conservées dans la conversation**.

## 7. Sources et fichiers de ce dossier

- [`data/n11_8threads_5_repetitions.csv`](data/n11_8threads_5_repetitions.csv) — cinq répétitions à 11 villes par ordonnanceur.
- [`data/n15_chase_lev_5_repetitions.csv`](data/n15_chase_lev_5_repetitions.csv) — quinze exécutions à 15 villes sur 128/192/256 threads.
- [`data/n16_256_pinning_5_repetitions.csv`](data/n16_256_pinning_5_repetitions.csv) — dix exécutions à 16 villes avec/sans pinning.
- [`data/mesures_exploratoires_et_references.csv`](data/mesures_exploratoires_et_references.csv) — essais isolés et références antérieures ; **ne pas les présenter comme des médianes**.
- [`data/n16_256_merge_5_repetitions.csv`](data/n16_256_merge_5_repetitions.csv) — comparaison `queued` / `inline` à 16 villes.
- [`data/n16_256_depth6_5_repetitions.csv`](data/n16_256_depth6_5_repetitions.csv) — cinq essais à profondeur 6, 16 villes.
- [`data/n17_sequentiel_reference.csv`](data/n17_sequentiel_reference.csv) — référence directe unique, 17 villes.
- [`data/n17_256_depth6_5_repetitions.csv`](data/n17_256_depth6_5_repetitions.csv) — cinq essais confirmant le franchissement de ×100 selon la référence unique.
- [`data/n17_depth6_exploratoire.csv`](data/n17_depth6_exploratoire.csv) — premier essai exploratoire distinct.
- [`generate_graphs.py`](generate_graphs.py) — script reproductible de création des douze figures ; nécessite `matplotlib` et `numpy`.

Pour régénérer les images depuis ce dossier, exécuter `python3 generate_graphs.py`. Les figures PNG sont déjà fournies ; il n'est pas nécessaire d'installer les bibliothèques Python pour simplement lire le README.

---

*Le présent document sert de journal d'étape. Il ne remplace pas le rapport final de projet, ni les résultats de Maxime. Version mise à jour au **10 décembre 2026**, après la milestone ×100. Il sera mis à jour par campagnes significatives, pas après chaque exécution.*

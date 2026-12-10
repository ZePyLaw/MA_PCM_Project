# MA-PCM — Journal des tests work-stealing

**Démarré le :** 8 décembre 2026\
**Auteur(s) :** équipe MA-PCM\
**Objectif :** comparer l'ordonnanceur central (`parallel`) de Maxime à notre prototype Chase–Lev (`stealing`), puis identifier les optimisations qui améliorent le speed-up sur Xeon Phi.

> **Statut : expérimental.** Les résultats ci-dessous sont des observations de développement, pas encore une campagne de benchmarks reproductible. Ne pas mélanger mesures WSL et Xeon Phi.

## 1. Versions et paramètres

- Base du travail : `origin/feat/maxime`, commit `61c843a` (`Add depth test`).
- Worktree local : `~/projects/MA_PCM_WorkStealing`, branche `feature/alex-work-stealing`.
- Build : GCC, C++20, `-O3 -pthread` (compilation `make -j8 all`).
- `parallel` : ordonnanceur à pile centrale optimisée par Maxime.
- `stealing` : prototype Chase–Lev, une deque par worker, avec repli sur la pile centrale lorsque nécessaire.
- Test TSP : `data/dj11.tsp`, 11 villes, optimum connu **3014**.
- Pour les comparaisons ci-dessous : borne `global`, fusion `queued`, sans affinité explicite (`pin=0`).

## 2. Tests fonctionnels (8 décembre 2026)

| Environnement | Contrôle | Résultat |
|---|---|---|
| WSL2 Ubuntu, poste local | Compilation `make -j8 all` | Réussie |
| WSL2 Ubuntu, poste local | `test_chase_lev` : 100 000 jobs | `PASSED`, 100 000 reçus, 0 erreur |
| WSL2 Ubuntu, poste local | `test_stealing_runner` | `PASSED` : arbres irregular, wide, deep chain et root sans enfants ; 1, 2, 3, 8, 16, 32, 64 threads ; politiques `queued` et `inline` |
| WSL2 Ubuntu, poste local | TSP, 11 villes, profondeur 5, 8 threads | Distance 3014 dans les deux modes |
| Xeon Phi `phi-2`, Xeon Phi 7230 (64 cœurs, 256 threads matériels) | Compilation `make -j8 all` | Réussie |
| Xeon Phi `phi-2` | `make test-stealing` | `PASSED` : tests de deque et de runner |

Les résultats de tests attestent que ces cas ont réussi ; ils ne démontrent pas une correction formelle. Les mesures de performance Xeon Phi pour le nouveau mode `stealing` **ne sont pas encore réalisées**.

## 3. Première comparaison de temps — WSL2 (indicative)

**Configuration identique :** `dj11.tsp`, 11 villes, 8 threads, profondeur `-d 5`, `-b global`, `-g queued`, `-O3`. Une seule exécution de chaque mode.

| Mode | Temps (s) | Nœuds explorés | Jobs / tâches | Distance | État |
|---|---:|---:|---:|---:|---|
| `parallel` (pile centrale) | 0,0189104 | 690 799 | 28 512 | 3014 | OK |
| `stealing` (Chase–Lev) | 0,00684627 | 669 414 | 28 670 | 3014 | OK |

**Rapport observé des temps :** 0,0189104 / 0,00684627 ≈ **2,76** en faveur de `stealing` sur *cette paire d'exécutions WSL2*. Ce chiffre **n'est ni le speed-up par rapport au séquentiel ni une mesure reproductible sur Xeon Phi**. La répartition et l'élagage changent l'ordre d'exploration, donc le nombre de nœuds examinés varie également entre les exécutions.

Commandes utilisées :

```bash
./build/tsp data/dj11.tsp -n 11 -m parallel -t 8 -d 5 -e 3014
./build/tsp data/dj11.tsp -n 11 -m stealing -t 8 -d 5 -e 3014
```

## 4. Vérification précédente sur Xeon Phi — version centrale seulement

**Machine :** `phi-2` ; **entrée :** `dj11.tsp`, 11 villes, profondeur 4. Ces exécutions précèdent le test de performance du nouveau mode stealing.

| Mode | Threads | Temps (s) | Distance |
|---|---:|---:|---:|
| `direct` | 1 | 0,118811 | 3014 |
| `partitioned` | 1 | 0,118844 | 3014 |
| `parallel` | 8 | 0,0212103 | 3014 |

Ces temps **ne doivent pas être comparés directement** au tableau WSL ci-dessus : autre machine et autre profondeur.

## 5. Référence du travail de Maxime

Sur `phi-2`, instance `data/dj38.tsp` réduite à **15 villes**, la première campagne de Maxime indique un temps direct de **41,83 s**, un maximum ponctuel de **×58,2** à 128 threads et profondeur 4, et **×49,9** à 256 threads. Les résultats et les profils détaillés sont consignés dans le fichier `result.md` de sa branche. **Une exécution par point** : ces chiffres sont une référence préliminaire, pas une médiane.

## 6. Prochaines expériences à ajouter ici

1. **Exécuter une première fois** `stealing` sur `phi-2` avec 11 villes pour vérifier son fonctionnement TSP au-delà des tests unitaires :

   ```bash
   cd ~/pcm-stealing
   ./build/tsp data/dj11.tsp -n 11 -m stealing -t 8 -d 5 -e 3014
   ```

2. **Sur un créneau réservé et exclusif** : comparer `parallel` et `stealing` sur **la même instance**, d'abord à 15 villes (`dj38.tsp`, optimum 3171 d'après le README de Maxime), aux profondeurs 4 et 5 et à 64, 128 et 256 threads. Répéter **au moins trois fois chaque point**, enregistrer chaque valeur et calculer médiane et dispersion.
3. Si l'essai est prometteur, calibrer une instance dont le direct prend 10 à 15 minutes sur Xeon Phi, comme demandé dans l'énoncé. Le temps de référence pour le speed-up est celui de `DirectTaskRunner`, **pas** celui du parallèle à un thread.
4. Refaire les tests de correction et les sanitizers après chaque modification importante. Vérifier les scénarios de vol du dernier élément, la terminaison et la réutilisation du pool de frames.
5. Relever la date, l'hôte, le commit Git, les options de compilation, la profondeur, le nombre de threads, la borne (`global` / `thread`), le mode merge, l'affinité, les temps bruts et le résultat TSP.

## 7. Tableau de suivi des futures mesures sur `phi-2`

À compléter **uniquement avec des résultats effectivement obtenus** ; laisser `—` tant que non mesuré.

| Instance | Profondeur | Threads | Médiane `parallel` (s) | Médiane `stealing` (s) | Gain `parallel` / `stealing` | Répétitions |
|---|---:|---:|---:|---:|---:|---:|
| `dj38`, 15 villes | 4 | 64 | — | — | — | — |
| `dj38`, 15 villes | 4 | 128 | — | — | — | — |
| `dj38`, 15 villes | 4 | 256 | — | — | — | — |
| `dj38`, 15 villes | 5 | 64 | — | — | — | — |
| `dj38`, 15 villes | 5 | 128 | — | — | — | — |
| `dj38`, 15 villes | 5 | 256 | — | — | — | — |

---

**Règle du journal :** conserver les expériences négatives aussi bien que positives, et ne jamais présenter une mesure sur WSL comme un résultat Xeon Phi. Ce fichier complète `result.md` de Maxime sans le remplacer.

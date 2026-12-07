# Résultats — dj38 réduit à 15 villes, Xeon Phi 7230 (phi-2)

Temps séquentiel de référence (DirectTaskRunner) : **41,83 s**. Une exécution par point.

| Threads | Prof. 3 : temps | Prof. 3 : speed-up | Prof. 4 : temps | Prof. 4 : speed-up | Prof. 4 : efficience |
|--------:|----------------:|-------------------:|----------------:|-------------------:|---------------------:|
|       1 |         41,82 s |               1,00 |         41,88 s |               1,00 |                 1,00 |
|      16 |          3,12 s |               13,4 |          2,63 s |               15,9 |                 0,99 |
|      64 |          1,13 s |               37,1 |          0,75 s |               55,6 |                 0,87 |
|     128 |          1,36 s |               30,8 |          0,72 s |               58,2 |                 0,45 |
|     256 |          1,96 s |               21,3 |          0,84 s |               49,9 |                 0,20 |

La profondeur 4 (24 575 tâches) équilibre mieux la charge que la profondeur 3 (2 359 tâches), et le speed-up est presque idéal jusqu'aux 64 cœurs physiques. Au-delà, les threads partagent les cœurs et le problème (moins d'une seconde de calcul) devient trop petit pour 256 threads.

## Où part le temps (profilage `tsp -P`, mêmes 15 villes)

Séquentiel de ce run : 41,97 s. Pourcentages = moyenne du temps des threads.

| Threads | Prof. | Temps | Speed-up | Démarrage | Calcul | Attente milieu | Attente finale | Échecs CAS / tâche | Mnœuds/s par thread |
|--------:|------:|------:|---------:|----------:|-------:|---------------:|---------------:|-------------------:|--------------------:|
|      16 |     4 | 2,94 s |     14,3 |     0,1 % | 99,7 % |          0,0 % |          0,2 % |               0,02 |                3,73 |
|      64 |     4 | 0,78 s |     53,5 |     1,4 % | 86,3 % |          0,8 % |         11,4 % |               0,10 |                3,71 |
|     128 |     4 | 0,72 s |     58,0 |     3,2 % | 67,6 % |          1,2 % |         27,9 % |               0,09 |                2,56 |
|     192 |     4 | 0,80 s |     52,3 |     4,6 % | 55,7 % |          1,2 % |         38,4 % |               0,13 |                1,86 |
|     256 |     4 | 0,85 s |     49,5 |     6,3 % | 47,7 % |          1,4 % |         44,6 % |               0,08 |                1,55 |
|      64 |     5 | 0,90 s |     46,6 |     1,3 % | 84,2 % |         13,9 % |          0,6 % |                6,8 |                3,70 |
|     128 |     5 | 0,99 s |     42,4 |     2,4 % | 58,0 % |         38,7 % |          0,8 % |               23,4 |                2,58 |
|     256 |     5 | 1,40 s |     30,0 |     3,7 % | 36,2 % |         58,9 % |          1,2 % |               48,1 |                1,51 |

En profondeur 4, les threads attendent à la fin qu'une tâche géante se termine ; en profondeur 5, ils se disputent la pile partagée.

## Borne globale ou borne par thread (`-b`, mêmes 15 villes, profondeur 4)

Séquentiel : 41,97 s, 162 millions de nœuds explorés.

| Threads | Globale : temps | Globale : nœuds explorés | Par thread : temps | Par thread : nœuds explorés |
|--------:|----------------:|-------------------------:|-------------------:|----------------------------:|
|      16 |          2,92 s |             175 millions |             5,52 s |                343 millions |
|      64 |          0,84 s |             174 millions |             2,31 s |                503 millions |
|     128 |          0,73 s |             157 millions |             2,38 s |                641 millions |
|     256 |          0,84 s |             160 millions |             2,92 s |                799 millions |

Avec une borne par thread, chaque thread doit trouver seul un bon circuit avant d'élaguer, donc le travail explose avec le nombre de threads : la borne globale est 2 à 3,5 fois plus rapide.

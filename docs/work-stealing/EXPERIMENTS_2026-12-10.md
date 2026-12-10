# Expériences complémentaires — 10 décembre 2026

Instance : `dj38.tsp`, 17 villes, 256 threads, profondeur 6,
borne globale, sans pinning. Trois répétitions par variante.
Toutes les exécutions ont retourné la distance 3249 (`ok`).

## Ordre de publication des enfants

| Variante | Temps médian | Nœuds explorés (médiane) |
|---|---:|---:|
| Inverse (référence) | 9.74535 s | 3,278,839,459 |
| Direct (expérimental) | 22.02790 s | 7,454,243,118 |

L'ordre direct prend **2.26 fois plus de temps**
et explore **2.27 fois plus de nœuds**.
Le nombre de nœuds suggère que l'ordre des tâches affecte
la découverte de bonnes bornes et donc l'élagage.

**Décision : conserver l'ordre inverse.**

Source : [CSV original](data/stealing-order-comparison.csv).

## Politique de fusion

| Politique | Temps médian |
|---|---:|
| `queued` | 9.89910 s |
| `inline` | 9.78705 s |

`inline` présente un avantage apparent de
1.13 %, mais trois répétitions ne
permettent pas de conclure à un gain reproductible.
On conserve `queued` comme configuration de référence.

Source : [CSV original](data/stealing-n17-queued-vs-inline.csv).

## Validation et grande instance

- Chase–Lev : 5 tests réussis, 100 000 éléments reçus par test,
  aucune erreur signalée.
- TaskRunner : tests réussis sur quatre formes d'arbres,
  sept nombres de threads, trois répétitions et deux
  politiques de fusion.
- 20 villes : test parallèle à 256 threads et profondeur 6,
  interrompu après 900,04 secondes par `timeout`
  (code 124). Aucun résultat final obtenu.
  Ce dépassement ne démontre pas une erreur de concurrence.

Ces résultats restent exploratoires et ne remplacent pas
le protocole officiel de benchmarks.

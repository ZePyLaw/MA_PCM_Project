#!/usr/bin/env python3
"""Regenerate the figures embedded in README.md from the recorded CSV files."""
from pathlib import Path
from collections import defaultdict
from statistics import median
import csv
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

ROOT = Path(__file__).resolve().parent
DATA, FIG = ROOT/'data', ROOT/'figures'
FIG.mkdir(exist_ok=True)
REF15, REF16 = 41.83, 202.986

def read_csv(name):
    with (DATA/name).open(encoding='utf-8',newline='') as f:
        return list(csv.DictReader(f))

def done(title, ylabel, path, y0=False):
    plt.title(title, pad=15, fontweight='bold')
    plt.ylabel(ylabel)
    plt.grid(axis='y',alpha=0.25)
    if y0:
        plt.ylim(bottom=0)
    plt.tight_layout()
    plt.savefig(FIG/path, dpi=180, bbox_inches='tight', facecolor='white')
    plt.close()

rows15=read_csv('n15_chase_lev_5_repetitions.csv')
rows16=read_csv('n16_256_pinning_5_repetitions.csv')
expl=read_csv('mesures_exploratoires_et_references.csv')
times15=defaultdict(list)
for r in rows15:
    times15[int(r['threads'])].append(float(r['temps_s']))
counts=sorted(times15)
med15=[median(times15[n]) for n in counts]
speed15=[REF15/x for x in med15]

# 1: Median speed-up across 128/192/256 threads.
plt.figure(figsize=(10,5.7))
plt.plot(counts, speed15, marker='o',linewidth=2.5,label='Chase-Lev, profondeur 5 (médiane)')
plt.plot(counts, counts,linestyle='--',linewidth=1.5,label='Idéal : speed-up = threads')
plt.axhline(100,linestyle=':',linewidth=1.5,label='Objectif x100')
for x,y in zip(counts,speed15):
    plt.annotate(f'x{y:.1f}',(x,y),xytext=(0,8),textcoords='offset points',ha='center')
plt.xticks(counts)
plt.xlim(115,270)
plt.xlabel('Nombre de threads')
plt.legend(loc='upper left')
done('15 villes — speed-up selon le nombre de threads','Speed-up par rapport à 41,83 s','01_n15_speedup.png',True)

# 2: Stability of timings.
plt.figure(figsize=(10,5.7))
lo=[min(times15[n]) for n in counts]
hi=[max(times15[n]) for n in counts]
plt.plot(counts,med15,marker='o',linewidth=2.5,label='Médiane des 5 essais')
plt.fill_between(counts,lo,hi,alpha=0.2,label='Intervalle min–max')
for x,y in zip(counts,med15):
    plt.annotate(f'{y:.3f} s',(x,y),xytext=(0,10),textcoords='offset points',ha='center')
plt.xticks(counts)
plt.xlabel('Nombre de threads')
plt.legend()
done('15 villes — temps et dispersion à profondeur 5','Temps parallèle (secondes)','02_n15_temps.png')

# 3: Same workload and 128 threads, impact of split depth.
sel=[r for r in expl if r['source']=='essai' and r['villes']=='15' and r['threads']=='128' and r['mode'] in ('parallel','stealing')]
lookup={(int(r['profondeur']),r['mode']):float(r['temps_s']) for r in sel}
import numpy as np
xs=np.arange(2)
width=0.34
plt.figure(figsize=(10,5.7))
a=[lookup[(d,'parallel')] for d in [4,5]]
b=[lookup[(d,'stealing')] for d in [4,5]]
r1=plt.bar(xs-width/2,a,width,label='Pile centrale (Maxime)')
r2=plt.bar(xs+width/2,b,width,label='Chase-Lev')
plt.bar_label(r1,fmt='%.3f s',padding=3)
plt.bar_label(r2,fmt='%.3f s',padding=3)
plt.xticks(xs,['Profondeur 4','Profondeur 5'])
plt.xlabel('Découpage, 128 threads')
plt.legend()
done('15 villes — pile centrale vs work-stealing','Temps parallèle (secondes), 1 essai par barre','03_n15_128_comparaison.png',True)

# 4: 16 cities, one central run and paired five-run medians.
pin=defaultdict(list)
for r in rows16:
    pin[int(r['pin'])].append(float(r['temps_s']))
central16=next(float(r['temps_s']) for r in expl if r['source']=='essai' and r['villes']=='16' and r['mode']=='parallel' and r['threads']=='256')
vals=[REF16/central16,REF16/median(pin[0]),REF16/median(pin[1])]
labels=['Pile centrale\n1 essai','Chase-Lev\nsans pinning\n5 essais','Chase-Lev\navec pinning\n5 essais']
plt.figure(figsize=(10,5.7))
bars=plt.bar(labels,vals,width=0.6)
plt.axhline(100,linestyle=':',linewidth=1.5,label='Objectif x100')
plt.bar_label(bars,labels=[f'x{v:.2f}' for v in vals],padding=4)
plt.ylim(0,110)
plt.xlabel('Mode / type de mesure')
plt.legend()
done('16 villes — speed-up à 256 threads, profondeur 5','Speed-up estimé (direct = 202,986 s)','04_n16_comparaison.png')

# 5: All five pinning measurements (paired by run order).
plt.figure(figsize=(10,5.7))
for k,label in [(0,'Sans pinning'),(1,'Avec pinning')]:
    plt.plot(range(1,6),pin[k],marker='o',linewidth=2,label=f'{label} : médiane {median(pin[k]):.5f} s')
plt.xticks(range(1,6))
plt.xlabel('Numéro de répétition (ordre alterné)')
plt.legend()
done('16 villes — impact du pinning, 256 threads','Temps parallèle (secondes)','05_n16_pinning_repetitions.png')

# 6: Milestones, different workloads (explicitly presented as illustrative).
points=[
    ('Maxime\n15v / 128t\nd4, 1 essai',58.2),
    ('Chase-Lev\n15v / 128t\nd4, 1 essai',REF15/0.59158),
    ('Chase-Lev\n15v / 128t\nd5, 1 essai',REF15/0.510874),
    ('Chase-Lev\n15v / 256t\nd5, 5 essais',REF15/median(times15[256])),
    ('Chase-Lev\n16v / 256t\nd5, 5 essais',REF16/median(pin[0])),
]
plt.figure(figsize=(12,6.2))
bars=plt.bar(range(len(points)),[p[1] for p in points],width=0.67)
plt.xticks(range(len(points)),[p[0] for p in points],fontsize=9)
plt.axhline(100,linestyle=':',linewidth=1.5,label='Objectif x100')
plt.bar_label(bars,labels=[f'x{p[1]:.1f}' for p in points],padding=4)
plt.ylim(0,112)
plt.xlabel('Étapes observées — configurations différentes, pas des comparaisons contrôlées')
plt.legend(loc='upper left')
done('Évolution des meilleurs résultats observés','Speed-up estimé vs direct de chaque instance','06_progression.png')
# 7: Efficiency, as required alongside speed-up for the final report.
plt.figure(figsize=(10,5.7))
plt.plot(counts,[s/t for t,s in zip(counts,speed15)],marker='o',linewidth=2.5,label='Chase-Lev, profondeur 5 (médiane)')
plt.axhline(1.0,linestyle='--',linewidth=1.5,label='Efficacité idéale : 100 %')
for x,t,s in zip(counts,counts,speed15):
    plt.annotate(f'{s/t*100:.1f} %',(x,s/t),xytext=(0,9),textcoords='offset points',ha='center')
plt.xticks(counts)
plt.xlim(115,270)
plt.ylim(0,1.1)
plt.xlabel('Nombre de threads')
plt.legend(loc='upper right')
done('15 villes — efficacité selon le nombre de threads','Efficacité = speed-up / threads','07_n15_efficacite.png')

# 8–12: December 10 milestone; data entered from users' phi-2 terminal outputs.
REF17=1000.23  # one sequential run, not a median
rows17=read_csv('n17_256_depth6_5_repetitions.csv')
rows16_d6=read_csv('n16_256_depth6_5_repetitions.csv')
rows16_merge=read_csv('n16_256_merge_5_repetitions.csv')
t17=[float(r['temps_s']) for r in rows17]
x17=list(range(1,len(t17)+1))
med17=median(t17)

# 8: Repeatability at 17 cities.
plt.figure(figsize=(10,5.7))
plt.plot(x17,t17,marker='o',linewidth=2,label='Chase-Lev, profondeur 6')
plt.axhline(med17,linestyle='--',linewidth=1.5,label=f'Médiane : {med17:.5f} s')
plt.axhline(REF17/100,linestyle=':',linewidth=2,label=f'Seuil x100 : {REF17/100:.4f} s')
for x,y in zip(x17,t17):
    plt.annotate(f'{y:.3f}',(x,y),xytext=(0,-17),textcoords='offset points',ha='center')
plt.xticks(x17)
plt.xlabel('Répétition')
plt.ylim(9.60,10.15)
plt.legend(loc='upper left')
done('17 villes — cinq essais à 256 threads','Temps parallèle (s)','08_n17_repetitions.png')

# 9: Per-run speed-ups. Independent speedups from the same unique direct reference.
plt.figure(figsize=(10,5.7))
sp17=[REF17/t for t in t17]
bars=plt.bar(x17,sp17)
plt.bar_label(bars,labels=[f'x{s:.2f}' for s in sp17],padding=4)
plt.axhline(100,linestyle='--',linewidth=2,label='Objectif x100')
plt.axhline(REF17/med17,linestyle=':',linewidth=1.5,label=f'Valeur sur médiane : x{REF17/med17:.2f}')
plt.xticks(x17)
plt.xlabel('Répétition')
plt.ylim(0,116)
plt.legend(loc='upper left')
done('17 villes — speed-up sur 5 essais','Speed-up estimé (direct : 1000,23 s ; 1 mesure)','09_n17_speedup.png',True)

# 10: cutoff depth comparison on 16 cities.
t16_d5=[float(r['temps_s']) for r in rows16 if r['pin']=='0']
t16_d6=[float(r['temps_s']) for r in rows16_d6]
med16=[median(t16_d5),median(t16_d6)]
plt.figure(figsize=(10,5.7))
bs=plt.bar(['Profondeur 5\n≈ 306 000 jobs','Profondeur 6\n≈ 2,20 millions de jobs'],med16,width=0.57)
plt.bar_label(bs,labels=[f'{t:.4f} s (x{REF16/t:.2f})' for t in med16],padding=4)
plt.axhline(REF16/100,linestyle=':',label='Seuil x100 : 2,030 s')
plt.ylim(0,2.50)
plt.legend(loc='upper right')
done('16 villes — effet de la profondeur, 256 threads','Temps médian (s), 5 essais par profondeur','10_n16_profondeur.png',True)

# 11: queued vs inline; paired trial order.
for policy in ('queued','inline'):
    vals=[float(r['temps_s']) for r in rows16_merge if r['merge']==policy]
    plt.plot(range(1,6),vals,marker='o',linewidth=2,label=f'{policy} : médiane {median(vals):.5f} s')
plt.xticks(range(1,6))
plt.xlabel('Répétition, politiques alternées')
plt.legend(loc='upper left')
done('16 villes — merge queued contre inline','Temps parallèle (s), 256 threads, profondeur 5','11_n16_merge.png')

# 12: milestone overview, deliberately different workloads.
labels=['Pile centrale\n15v / 128t\nd4 (1 essai)',
        'Chase-Lev\n15v / 256t\nd5 (5 essais)',
        'Chase-Lev\n16v / 256t\nd5 (5 essais)',
        'Chase-Lev\n16v / 256t\nd6 (5 essais)',
        'Chase-Lev\n17v / 256t\nd6 (5 essais)']
sp=[58.2,REF15/median(times15[256]),REF16/median(t16_d5),REF16/median(t16_d6),REF17/med17]
plt.figure(figsize=(12,6.5))
bs=plt.bar(range(len(sp)),sp,width=0.65)
plt.xticks(range(len(sp)),labels,fontsize=9)
plt.bar_label(bs,labels=[f'x{v:.1f}' for v in sp],padding=4)
plt.axhline(100,linestyle='--',linewidth=2,label='Objectif x100')
plt.ylim(0,120)
plt.legend(loc='upper left')
done('Milestones — différentes instances et paramètres','Speed-up estimé ; pas une comparaison A/B contrôlée','12_milestones_x100.png',True)

print(f'Generated 12 figures in {FIG}')

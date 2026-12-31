"""Seed-level statistics (unit of analysis = seed, conditions averaged), TOST, delay percentiles and congestion diagnostics."""
import csv,statistics as st,math,sys
from scipy.stats import wilcoxon, ttest_1samp, t as tdist
B=sys.argv[1].rstrip('/')+'/'
L=lambda s:[r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
T1,T4,T2,T3=L('test-t1'),L('test-t4'),L('test-t2'),L('test-t3')
A=T1+T4
cond=lambda r:r['label'].split('/')[0]; var=lambda r:r['label'].split('/')[1]
ix={(cond(r),var(r),int(r['arg_run'])):r for r in A}
C=[f'{k}-v{v}' for k in ('K0','K1','K2') for v in (10,40,70)]
def seedmeans(a,b,chs=('K0','K1','K2'),key='pdr'):
    out=[]
    for s in range(701,731):
        cs=[c for c in C if c[:2] in chs]
        out.append(st.mean(float(ix[(c,a,s)][key])-float(ix[(c,b,s)][key]) for c in cs))
    return out
def ci(d):
    m=st.mean(d); sd=st.stdev(d); h=tdist.ppf(.975,len(d)-1)*sd/math.sqrt(len(d)); return m,h,(m/sd if sd else float('nan'))
def holm(ps):
    o=sorted(range(len(ps)),key=lambda i:ps[i]); adj=[0]*len(ps); run=0
    for k,i in enumerate(o): run=max(run,min(1,(len(ps)-k)*ps[i])); adj[i]=run
    return adj
fam=[('AOMDV','AODV'),('PMAODV','AOMDV'),('QMAODV','PMAODV'),('H-SAQMAODV','QMAODV'),('H-SAQMAODV','HQA-R'),('HQA-R','QMAODV'),('H-SAQMAODV+AR','H-SAQMAODV'),
     ('AOMDV+R3','AOMDV'),('H-SAQMAODV','AOMDV+R3'),('H-SAQMAODV','QMAODV+R3'),('H-SAQMAODV','H-SAQMAODV-noR3'),('H-SAQMAODV-noR3','QMAODV'),('H-SAQMAODV+AR-noGate','H-SAQMAODV+AR'),('H-SAQMAODV','AODV')]
rows=[]
for a,b in fam:
    d=seedmeans(a,b); m,h,dz=ci(d); p=wilcoxon(d).pvalue
    ch=[ci(seedmeans(a,b,(k,)))[:2] for k in ('K0','K1','K2')]
    rows.append((a,b,m,h,dz,p,ch))
adj=holm([r[5] for r in rows])
print('SEED-LEVEL (n=30 seeds, conditions averaged); Holm over the family of',len(rows))
for r,q in zip(rows,adj):
    print(f"{r[0]:>22} - {r[1]:<18} {r[2]:+6.2f} ±{r[3]:.2f} dz={r[4]:5.2f} p={r[5]:.1e} pHolm={q:.1e} | "+' '.join(f"{m:+.2f}±{h:.2f}" for m,h in r[6]))
print('TOST margin 0.5')
for a,b in (('H-SAQMAODV','QMAODV+R3'),('H-SAQMAODV+AR','H-SAQMAODV'),('H-SAQMAODV-noR3','QMAODV'),('HQA-R','QMAODV'),('PMAODV','AOMDV')):
    d=seedmeans(a,b); p1=ttest_1samp([x+0.5 for x in d],0,alternative='greater').pvalue; p2=ttest_1samp([x-0.5 for x in d],0,alternative='less').pvalue
    m,h,_=ci(d); lo,hi=m-tdist.ppf(.95,29)*st.stdev(d)/math.sqrt(30), m+tdist.ppf(.95,29)*st.stdev(d)/math.sqrt(30)
    print(f'{a} - {b}: mean {m:+.2f}, 90% CI [{lo:+.2f},{hi:+.2f}], TOST p={max(p1,p2):.1e}')
print('DELAY/NRL per channel: mean [CI], median, P95 (seed-level means over 3 speeds)')
P=['AODV','AOMDV','PMAODV','QMAODV','HQA-R','H-SAQMAODV','H-SAQMAODV+AR']
for p in P:
    out=[]
    for k in ('K0','K1','K2'):
        cs=[c for c in C if c.startswith(k)]
        for key in ('delay_ms','std_delayMedMs','std_delayP95Ms','nrl'):
            v=[st.mean(float(ix[(c,p,s)][key]) for c in cs) for s in range(701,731)]
            m,h,_=ci(v); out.append(f'{key[:9]} {m:.1f}±{h:.1f}' if key!='nrl' else f'nrl {m:.2f}±{h:.2f}')
    print(p,' | '.join(out))
for a,b in (('H-SAQMAODV','QMAODV'),):
    for k in ('K0','K1','K2'):
        for key in ('delay_ms','std_delayP95Ms','nrl'):
            d=seedmeans(a,b,(k,),key); m,h,_=ci(d); print(f'  {a}-{b} {k} {key}: {m:+.2f}±{h:.2f} p={wilcoxon(d).pvalue:.1e}')
print('DENSITY diagnostics')
for c in ('K1-N50','K1-N70','K2-N50','K2-N70','K0-N70'):
    for p in ('QMAODV','H-SAQMAODV'):
        rs=[r for r in T2 if r['label']==f'{c}/{p}']
        g=lambda k: st.mean(float(r.get(k) or 'nan') for r in rs)
        print(c,p,'pdr %.1f hops %.2f macQ %.2f dropQ %.0f dropRetry %.0f macDropped %.0f p95 %.0f ttlDrops %.0f'%(g('pdr'),g('diag_meanHops'),g('metrics_avgMacQueue'),g('load_macDropQueue'),g('load_macDropRetry'),g('metrics_macDropped'),g('std_delayP95Ms'),g('traj_ttlDrops')))
print('T1 hops'); 
for p in ('QMAODV','H-SAQMAODV'):
  for k in ('K0','K1','K2'):
    rs=[r for r in T1 if var(r)==p and cond(r).startswith(k)]; print(p,k,'hops %.2f'%st.mean(float(r['diag_meanHops']) for r in rs))
print('RUNS', len(T1),len(T4),len(T2),len(T3))

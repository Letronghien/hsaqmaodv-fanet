"""Second supplementary set, stage supp2a: EWMA-LR, ARP 100 s, dense-network controls."""
import csv,statistics as st,math,sys
from scipy.stats import wilcoxon, ttest_1samp, t as tdist
B=sys.argv[1].rstrip('/')+'/'
L=lambda s:[r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
R=L('supp2a')+L('test-t1')+L('test-t4')+L('test-t2')+L('supp')
cond=lambda r:r['label'].split('/')[0]; var=lambda r:r['label'].split('/')[1]
ix={(cond(r),var(r),int(r['arg_run'])):r for r in R}
def ci(d): m=st.mean(d); return m, tdist.ppf(.975,len(d)-1)*st.stdev(d)/math.sqrt(len(d))
C=[f'{k}-v{v}' for k in ('K0','K1','K2') for v in (10,40,70)]
def sm(a,b,cs,seeds,key='pdr'): return [st.mean(float(ix[(c,a,s)][key])-float(ix[(c,b,s)][key]) for c in cs) for s in seeds]
print('E: EWMA-LR (30 seeds, seed means)')
for a,b in (('H-SAQMAODV','EWMA-LR'),('EWMA-LR','AOMDV+R3'),('EWMA-LR','QMAODV+R3')):
    d=sm(a,b,C,range(701,731)); m,h=ci(d); sd=st.stdev(d)
    lo,hi=m-tdist.ppf(.95,29)*sd/math.sqrt(30), m+tdist.ppf(.95,29)*sd/math.sqrt(30)
    p1=ttest_1samp([x+0.5 for x in d],0,alternative='greater').pvalue; p2=ttest_1samp([x-0.5 for x in d],0,alternative='less').pvalue
    ch=[ci(sm(a,b,[c for c in C if c.startswith(k)],range(701,731))) for k in ('K0','K1','K2')]
    print(f' {a}-{b}: {m:+.2f}±{h:.2f} p={wilcoxon(d).pvalue:.1e} 90%[{lo:+.2f},{hi:+.2f}] TOST={max(p1,p2):.1e} | '+' '.join(f'{x:+.2f}±{y:.2f}' for x,y in ch))
rs=[ix[(c,'EWMA-LR',s)] for c in C for s in range(701,731)]
print(' EWMA-LR pdr %.2f nrl %.2f delay %.1f'%tuple(st.mean(float(r[k]) for r in rs) for k in ('pdr','nrl','delay_ms')))
print('A: ARP 100 s (K1/K2 v40, 10 seeds)')
P=['AODV','AOMDV','PMAODV','QMAODV','HQA-R','H-SAQMAODV','H-SAQMAODV+AR']
row={p:st.mean(float(ix[(f'{k}-v40-arp100',p,s)]['pdr']) for k in ('K1','K2') for s in range(701,711)) for p in P}
print(' ',' '.join(f'{p}={v:.1f}' for p,v in row.items()), 'rank',sorted(P,key=lambda p:-row[p])[:3])
d=[st.mean(float(ix[(f'{k}-v40-arp100','H-SAQMAODV',s)]['pdr'])-float(ix[(f'{k}-v40-arp100','QMAODV',s)]['pdr']) for k in ('K1','K2')) for s in range(701,711)]
print('  H-Q', ci(d), wilcoxon(d).pvalue)
print('D: dense controls (seeds 701-710 paired with test-t2; 30 seeds available only for the controls)')
for c in ('K1-N50','K1-N70','K2-N50','K2-N70'):
    out=[]
    for p in ('QMAODV','H-SAQMAODV','AOMDV','AOMDV+R3','H-SAQMAODV-noR3'):
        out.append(f'{p}={st.mean(float(ix[(c,p,s)]["pdr"]) for s in range(701,711)):.1f}')
    dd={}
    for a,b in (('AOMDV+R3','AOMDV'),('H-SAQMAODV-noR3','QMAODV'),('H-SAQMAODV','H-SAQMAODV-noR3'),('AOMDV+R3','QMAODV'),('H-SAQMAODV','AOMDV+R3')):
        x=[float(ix[(c,a,s)]['pdr'])-float(ix[(c,b,s)]['pdr']) for s in range(701,711)]; m,h=ci(x); dd[f'{a}-{b}']=f'{m:+.2f}±{h:.2f}'
    print(' ',c,' '.join(out)); print('    ',dd)
    for p in ('QMAODV','H-SAQMAODV','AOMDV','AOMDV+R3','H-SAQMAODV-noR3'):
        rr=[ix[(c,p,s)] for s in range(701,711)]
        print('     %-16s dropQ %6.0f macQ %.2f ctrlkB %5.0f'%(p,st.mean(float(r['load_macDropQueue']) for r in rr),st.mean(float(r['metrics_avgMacQueue']) for r in rr),st.mean(float(r['std_controlBytes'])/1000 for r in rr)))
for c in ('K1-N50','K1-N70','K2-N50','K2-N70'):
    print('  30-seed controls',c,' '.join(f'{p}={st.mean(float(ix[(c,p,s)]["pdr"]) for s in range(701,731)):.2f}' for p in ('AOMDV+R3','H-SAQMAODV-noR3')))
import collections
z=collections.Counter(); n=collections.Counter()
for r in L('supp2a'):
    v=r.get('traj_ttlDrops'); k=var(r)
    if v not in (None,''): n[k]+=1; z[k]+= float(v)>0
print('ttlDrops>0', dict(z), 'runs', dict(n))

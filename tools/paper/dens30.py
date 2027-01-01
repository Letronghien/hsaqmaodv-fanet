"""Density with 30 seeds (test-t2 seeds 701-710 + supp2b seeds 711-730) and dense-network controls (supp2a)."""
import csv,statistics as st,math,sys
from scipy.stats import wilcoxon, t as tdist
B=sys.argv[1].rstrip('/')+'/'
L=lambda s:[r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
R=L('test-t2')+L('supp2b')+L('supp2a')
cond=lambda r:r['label'].split('/')[0]; var=lambda r:r['label'].split('/')[1]
ix={(cond(r),var(r),int(r['arg_run'])):r for r in R}
def ci(d): m=st.mean(d); return m, tdist.ppf(.975,len(d)-1)*st.stdev(d)/math.sqrt(len(d))
P=['AODV','AOMDV','PMAODV','QMAODV','HQA-R','H-SAQMAODV','H-SAQMAODV+AR']
CS=[f'{k}-N{n}' for k in ('K0','K1','K2') for n in (50,70)]
ALL=range(701,731); NEW=range(711,731)
print('PDR 30 seeds')
for p in P: print(f' {p:14}',' '.join(f'{c}={st.mean(float(ix[(c,p,s)]["pdr"]) for s in ALL):.2f}±{ci([float(ix[(c,p,s)]["pdr"]) for s in ALL])[1]:.2f}' for c in CS))
for b in ('QMAODV','AOMDV','HQA-R','PMAODV'):
    for seeds,lab in ((ALL,'30'),(NEW,'new20')):
        d=[st.mean(float(ix[(c,'H-SAQMAODV',s)]['pdr'])-float(ix[(c,b,s)]['pdr']) for c in CS) for s in seeds]
        m,h=ci(d); per=[ci([float(ix[(c,'H-SAQMAODV',s)]['pdr'])-float(ix[(c,b,s)]['pdr']) for s in seeds]) for c in CS]
        print(f' H-{b} [{lab}] {m:+.2f}±{h:.2f} p={wilcoxon(d).pvalue:.1e} | '+' '.join(f'{c} {x:+.2f}±{y:.2f}' for c,(x,y) in zip(CS,per)))
d=[st.mean(float(ix[(c,'H-SAQMAODV+AR',s)]['pdr'])-float(ix[(c,'H-SAQMAODV',s)]['pdr']) for c in CS) for s in ALL]; print(' AR-H',ci(d))
print('controls (30 seeds)')
for c in ('K1-N50','K1-N70','K2-N50','K2-N70'):
    out={}
    for a,b in (('AOMDV+R3','AOMDV'),('H-SAQMAODV-noR3','QMAODV'),('H-SAQMAODV','H-SAQMAODV-noR3'),('H-SAQMAODV','AOMDV+R3')):
        x=[float(ix[(c,a,s)]['pdr'])-float(ix[(c,b,s)]['pdr']) for s in ALL]; m,h=ci(x); out[f'{a}-{b}']=f'{m:+.2f}±{h:.2f}'
    g=lambda p,k: st.mean(float(ix[(c,p,s)][k]) for s in ALL)
    print(' ',c,out)
    print('    dropQ Q %.0f H %.0f AOMDV %.0f AOMDV+R3 %.0f noR3 %.0f | macQ Q %.2f H %.2f AOMDV %.2f A+R3 %.2f | repair ok %.0f%%'%(g('QMAODV','load_macDropQueue'),g('H-SAQMAODV','load_macDropQueue'),g('AOMDV','load_macDropQueue'),g('AOMDV+R3','load_macDropQueue'),g('H-SAQMAODV-noR3','load_macDropQueue'),g('QMAODV','metrics_avgMacQueue'),g('H-SAQMAODV','metrics_avgMacQueue'),g('AOMDV','metrics_avgMacQueue'),g('AOMDV+R3','metrics_avgMacQueue'),100*g('H-SAQMAODV','sa_repairOk')/g('H-SAQMAODV','sa_repairStart')))

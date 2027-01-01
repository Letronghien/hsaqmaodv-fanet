"""Offered load with 30 seeds (test-t3 seeds 701-710 + supp2c seeds 711-730)."""
import csv,statistics as st,math,sys
from scipy.stats import wilcoxon, t as tdist
B=sys.argv[1].rstrip('/')+'/'
L=lambda s:[r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
R=L('test-t3')+L('supp2c')
cond=lambda r:r['label'].split('/')[0]; var=lambda r:r['label'].split('/')[1]
ix={(cond(r),var(r),int(r['arg_run'])):r for r in R}
def ci(d): m=st.mean(d); return m, tdist.ppf(.975,len(d)-1)*st.stdev(d)/math.sqrt(len(d))
P=['AODV','AOMDV','PMAODV','QMAODV','HQA-R','H-SAQMAODV','H-SAQMAODV+AR']
CS=['K0-L100','K0-L500','K2-L100','K2-L500']; ALL=range(701,731); NEW=range(711,731)
for p in P: print(f' {p:14}',' '.join(f'{c}={st.mean(float(ix[(c,p,s)]["pdr"]) for s in ALL):.2f}' for c in CS))
for b in ('QMAODV','AOMDV','HQA-R'):
    for seeds,lab in ((ALL,'30'),(NEW,'new20')):
        d=[st.mean(float(ix[(c,'H-SAQMAODV',s)]['pdr'])-float(ix[(c,b,s)]['pdr']) for c in CS) for s in seeds]
        m,h=ci(d); per=[ci([float(ix[(c,'H-SAQMAODV',s)]['pdr'])-float(ix[(c,b,s)]['pdr']) for s in seeds]) for c in CS]
        print(f' H-{b} [{lab}] {m:+.2f}±{h:.2f} p={wilcoxon(d).pvalue:.1e} | '+' '.join(f'{c} {x:+.2f}±{y:.2f}' for c,(x,y) in zip(CS,per)))

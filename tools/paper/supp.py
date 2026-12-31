"""Supplementary analyses S1-S4 (results/supp) paired with the test stages."""
import csv,statistics as st,math,sys
from scipy.stats import wilcoxon, t as tdist
B=sys.argv[1].rstrip('/')+'/'
L=lambda s:[r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
S=L('supp'); T1=L('test-t1'); T4=L('test-t4')
cond=lambda r:r['label'].split('/')[0]; var=lambda r:r['label'].split('/')[1]
ix={(cond(r),var(r),int(r['arg_run'])):r for r in S+T1+T4}
def ci(d): m=st.mean(d); h=tdist.ppf(.975,len(d)-1)*st.stdev(d)/math.sqrt(len(d)); return m,h
C=[f'{k}-v{v}' for k in ('K0','K1','K2') for v in (10,40,70)]
def sm(a,b,cs,seeds,key='pdr'):
    return [st.mean(float(ix[(c,a,s)][key])-float(ix[(c,b,s)][key]) for c in cs) for s in seeds]
print('S1 single path (30 seeds, seed means)')
for a,b in (('SP','AODV'),('SP+R3','SP'),('SP+R3','AODV'),('AOMDV','SP'),('AOMDV+R3','SP+R3'),('H-SAQMAODV','SP+R3'),('QMAODV','SP+R3')):
    d=sm(a,b,C,range(701,731)); m,h=ci(d)
    ch=[ci(sm(a,b,[c for c in C if c.startswith(k)],range(701,731)))[0] for k in ('K0','K1','K2')]
    print(f' {a}-{b}: {m:+.2f}±{h:.2f} p={wilcoxon(d).pvalue:.1e} | K0 {ch[0]:+.2f} K1 {ch[1]:+.2f} K2 {ch[2]:+.2f}')
for p in ('SP','SP+R3'):
    print(p,'pdr by ch',[round(st.mean(float(ix[(c,p,s)]['pdr']) for c in C if c.startswith(k) for s in range(701,731)),2) for k in ('K0','K1','K2')])
print('S2 ARP (K1/K2 v40, 10 seeds)')
P=['AODV','AOMDV','PMAODV','QMAODV','HQA-R','H-SAQMAODV','H-SAQMAODV+AR']
for a in (1,5,10,30):
    row=[]
    for p in P:
        v=[]
        for k in ('K1','K2'):
            c=f'{k}-v40' if a==5 else f'{k}-v40-arp{a}'
            v+= [float(ix[(c,p,s)]['pdr']) for s in range(701,711)]
        row.append(st.mean(v))
    rank=sorted(range(len(P)),key=lambda i:-row[i])
    dq=[]
    for s in range(701,711):
        dq.append(st.mean(float(ix[((f'{k}-v40' if a==5 else f'{k}-v40-arp{a}'),'H-SAQMAODV',s)]['pdr'])-float(ix[((f'{k}-v40' if a==5 else f'{k}-v40-arp{a}'),'QMAODV',s)]['pdr']) for k in ('K1','K2')))
    m,h=ci(dq)
    print(f' arp {a:>2}s: '+' '.join(f'{p}={x:.1f}' for p,x in zip(P,row)),'| rank',[P[i] for i in rank][:3],f'| H-Q {m:+.2f}±{h:.2f}')
print('S3 MaxPaths (10 seeds)')
for m_ in (2,3,5):
    out=[]
    for p in ('AOMDV','QMAODV','H-SAQMAODV'):
        rs=[ix[((c if m_==3 else f'{c}-mp{m_}'),p,s)] for c in C for s in range(701,711)]
        dec=st.mean(float(r['rso_dec']) for r in rs); ch=st.mean(float(r['rso_choice']) for r in rs)
        out.append(f'{p} pdr {st.mean(float(r["pdr"]) for r in rs):.2f} choice {100*ch/dec:.1f}%')
    d=[st.mean(float(ix[((c if m_==3 else f'{c}-mp{m_}'),'H-SAQMAODV',s)]['pdr'])-float(ix[((c if m_==3 else f'{c}-mp{m_}'),'QMAODV',s)]['pdr']) for c in C) for s in range(701,711)]
    mm,h=ci(d); print(f' MaxPaths {m_}: '+' | '.join(out)+f' | H-Q {mm:+.2f}±{h:.2f}')
print('S4 Gauss-Markov (10 seeds)')
for k in ('K0','K1','K2'):
    print(' ',k,' '.join(f'{p}={st.mean(float(ix[(f"{k}-gm40",p,s)]["pdr"]) for s in range(701,711)):.1f}' for p in P))
for b in ('QMAODV','AOMDV','HQA-R','AODV'):
    d=[st.mean(float(ix[(f'{k}-gm40','H-SAQMAODV',s)]['pdr'])-float(ix[(f'{k}-gm40',b,s)]['pdr']) for k in ('K0','K1','K2')) for s in range(701,711)]
    m,h=ci(d); ch=[st.mean(float(ix[(f'{k}-gm40','H-SAQMAODV',s)]['pdr'])-float(ix[(f'{k}-gm40',b,s)]['pdr']) for s in range(701,711)) for k in ('K0','K1','K2')]
    print(f'  H-{b}: {m:+.2f}±{h:.2f} p={wilcoxon(d).pvalue:.1e} K0 {ch[0]:+.2f} K1 {ch[1]:+.2f} K2 {ch[2]:+.2f}')
d=[st.mean(float(ix[(f'{k}-gm40','H-SAQMAODV+AR',s)]['pdr'])-float(ix[(f'{k}-gm40','H-SAQMAODV',s)]['pdr']) for k in ('K0',)) for s in range(701,711)]
print('  AR-H K0', ci(d))

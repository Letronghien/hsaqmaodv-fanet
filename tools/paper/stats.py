"""Statistics reported in the manuscript (Tables 4-6, Sections 4.1-4.5) from results/test-*/runs.csv.

  python3 tools/paper/stats.py results/
"""
import csv,statistics as st,math,json,sys
from scipy.stats import wilcoxon, t as tdist
B=sys.argv[1].rstrip('/')+'/'  # results directory
def load(s): return [r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
T1=load('test-t1'); T4=load('test-t4'); T2=load('test-t2'); T3=load('test-t3')
cond=lambda r:r['label'].split('/')[0]; var=lambda r:r['label'].split('/')[1]
def ci(d):
    m=st.mean(d); h=tdist.ppf(0.975,len(d)-1)*st.stdev(d)/math.sqrt(len(d)); return m,h
def holm(ps):
    o=sorted(range(len(ps)),key=lambda i:ps[i]); adj=[0]*len(ps); run=0
    for k,i in enumerate(o): run=max(run,min(1,(len(ps)-k)*ps[i])); adj[i]=run
    return adj
P=['AODV','AOMDV','PMAODV','QMAODV','HQA-R','H-SAQMAODV','H-SAQMAODV+AR']
C=[f'{k}-v{v}' for k in ('K0','K1','K2') for v in (10,40,70)]
out={}
# Table 4 means + per-cell wilcoxon vs H-SAQ, Holm over table
idx={(cond(r),var(r),r['arg_run']):r for r in T1+T4}
cells=[];ps=[]
for p in P:
  for c in C:
    v=[float(idx[(c,p,str(s))]['pdr']) for s in range(701,731)]
    cells.append((p,c,st.mean(v)))
    if p!='H-SAQMAODV':
      d=[float(idx[(c,'H-SAQMAODV',str(s))]['pdr'])-x for s,x in zip(range(701,731),v)]
      ps.append((p,c,wilcoxon(d).pvalue))
adj=holm([x[2] for x in ps]); sig={(a,b):q<0.05 for (a,b,_),q in zip(ps,adj)}
print('TABLE4')
for p in P:
  print(p,' '.join(f"{m:.2f}{'*' if sig.get((p,c)) else ''}" for (pp,c,m) in cells if pp==p))
# step comparisons (overall + per channel), paired over 270
def pair(a,b,rows=T1+T4,conds=C,seeds=range(701,731)):
  res={}
  for ch in ('K0','K1','K2',''):
    d=[float(idx[(c,a,str(s))]['pdr'])-float(idx[(c,b,str(s))]['pdr']) for c in conds if c.startswith(ch) for s in seeds]
    m,h=ci(d); res[ch or 'all']=(m,h,wilcoxon(d).pvalue if any(d) else 1)
  return res
steps=[('AOMDV','AODV'),('PMAODV','AODV'),('PMAODV','AOMDV'),('QMAODV','PMAODV'),('H-SAQMAODV','QMAODV'),('H-SAQMAODV','HQA-R'),('H-SAQMAODV','AOMDV'),('H-SAQMAODV','AODV'),('H-SAQMAODV+AR','H-SAQMAODV'),('HQA-R','QMAODV')]
pv=[];R={}
for a,b in steps: R[(a,b)]=pair(a,b); pv.append(R[(a,b)]['all'][2])
ad=holm(pv)
print('STEPS')
for (a,b),q in zip(steps,ad):
  r=R[(a,b)]; print(f"{a} - {b}: "+' '.join(f"{k} {m:+.2f}±{h:.2f}" for k,(m,h,_) in r.items())+f" pHolm {q:.1e}")
print('TABLE5')
t5=[('AOMDV+R3','AOMDV'),('H-SAQMAODV','AOMDV+R3'),('H-SAQMAODV','QMAODV+R3'),('H-SAQMAODV','H-SAQMAODV-noR3'),('H-SAQMAODV-noR3','QMAODV'),('QMAODV+R3','QMAODV'),('H-SAQMAODV+AR-noGate','H-SAQMAODV+AR')]
pv=[];RR={}
for a,b in t5: RR[(a,b)]=pair(a,b); pv.append(RR[(a,b)]['all'][2])
for (a,b),q in zip(t5,holm(pv)):
  r=RR[(a,b)]; print(f"{a} - {b}: "+' '.join(f"{k} {m:+.2f}±{h:.2f}" for k,(m,h,_) in r.items())+f" pHolm {q:.1e}")
print('TABLE6')
g=lambda rs,k: st.mean(float(r[k]) for r in rs)
for p in P:
  row=[]
  for k in ('delay_ms','nrl'):
    for ch in ('K0','K1','K2'):
      rs=[r for r in T1 if var(r)==p and cond(r).startswith(ch)]; row.append(g(rs,k))
  print(p,' '.join(f'{x:.1f}' if i<3 else f'{x:.2f}' for i,x in enumerate(row)))
print('DIAG T1')
for p in P[1:]:
  rs=[r for r in T1 if var(r)==p]
  print(p,'choice %.1f%%'%(100*g(rs,'rso_choice')/g(rs,'rso_dec')),'breaks %.0f rerr %.0f'%(g(rs,'rso_linkBreaks'),g(rs,'rso_rerrSent')),'ctrlpk %.0f'%g(rs,'std_controlPackets'), 'repair %.0f ok %.0f'%(g(rs,'sa_repairStart'),g(rs,'sa_repairOk')) if 'sa_repairStart' in rs[0] else '', 'conn',rs[0].get('conn_frac'))
print('CTRL change H-SAQ vs QMAODV %.1f%%'%(100*(g([r for r in T1 if var(r)=='H-SAQMAODV'],'std_controlPackets')/g([r for r in T1 if var(r)=='QMAODV'],'std_controlPackets')-1)))
print('NRL change H-SAQ vs QMAODV %.1f%%'%(100*(g([r for r in T1 if var(r)=='H-SAQMAODV'],'nrl')/g([r for r in T1 if var(r)=='QMAODV'],'nrl')-1)))
for name,T,cs in (('T2',T2,['K0-N50','K0-N70','K1-N50','K1-N70','K2-N50','K2-N70']),('T3',T3,['K0-L100','K0-L500','K2-L100','K2-L500'])):
  print(name)
  for p in P:
    print(p,' '.join('%.2f'%g([r for r in T if r['label']==f'{c}/{p}'],'pdr') for c in cs))
  ix={(cond(r),var(r),r['arg_run']):r for r in T}
  for b in ('QMAODV','AOMDV','HQA-R'):
    d=[float(ix[(c,'H-SAQMAODV',str(s))]['pdr'])-float(ix[(c,b,str(s))]['pdr']) for c in cs for s in range(701,711)]
    m,h=ci(d); print(' H-SAQ -',b,f'{m:+.2f}±{h:.2f}', 'p %.1e'%wilcoxon(d).pvalue)

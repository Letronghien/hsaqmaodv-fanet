"""Figures 2 and 3 of the manuscript from results/test-*/runs.csv.

  python3 tools/paper/figs.py results/ <output directory>
"""
import csv,statistics as st,math,sys
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
B=sys.argv[1].rstrip('/')+'/'; O=sys.argv[2]  # results directory, output directory
plt.rcParams.update({'font.family':'serif','font.serif':['Liberation Serif','Times New Roman'],'font.size':7,'axes.linewidth':0.6,
 'xtick.major.width':0.5,'ytick.major.width':0.5,'lines.linewidth':1.0,'lines.markersize':3.2,'legend.fontsize':6.5,'axes.titlesize':7.5})
def load(s): return [r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
T1,T2,T3=load('test-t1'),load('test-t2'),load('test-t3')
P=['AODV','AOMDV','PMAODV','QMAODV','HQA-R','H-SAQMAODV','H-SAQMAODV+AR']
sty={'AODV':('#7f7f7f','v',':'),'AOMDV':('#1f77b4','s','--'),'PMAODV':('#17becf','D','--'),'QMAODV':('#2ca02c','^','-.'),
     'HQA-R':('#9467bd','x','-.'),'H-SAQMAODV':('#d62728','o','-'),'H-SAQMAODV+AR':('#ff7f0e','*','-')}
def mci(rs):
    v=[float(r['pdr']) for r in rs]; return st.mean(v),1.96*st.stdev(v)/math.sqrt(len(v))
def line(ax,xs,getrows):
    for p in P:
        c,mk,ls=sty[p]; m=[mci(getrows(x,p)) for x in xs]
        ax.errorbar(xs,[a for a,_ in m],yerr=[b for _,b in m],color=c,marker=mk,ls=ls,capsize=1.5,elinewidth=0.5,label=p,lw=1.3 if p.startswith('H-SAQ') else 0.9)
    ax.grid(alpha=0.25,lw=0.4)
# Figure 2
fig,axs=plt.subplots(1,3,figsize=(5.75,2.25))
for ax,k,t in zip(axs,('K0','K1','K2'),('(a) K0, ideal disc','(b) K1, mild fading','(c) K2, strong fading')):
    line(ax,[10,40,70],lambda v,p:[r for r in T1 if r['label']==f'{k}-v{v}/{p}'])
    ax.set_title(t); ax.set_xlabel('Maximum speed (m/s)'); ax.set_xticks([10,40,70])
axs[0].set_ylabel('PDR (%)')
h,l=axs[0].get_legend_handles_labels(); fig.legend(h,l,loc='upper center',ncol=7,frameon=False,bbox_to_anchor=(0.5,1.0),handlelength=2.2,columnspacing=0.9)
fig.tight_layout(rect=(0,0,1,0.9)); fig.savefig(O+'/fig2.png',dpi=400)
# Figure 3
fig,axs=plt.subplots(1,2,figsize=(5.75,2.25))
def dens(n,p,k='K1'):
    return [r for r in T1 if r['label']==f'{k}-v40/{p}'] if n==30 else [r for r in T2 if r['label']==f'{k}-N{n}/{p}']
def load_(L,p,k='K2'):
    return [r for r in T1 if r['label']==f'{k}-v40/{p}'] if L==250 else [r for r in T3 if r['label']==f'{k}-L{L}/{p}']
line(axs[0],[30,50,70],dens); axs[0].set_xlabel('Number of UAVs'); axs[0].set_title('(a) Density, channel K1'); axs[0].set_xticks([30,50,70])
line(axs[1],[100,250,500],load_); axs[1].set_xlabel('Offered load (kbit/s)'); axs[1].set_title('(b) Offered load, channel K2'); axs[1].set_xticks([100,250,500])
axs[0].set_ylabel('PDR (%)')
h,l=axs[0].get_legend_handles_labels(); fig.legend(h,l,loc='upper center',ncol=7,frameon=False,bbox_to_anchor=(0.5,1.0),handlelength=2.2,columnspacing=0.9)
fig.tight_layout(rect=(0,0,1,0.9)); fig.savefig(O+'/fig3.png',dpi=400)

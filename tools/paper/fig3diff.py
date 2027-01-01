"""Figure 3: paired PDR difference H-SAQMAODV - QMAODV against density and offered load (30 seeds)."""
import csv,statistics as st,math,sys
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
from scipy.stats import t as tdist
B=sys.argv[1].rstrip('/')+'/'; O=sys.argv[2]
plt.rcParams.update({'font.family':'serif','font.serif':['Liberation Serif','Times New Roman'],'font.size':8.5,'axes.linewidth':0.6,
 'lines.linewidth':1.3,'lines.markersize':4,'legend.fontsize':7.5,'axes.titlesize':8.5})
L=lambda s:[r for r in csv.DictReader(open(B+s+'/runs.csv')) if r.get('pdr')]
R=L('test-t1')+L('test-t2')+L('supp2b')+L('test-t3')+L('supp2c')
ix={(r['label'].split('/')[0],r['label'].split('/')[1],int(r['arg_run'])):r for r in R}
def diff(c):
    d=[float(ix[(c,'H-SAQMAODV',s)]['pdr'])-float(ix[(c,'QMAODV',s)]['pdr']) for s in range(701,731)]
    return st.mean(d), tdist.ppf(.975,29)*st.stdev(d)/math.sqrt(30)
sty={'K0':('#1f77b4','s','--','K0, ideal disc'),'K1':('#2ca02c','^','-.','K1, mild fading'),'K2':('#d62728','o','-','K2, strong fading')}
fig,axs=plt.subplots(1,2,figsize=(5.9,2.5))
for k in ('K0','K1','K2'):
    c,mk,ls,lab=sty[k]; xs=[30,50,70]; ds=[diff(f'{k}-v40') if n==30 else diff(f'{k}-N{n}') for n in xs]
    axs[0].errorbar(xs,[a for a,_ in ds],yerr=[b for _,b in ds],color=c,marker=mk,ls=ls,capsize=2,elinewidth=0.6,label=lab)
for k in ('K0','K2'):
    c,mk,ls,lab=sty[k]; xs=[100,250,500]; ds=[diff(f'{k}-v40') if L_==250 else diff(f'{k}-L{L_}') for L_ in xs]
    axs[1].errorbar(xs,[a for a,_ in ds],yerr=[b for _,b in ds],color=c,marker=mk,ls=ls,capsize=2,elinewidth=0.6,label=lab)
for ax,t,xl,xt in ((axs[0],'(a) Density','Number of UAVs',[30,50,70]),(axs[1],'(b) Offered load','Offered load (kbit/s)',[100,250,500])):
    ax.axhline(0,color='k',lw=0.7,ls=':'); ax.set_title(t); ax.set_xlabel(xl); ax.set_xticks(xt); ax.grid(alpha=0.25,lw=0.4)
axs[0].set_ylabel('PDR difference (points)')
h,l=axs[0].get_legend_handles_labels(); fig.legend(h,l,loc='upper center',ncol=3,frameon=False,bbox_to_anchor=(0.5,1.0))
fig.tight_layout(rect=(0,0,1,0.88)); fig.savefig(O+'/fig3.png',dpi=400)

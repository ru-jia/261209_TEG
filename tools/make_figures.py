"""Make the 10 Dec 2026 bench figures for the portfolio (spreads 3-5).

Reads the CSVs in data/ and writes each figure as SVG (text stays editable)
and PNG into figures/. Run from anywhere:  python tools/make_figures.py
Style: hairlines, greys, one accent colour, no dual axes, direct labels.

F1  spread 3  TEG voltage follows the temperature gap (ice on/off)
F3  spread 4  capacitor calibration, ln V decay alone and with 9.94 kOhm
F4  spread 4  low-voltage trap (three idle-charge checks, from the bench log)
F5  spread 5  same -35 mV step under P only, PI and the harvest estimator
F6  spread 5  ice disturbance in estimator mode: dT, harvest estimate,
              store voltage, sensing rate
"""
import os, csv
import numpy as np
import matplotlib as mpl
mpl.use('Agg')
import matplotlib.pyplot as plt

# ---- loading the logger CSVs ----
import datetime as dt
ROOT=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..')
D=os.path.join(ROOT,'data')+os.sep
OUT=os.path.join(ROOT,'figures'); os.makedirs(OUT,exist_ok=True)
def load(fn):
    rows=[]
    for L in open(D+fn):
        if L.startswith('#') or L.startswith('clock'): continue
        p=L.rstrip('\n').split(',')
        if len(p)<10 or not p[1].isdigit(): continue
        try: c=dt.datetime.fromisoformat(p[0])
        except: continue
        rows.append((c,p))
    return rows
def tsec(c): return c.hour*3600+c.minute*60+c.second+c.microsecond/1e6
def logger(fn):
    out=[]
    for c,p in load(fn):
        if len(p)<21: continue
        try:
          r=dict(t=tsec(c),mode=p[2],vout=int(p[7]),vst=int(p[8]),e=int(p[9]),ef=int(p[10]),iv=int(p[11]),ev=int(p[12]),
                 teg=float(p[15]) if p[15] else np.nan, err=int(p[20]))
          r['pobs']=float(p[22]) if len(p)>=23 and p[22] else np.nan
        except ValueError: continue
        out.append(r)
    return out
def hms(s): h,m,*x=s.split(':'); return int(h)*3600+int(m)*60+(float(x[0]) if x else 0)

# ---- plot style ----
mpl.rcParams.update({'font.family':'Inter','font.size':7.5,'svg.fonttype':'none','axes.linewidth':0.5,
 'axes.edgecolor':'#9a9a9a','axes.labelcolor':'#444444','xtick.color':'#666666','ytick.color':'#666666',
 'xtick.major.width':0.5,'ytick.major.width':0.5,'xtick.major.size':2.5,'ytick.major.size':2.5,
 'axes.spines.top':False,'axes.spines.right':False,'axes.grid':True,'grid.color':'#e6e6e6','grid.linewidth':0.4,
 'lines.linewidth':1.0,'axes.titlesize':8.5,'axes.titleweight':'medium','axes.titlelocation':'left','axes.titlecolor':'#191919',
 'legend.frameon':False,'figure.dpi':200,'savefig.dpi':300})
INK='#191919'; QUIET='#666666'; GREY='#9a9a9a'; LIGHT='#cfcfcf'
BLUE='#257de0'; ORANGE='#f47230'; AQUA='#00b894'
def save(fig,name):
    fig.savefig(os.path.join(OUT,name+'.svg'),bbox_inches='tight',pad_inches=0.05)
    fig.savefig(os.path.join(OUT,name+'.png'),bbox_inches='tight',pad_inches=0.05)

# ---- spread 3 ----
R=logger('261210_161937_clean_runs_PI_vs_obs.csv')
M=list(csv.DictReader(open(D+'261210_meter_thermocouple.csv')))
def num(s):
    try: return float(s)
    except: return None
therm=[]
for m in M:
    c=m['clock_local'].lstrip('~').split('–')[0].strip()
    h,c_=num(m['hot_face_c']),num(m['cold_face_c'])
    if h is None or c_ is None or c.count(':')<1: continue
    t=hms(c)
    if t<hms('12:02'): continue   # before 11:44 the cold probe hung in air
    therm.append((t,h,c_,h-c_))
therm=np.array(therm)
def tm(s): return (s-hms('16:57:34.8'))/60
def bins(rows,key,w=30,t0=None,t1=None,agg=np.nanmedian):
    t=np.array([r['t'] for r in rows]); v=np.array([r[key] for r in rows],float)
    edges=np.arange(t0,t1+w,w); out=[]
    for a in edges[:-1]:
        s=v[(t>=a)&(t<a+w)]
        if len(s) and not np.all(np.isnan(s)): out.append((a+w/2,agg(s)))
    return np.array(out)
T0,T1=hms('16:57:34.8'),hms('18:06:00')
ON,LIM,OFF=hms('17:16'),hms('17:35:30'),hms('17:48:45')
# ---------- F1: voltage follows the gap ----------
fig,ax=plt.subplots(2,1,figsize=(6.6,3.6),sharex=True,gridspec_kw={'hspace':0.18})
th=therm[(therm[:,0]>=T0-120)&(therm[:,0]<=T1)]
ax[0].plot(tm(th[:,0]),th[:,3],color=ORANGE,lw=1.0,marker='o',ms=3.2,mec='white',mew=0.6)
ax[0].set_ylabel('ΔT across TEG (°C)'); ax[0].set_ylim(10,24)
tg=bins([r for r in R if r['ev']==1],'teg',30,T0,T1)
ax[1].plot(tm(tg[:,0]),tg[:,1],color=INK,lw=1.0)
ax[1].set_ylabel('TEG voltage (mV)'); ax[1].set_ylim(80,135)
for a in ax:
    for x,lab in ((ON,'ice on'),(OFF,'ice off')):
        a.axvline(tm(x),color=GREY,lw=0.6,ls=(0,(3,3)),zorder=0)
for x,lab in ((ON,'ice on 17:16'),(OFF,'ice off 17:48')):
    ax[0].text(tm(x)+0.6,23.2,lab,color=QUIET,fontsize=6.8,va='top')
ax[0].set_title('The TEG voltage follows the temperature gap, up and back down',pad=6)
ax[1].set_xlabel('minutes from 16:57, 10 Dec 2026 (bench: hot plate level 3; ice pack on the heat sink)')
ax[0].text(0.0,1.02,'thermocouples on the hot face and the heat sink',transform=ax[0].transAxes,fontsize=6.5,color=QUIET,va='bottom') if False else None
ax[1].text(tm(T1),104,'loaded by the LTC3108,\n30 s medians of ADS1115 reads',fontsize=6.3,color=QUIET,ha='right',va='bottom')
save(fig,'F1_spread3_voltage_follows_gap')

# ---- spreads 4 and 5 ----
A=logger('261210_123836_step1_idle_charge.csv')+logger('261210_161937_clean_runs_PI_vs_obs.csv')
t=np.array([r['t'] for r in A]); v=np.array([r['vst'] for r in A],float)
def med(t0,t1,w,arr):
    out=[]
    for a in np.arange(t0,t1,w):
        s=arr[(t>=a)&(t<a+w)]
        if len(s): out.append((a+w/2,np.median(s)))
    return np.array(out)
# ---------- F5 step overlay ----------
fig,a=plt.subplots(figsize=(4.6,2.8))
runs=[('15:23:11',3790,'P only',GREY,'—'),('16:25:28.8',3750,'PI',INK,''),('16:57:34.8',3710,'harvest estimator',BLUE,'')]
end=18*60
for s,sp,lab,col,_ in runs:
    t0=hms(s); m=med(t0,t0+end,15,v)
    a.plot((m[:,0]-t0)/60,m[:,1]-sp,color=col,lw=1.1 if col!=GREY else 0.9)
tt=np.linspace(0,end,200); a.plot(tt/60,35*np.exp(-tt/233),color=GREY,lw=0.7,ls=(0,(3,3)))
a.axhline(0,color='#9a9a9a',lw=0.5)
a.set_xlim(0,18); a.set_ylim(-12,40)
a.set_xlabel('minutes after the setpoint step'); a.set_ylabel('store voltage − setpoint (mV)')
a.text(18.3,-8,'P only',color=QUIET,fontsize=6.8,va='center',clip_on=False)
a.text(18.3,-4.6,'PI',color=INK,fontsize=6.8,va='center',clip_on=False)
a.text(18.3,1.2,'estimator',color=BLUE,fontsize=6.8,va='center',clip_on=False)
a.text(3.6,24,'model, τ = 233 s',color=QUIET,fontsize=6.6)
a.set_title('All three reach the target; only the estimator stays there',pad=6)
a.text(0,-0.27,'Same −35 mV step on the 0.17 F store, three controllers, 10 Dec (15:23, 16:25, 16:57). 15 s medians.',transform=a.transAxes,fontsize=6.0,color=QUIET)
save(fig,'F5_spread5_step_response_P_PI_estimator')
# ---------- F6 story strip ----------
R=logger('261210_161937_clean_runs_PI_vs_obs.csv')
tr=np.array([r['t'] for r in R]); ev=np.array([r['ev'] for r in R]); vs=np.array([r['vst'] for r in R],float)
po=np.array([r['pobs'] for r in R],float); iv=np.array([r['iv'] for r in R],float)
T0,T1=hms('16:57:34.8'),hms('18:06:00'); ON,LIM,OFF=hms('17:16'),hms('17:35:30'),hms('17:48:45')
w=30; edges=np.arange(T0,T1,w); X=(edges+w/2-T0)/60
rate=[ev[(tr>=e)&(tr<e+w)].sum()/w for e in edges]
vst=[np.median(vs[(tr>=e)&(tr<e+w)]) for e in edges]
pob=[np.nanmedian(po[(tr>=e)&(tr<e+w)]) for e in edges]
M=list(csv.DictReader(open(D+'261210_meter_thermocouple.csv')))
th=[]
for m in M:
    try: h=float(m['hot_face_c']); c=float(m['cold_face_c'])
    except: continue
    s=hms(m['clock_local'].lstrip('~').split('–')[0].strip())
    if T0-120<=s<=T1: th.append(((s-T0)/60,h-c))
th=np.array(th)
fig,ax=plt.subplots(4,1,figsize=(6.6,5.6),sharex=True,gridspec_kw={'hspace':0.22,'height_ratios':[1,1,1.2,1]})
ax[0].plot(th[:,0],th[:,1],color=ORANGE,marker='o',ms=3,mec='white',mew=0.6); ax[0].set_ylabel('ΔT (°C)'); ax[0].set_ylim(10,24)
ax[1].plot(X,pob,color=INK); ax[1].set_ylabel('harvest estimate\n(µW)'); ax[1].set_ylim(0,max(np.nanmax(pob)*1.08,260))
ax[2].plot(X,np.array(vst)/1000,color=BLUE); ax[2].axhline(3.71,color=GREY,lw=0.6,ls=(0,(3,3)))
ax[2].set_ylabel('store voltage (V)'); ax[2].set_ylim(3.68,3.80)
ax[2].text(0.5,3.707,'setpoint 3.71 V',color=QUIET,fontsize=6.5,va='top')
ax[3].plot(X,rate,color=INK,lw=0.9); ax[3].axhline(5,color=GREY,lw=0.5,ls=(0,(1,2)))
ax[3].text(1,5.3,'5 Hz ceiling (imax)',color=QUIET,fontsize=6.3)
ax[3].set_ylabel('sensing rate (Hz)'); ax[3].set_ylim(0,11)
for a_ in ax:
    for x in (ON,LIM,OFF): a_.axvline((x-T0)/60,color=GREY,lw=0.6,ls=(0,(3,3)),zorder=0)
import matplotlib.transforms as mt
bt_=mt.blended_transform_factory(ax[0].transData,ax[0].transAxes)
ax[0].text((ON-T0)/60,1.04,'ice on 17:16',transform=bt_,color=QUIET,fontsize=6.6,ha='center')
ax[0].text((LIM-T0)/60,1.04,'ceiling → 10 Hz',transform=bt_,color=QUIET,fontsize=6.6,ha='center')
ax[0].text((OFF-T0)/60,1.04,'ice off 17:48',transform=bt_,color=QUIET,fontsize=6.6,ha='center')
ax[0].set_title('When the gap grows, the node spends the extra energy on sensing',pad=18)
ax[3].set_xlabel('minutes from 16:57, 10 Dec 2026 · estimator mode throughout · 30 s bins')
save(fig,'F6_spread5_ice_disturbance_story')
# ---------- F3 capacitor calibration ----------
rows=load('261210_102511_k0_baseline.csv')
bt=np.array([tsec(c) for c,p in rows if int(p[1])>1_000_000]); bv=np.array([int(p[9]) for c,p in rows if int(p[1])>1_000_000],float)
fig,a=plt.subplots(figsize=(3.4,2.6)); ks=[]
for (s0,s1,col,lab) in (('10:50:00','11:37:00',GREY,'store alone'),('11:48:15','11:57:50',INK,'with 9.94 kΩ')):
    sel=(bt>=hms(s0))&(bt<hms(s1)); x=(bt[sel]-bt[sel][0]); y=np.log(bv[sel]/bv[sel][:20].mean())
    k=-np.polyfit(x,y,1)[0]
    a.plot(x/60,y,color=col,lw=0.9); print(lab,k); ks.append(k)
    a.text(28 if col==GREY else 11,-0.03 if col==GREY else y[-1],f'{lab}\nk = {k/10**np.floor(np.log10(k)):.1f}×10^{int(np.floor(np.log10(k)))} s⁻¹'.replace('^-6','⁻⁶').replace('^-4','⁻⁴'),color=col if col!=GREY else QUIET,fontsize=6.4,va='top' if col==GREY else 'center')
a.set_xlabel('minutes'); a.set_ylabel('ln (V / V₀)'); a.set_xlim(0,50)
a.set_title('Measuring the store: 0.17 F',pad=6)
a.text(0,-0.33,f'C = 1 / (R (k_R − k₀)) = {1/(9940*(ks[1]-ks[0])):.3f} F. 10 Dec, 10:50–11:58.',transform=a.transAxes,fontsize=6.0,color=QUIET)
save(fig,'F3_spread4_capacitor_calibration')
# ---------- F4 low-voltage trap ----------
fig,a=plt.subplots(figsize=(3.0,2.4))
pts=np.array([(3.27,-4),(3.50,38),(4.20,43)])
a.axvspan(3.1,3.4,color='#f2f2f2',lw=0,zorder=0)
a.plot(pts[:,0],pts[:,1],color=INK,lw=0.8); a.plot(pts[:,0],pts[:,1],'o',color=INK,ms=3.6,mec='white',mew=0.6)
a.axhline(0,color=GREY,lw=0.5)
a.set_xlim(3.1,4.3); a.set_ylim(-15,55)
a.set_xlabel('store voltage (V)'); a.set_ylabel('net idle charging (µW)')
a.text(3.125,52,'below ≈ 3.4 V\nthe harvester\ncan’t hold its\n3.3 V output',color=QUIET,fontsize=6.2,va='top')
for x,y in pts: a.text(x+0.03,y-6 if x<3.4 else (y-8 if x<4 else y+3),f'{y:+.0f}'.replace('-','−'),color=INK,fontsize=6.5)
a.set_title('The low-voltage trap',pad=6)
a.text(0,-0.34,'Three idle-charge checks at ΔT ≈ 12–13 °C, 10 Dec.',transform=a.transAxes,fontsize=6.0,color=QUIET)
save(fig,'F4_spread4_low_voltage_trap')

import sys, numpy as np
sys.path.insert(0,'/home/dylan/AIWorkspace/PROJECTS/Coolscan/nkscan-film')
import perf4000.dllmeasure as dm
D='/home/dylan/AIWorkspace/PROJECTS/Coolscan/gem-re/wine32/drive_c/drag/'
src=np.fromfile(D+'src_rocC_x257.bin',np.uint16).reshape(2275,1469,3)
rec=dm.records(src, block_step=1, mask_mode=6, dpi=4000)
n=12922
print('shapes',rec['flag'].shape,rec['level'].shape,rec['weight'].shape,'n=',rec['flag'].shape[0])
print('ctx',rec['ctx'])
dll=np.fromfile(D+'p119_records_measure.bin',np.float32).reshape(n,3,6)
dflag,dlevel,dnoise,dw=dll[:,:,0],dll[:,:,1],dll[:,:,2],dll[:,:,5]
# port values cast to f32 the way the DLL stores them
pflag=rec['flag'].astype(np.float32)
plevel=rec['level'].astype(np.float32)
pnoise=rec['noise'].astype(np.float32)
pw=rec['weight'].astype(np.float32)
flat=lambda a: a.reshape(-1)
# exact match of (flag,level,noise)
mex=(flat(pflag)==flat(dflag))&(flat(plevel)==flat(dlevel))&(flat(pnoise)==flat(dnoise))
print('exact (flag,level,noise) matches:',mex.sum(),'/',mex.size)
# flag alone
mf=flat(pflag)==flat(dflag)
print('flag-only matches:',mf.sum())
ml=flat(plevel)==flat(dlevel)
mn=flat(pnoise)==flat(dnoise)
print('level-only exact:',ml.sum(),'noise-only exact:',mn.sum())
# near matches rel tol 2e-6
def near(a,b,rtol=2e-6):
    d=np.abs(a-b); ok=np.where(b!=0, d/np.maximum(np.abs(b),1e-30) <= rtol, d < 1e-6)
    return ok
print('near level:',near(flat(plevel),flat(dlevel)).sum(),'near noise:',near(flat(pnoise),flat(dnoise)).sum())
# show first few mismatches (flag,level,noise)
idx=np.where(~mex)[0][:8]
for i in idx:
    k=i//3; c=i%3
    print('rec',k,'ch',c,'dll',(dflag[k,c],dlevel[k,c],dnoise[k,c]),'port',(pflag[k,c],plevel[k,c],pnoise[k,c]))
# ratios on mismatching level
mm=~mex
r=np.where(ml)[0]
# check constant multiple hypothesis: per-channel ratio of level sums / noise sums
for c in range(3):
    sl,sn=sl_=None,None
    dl=f16 if False else flat(dlevel)
    print('ch',c,'level ratio port/dll mean:', (flat(plevel)[c::3]/flat(dlevel)[c::3]).mean(),
          'noise ratio:', (flat(pnoise)[c::3]/flat(dnoise)[c::3]).mean())
# weight compare
print('weight exact:',(flat(pw)==flat(dw.reshape(-1))).sum() if dw.size==n else 'weight shape diff', dw.shape)
print('first dll weights',dw[:6],'port',pw[:6])

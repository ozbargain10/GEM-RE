import numpy as np
D='/home/dylan/AIWorkspace/PROJECTS/Coolscan/gem-re/wine32/drive_c/drag/'
raw=np.fromfile(D+'p119_records_measure.bin',np.uint8)
print('bytes',raw.size, ' /38766 =', raw.size/38766, ' /12922 =', raw.size/12922)
f32=raw.view(np.dtype('<f4'))
print('f32 first 48:'); print(f32[:48])
print('u16 first 48:'); print(raw.view(np.dtype('<u2'))[:48])
print('i16 first 48:'); print(raw.view(np.dtype('<i2'))[:48])
src=np.fromfile(D+'src_rocC_x257.bin',np.uint16)
H,W=2275,1469
print('src samples',src.size,'expect',H*W*3)
inter=src.reshape(H,W,3)
print('inter ch means',inter[:,:,0].mean(),inter[:,:,1].mean(),inter[:,:,2].mean(),'minmax',inter.min(),inter.max())
plan=src.reshape(3,H,W)
print('planar ch means',plan[0].mean(),plan[1].mean(),plan[2].mean())

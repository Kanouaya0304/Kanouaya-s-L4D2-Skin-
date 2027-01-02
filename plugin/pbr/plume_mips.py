"""Reconstruct two independent linear chains from project artwork, not screen tuning."""
from pathlib import Path
import json,re,sys
import numpy as np
from PIL import Image
here=Path(__file__).resolve().parent
src=here.parent/'src'
def bases():
    s=(src/'vfx_textures_dds.h').read_text()
    assert re.search(r'512, 256, 7, 1485456, 174752.*PLUME_ATLAS',s)
    blob=bytes(int(x,16) for x in re.findall('0x(..)',s.split('vfx_tex_blob')[1][:12000000]))
    x=np.asarray(Image.frombytes('RGBA',(512,256),blob[1485456:1485456+131072],'bcn',3),float)/255
    return np.split(x,2,axis=1)
def match(x,weight,target):
    # Solve mean(min(1,scale*x)*weight)=target with saturation.
    lo=0.;hi=1.
    for _ in range(60):
        if (np.minimum(1,x*hi)*weight).mean()>=target-1e-12:break
        hi*=2
    else:raise ValueError('unreachable coverage')
    for _ in range(48):
        mid=(lo+hi)/2
        if (np.minimum(1,x*mid)*weight).mean()<target:lo=mid
        else:hi=mid
    return np.minimum(1,x*hi)
def build():
    stats=np.array(json.loads((here/'plume_stats.json').read_text())).reshape(9,2,4)
    assert np.isfinite(stats).all() and (stats>0).all() and (stats<=1).all()
    out=[]
    for i,x in enumerate(bases()):
        a=x[:,:,3];c=x[:,:,:3]
        c=np.where(c<=.04045,c/12.92,((c+.055)/1.055)**2.4)
        levels=[]
        for k in range(9):
            w=256>>k
            def box(v):return v.reshape(w,256//w,w,256//w).mean((1,3))
            mask=box(a)
            alpha=match(mask,1,stats[k,i,0])
            rgb=[]
            for j in (2,1,0):
                col=box(c[:,:,j]*a)/np.maximum(mask,1e-15)
                rgb.append(match(col,alpha,stats[k,i,j+1]))
            data=np.rint(np.stack(rgb+[alpha],axis=2)*255).astype('uint8')
            levels.append(data)
        out.append(levels)
    return out
if __name__=='__main__':
    dest=src/'fl_plume_mips.h'
    data=b''.join(x.tobytes() for chain in build() for x in chain)
    assert len(data)==699048
    text='/* pbr/plume_mips.py: two 9-level straight linear BGRA chains */\nstatic const unsigned char plume_bgra[] = {\n'
    text+=''.join(','.join(map(str,data[i:i+32]))+',\n' for i in range(0,len(data),32))+'};\n'
    if '--check' in sys.argv:
        if dest.read_bytes()!=text.encode():raise SystemExit('Stale plume header')
    else:dest.write_bytes(text.encode())

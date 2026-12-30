"""py -3.13 -B plugin/pbr/r99_shell_assets.py (RSX CAST, OpenGL normals)."""
import subprocess,tempfile,numpy as np
from PIL import Image
import sys,struct as st,re
from pathlib import Path as P
root=P(__file__).resolve().parents[2]
src=root/'plugin/src'
sys.path.insert(0,str(root.parent/'apex_flatline_skin_preview/scripts'))
from cast_reader import read_cast
sys.path.insert(0,str(root.parent/'l4d2_apex_flatline_toptier/stage4/work/v0.8.0/efct_audit'))
from rpak import RPak,PAK
u=st.unpack_from

rsx=root.parent/'apex_flatline_audio_probe/tools/rsx/rsx_nogui.exe'
model=r'mdl\Weapons\shellejects\shelleject_pistol.rmdl'
material=r'material\models\weapons\shellejects\shelleject_pistol_rgdp.rpak'

def export(work):
    for kind,path,args in [('mdl_',model,[]),('matl',material,['-matltextures','--nmlrecalc','opengl','--texturenames','semantic'])]:
        subprocess.run([rsx,'-nogui','-nocachedb','-export','-exportfullpaths',*args,
                        '--exporttypes',kind,'--exportfilter',path,'--exportdir','raw',PAK],
                       cwd=work,check=True,stdout=subprocess.DEVNULL,timeout=300)


def rotation(q):
    x,y,z,w=q
    return np.array([[1-2*(y*y+z*z),2*(x*y-w*z),2*(x*z+w*y)],
                     [2*(x*y+w*z),1-2*(x*x+z*z),2*(y*z-w*x)],
                     [2*(x*z-w*y),2*(y*z+w*x),1-2*(x*x+y*y)]])

def calibrate(radius):
    with RPak(PAK) as p:
        def deps(g):
            return {v for _,v in p.dependencies(p.assets[g])}
        shell=0xb9b29300ea46534a
        assert 0xa0f282fe95097096 in deps(shell)
        for guid,name,life,lo,hi in [(0x5541d5d326444b30,b'wpn_shelleject_pistol_fp',10,50,150),
                                     (0x96206fe59c6da309,b'wpn_shelleject_pistol',3,0,100)]:
            assert guid in deps(0x37fd73dc0cce113e) and shell in deps(guid)
            d=p.page_read(p.assets[guid].data,540)
            assert d[488:].split(b'\0')[0]==name
            ops={}
            for off in (0x188,0x198):
                x,y,k=u('<3I',d,off)
                for ptr in st.iter_unpack('<II',p.page_read((x,y),8*k)):
                    op,n,_,start=u('<HHIH',p.page_read(ptr,12))
                    ops[op]=p.page_read(ptr,start+n)[start:]
            assert u('<2f',ops[50])==(life,life)
            speed=u('<6f',ops[95],60)
            assert speed==(100,lo,0,100,hi,0)
            assert np.allclose(u('<4f',ops[55]),[0,0,-400,.01])
            if life==10: assert np.allclose(u('<2f',ops[99]),[.8,.8])
            print(name,life,speed)
        ptr=u('<II',p.page_read(p.assets[0x850350043bb12f79].head,8))
        d=p.page_read(ptr,10000)
        # Compact studio attachment: relative name, parent index, flags, local matrix.
        i,=[i for i in range(0,8000,4) if i+u('<H',d,i)[0]==d.index(b'shell\0')]
        bone=u('<H',d,i+2)[0]
        local=np.array(u('<12f',d,i+8)).reshape(3,4)
    gun=read_cast(next((root/'stage0/raw_models').rglob('r99_react_v23_outurbana_v_LOD0.cast')))[0].of_type('modl')[0]
    bones=gun.of_type('skel')[0].of_type('bone')
    b=bones[bone].properties
    assert b['n']=='shell' and bones[b['p'][0]].properties['n']=='def_c_base'
    A=rotation(b['lr'][0].astype(float))@local
    A[:,3]+=b['lp'][0]
    mdl=root/'stage1_v1/game/models/v_models/v_silenced_smg.mdl'
    d=mdl.read_bytes()
    n,o=u('<ii',d,240)
    sockets={}
    for i in range(o,o+n*92,92):
        key=d[i+u('<i',d,i)[0]:].split(b'\0')[0]
        sockets[key]=np.array(u('<12f',d,i+12)).reshape(3,4)
    L=sockets[b'shell']
    assert np.allclose(sockets[b'muzzle_flash'][:,[3,0]],[[0,0],[3.29,0],[20.67,1]],atol=1e-5)
    T=L[:,:3].T@A[:,:3]
    delta=L[:,:3].T@(A[:,3]-L[:,3])
    assert np.linalg.norm(delta)<1e-5
    print('transform',T,'delta',delta)
    # Read actual compiled idle frame using the Stage 1 decoder (3.10 SciPy).
    code="""import sys,site,pathlib
site.addsitedir(str(pathlib.Path.home()/'AppData/Roaming/Python/Python310/site-packages'))
import numpy as np
sys.path.insert(0,sys.argv[1])
import stage2_common as c,build_viewmodel as b
m=open(sys.argv[2],'rb').read()
n,p,_,x,*_=c.decode_mdl_anim_frame(m,b.seq_anim_ids(m,b.mdl_sequences(m)['idle']['offset'])[0],0)
y=c.compute_hierarchy(x,p)
print(*(np.linalg.inv(y[n.index('ValveBiped.Camera')])@y[65]).flatten())"""
    base=np.fromstring(subprocess.check_output(['py','-3.10','-B','-c',code,
        root.parent/'l4d2_apex_flatline_toptier/stage2/scripts',mdl]),sep=' ').reshape(4,4)
    def ads(k):
        return np.fromstring(re.search('r99_crouch_'+k+r'.*?\{([^}]+)',(src/'r99_ads_data.h').read_text())[1].replace('f',''),sep=',')
    pivot=ads('pivot_pos')
    # Bounding sphere vs outermost right plane of all gun meshes, including optics.
    points=np.vstack([m.properties['vp'] for m in gun.of_type('mesh')])
    edge=points[:,0].min()
    low=points[:,1].min()-sum(b.properties['lp'][0,1] for b in bones[:8])
    t=np.arange(10001)[:,None]*.001
    travel=-np.expm1(-.3*t)/.3
    for Q,dp in [(np.eye(3),0),(rotation(ads('hold_quat')),ads('hold_dpos'))]:
        B=Q@base[:3,:3]
        origin=pivot+dp+Q@(base[:3,3]-pivot)
        S=B@L[:,:3]@T
        start=origin+B@(L[:,3]+L[:,:3]@delta)+1.45*S[:,0]
        bounds=[]
        for vy in (50,150): # affine speed envelope; endpoints bound every intermediate trajectory
            v=S@[.438371147*100+.898794046*vy,-.898794046*100+.438371147*vy,0]
            path=start+travel*v+(t-travel)/.3*[0,0,-400]
            local_path=(path-origin)@B
            bounds.append(local_path)
            high=np.maximum.reduce(bounds)
            gap=np.maximum(edge-high[:,0],low-high[:,1]).min()-radius
            right=-path[:,1].max()-radius
            print('velocity',v,'gap',gap,'right',right)
            assert gap>0 and right>0 and v[1]<0
    return T,delta


def rows(a):
    return ''.join('{'+','.join('%.9ff'%x for x in row)+'},\n' for row in a)
def ints(a):
    return ''.join(','.join(map(str,a[i:i+24]))+',\n' for i in range(0,len(a),24))
with tempfile.TemporaryDirectory(dir=root/'plugin/build') as tmp:
    work=P(tmp)
    export(work)
    mesh=read_cast(next(work.rglob('shelleject_pistol_LOD0.cast')))[0].of_type('modl')[0].of_type('mesh')[0].properties
    p,n,uv,I=(mesh[k].astype(float if k!='f' else int) for k in ('vp','vn','u0','f'))
    assert p.shape==(154,3) and len(I)==504 and 0<=min(I)<=max(I)<154
    def tex(k):
        with Image.open(next(work.rglob('shelleject_pistol_'+k+'.png'))) as im:
            assert im.size==(128,128)
            return np.array(im.convert('RGBA'))
    col,spc,nml=map(tex,['col','spc','nml'])
    col[:,:,3]=tex('ao')[:,:,0]
    spc[:,:,3]=tex('gls')[:,:,0]
    nml[:,:,2]=0
    nml[:,:,3]=255 # GL green is flipped by shell_eject_ps30, never here.

def unit(a):return a/np.linalg.norm(a,axis=1)[:,None]
n=unit(n)
t=np.zeros_like(n);b=t.copy()
for ids in I.reshape(-1,3):
 a,c,d=ids
 dt,db=np.linalg.solve(uv[[c,d]]-uv[a],p[[c,d]]-p[a])
 t[ids]+=dt;b[ids]+=db
t=unit(t-n*(t*n).sum(1)[:,None])
sign=np.sign((np.cross(n,t)*b).sum(1))
assert np.isfinite(t).all() and all(abs(sign)==1)
V=np.c_[p*.8,n,uv,t,sign]
def lz(s):
 # Raw LZ4 block, greedy four-byte matches
 out=bytearray();seen={};i=start=0
 def ext(v):
  if v>=15:
   v-=15;out.extend(b'\xff'*(v//255));out.append(v%255)
 while i<=len(s)-12:
  key=s[i:i+4];j=seen.get(key);seen[key]=i
  if j is None:i+=1;continue
  k=4
  while i+k<len(s)-5 and s[j+k]==s[i+k]:k+=1
  m=i-start;out.append(min(m,15)*16+min(k-4,15));ext(m);out.extend(s[start:i]);out.extend((i-j).to_bytes(2,'little'));ext(k-4)
  for h in range(i+1,i+k):seen[s[h:h+4]]=h
  start=i=i+k
 m=len(s)-start;out.append(min(m,15)*16);ext(m);out.extend(s[start:])
 return out


T,delta=calibrate(np.linalg.norm(V[:,:3],axis=1).max())
header='// Generated by plugin/pbr/r99_shell_assets.py; Apex pistol LOD0, GL normals.\n'
header+='static const float r99_shell_eject_vertices[][12]={\n'+rows(V)+'};\n'
header+='static const WORD r99_shell_eject_indices[]={\n'+ints(I)+'};\n'
for key,a in zip(['col_ao','spc_gls','nml'],[col,spc,nml]):
    data=lz(a[:,:,[2,1,0,3]].tobytes())
    print(key,len(data))
    header+='static const BYTE r99_shell_eject_'+key+'[]={\n'+ints(data)+'};\n'
(src/'r99_shell_eject_assets.h').write_text(header,encoding='ascii')


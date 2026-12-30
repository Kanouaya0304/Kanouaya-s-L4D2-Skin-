"""Build the R99 Stage 0 KMAT directly from compiled LOD0, not preview SMDs."""
from pathlib import Path
from struct import unpack_from, pack
from zlib import crc32
import sys
import numpy as np
import lz4.block
from PIL import Image
from compile import strict_compile, array

import os
WORK = Path(__file__).resolve().parents[2]
ROOT = Path(os.environ.get('R99_ASSET_ROOT',WORK))
GAME = ROOT / "stage1_v1/game"
OUT = WORK / "release_v1/bin/neko/plugins/kanouaya_r99/renderer/kanouaya_r99_pbr.kmat"
SRC = WORK / "plugin/src"
OUTDOOR_NPZ = Path(r"f:\Gemini\l4d2_apex_flatline_toptier\stage4\logs\v0.23.0-b05\outdoor.npz")
RAW_NML_DIR = ROOT / "stage0/raw_nml_bc5"
RAW_NML_GUIDS = {
    "r99_react_v23_outurbana_main": "0xB05373518DBAFF6C",
    "hcog_r1": "0x71F324EB5ECCA8EF",
}
RAW_ILM_GUIDS = {
    "hcog_r1": "0x19B4D2ED2590CC49",
}
MAGIC = b"KNR99M04"
VERSION, CHUNKS = 3, 71

def read(buf, off, fmt='I'):
    return unpack_from('<'+fmt, buf, off)

def restore_uv1(data,idx,world):
    from scipy.spatial import cKDTree
    sys.path.insert(0,str(ROOT.parent/"apex_flatline_skin_preview/scripts"))
    from cast_reader import read_cast
    name='r99_react_v23_outurbana_'+('w' if world else 'v')+'_LOD0.cast'
    model=read_cast(next((ROOT/'stage0/raw_models').rglob(name)))[0].of_type('modl')[0]
    mesh=next(x.properties for x in model.of_type('mesh') if x.properties['n'].startswith('body_0_'))
    pos=mesh['vp'].astype(float)
    normals=mesh['vn'].astype(float)
    if world:
        pos=pos[:,[0,2,1]]*[1,-1,1]
        normals=normals[:,[0,2,1]]*[1,-1,1]
    pos+=data[:,:3].min(0)-pos.min(0)
    normals/=np.linalg.norm(normals,axis=1,keepdims=True)
    source=np.column_stack((pos,normals,mesh['u0']*32))
    target=data[:,:8].astype(float)
    target[:,6:]*=32
    src=mesh['f'].reshape(-1,3).astype(int)
    dst=idx.reshape(-1,3)
    # Three ordered corners, including reversed winding; disambiguate UV seams.
    orders=np.array([[0,1,2],[1,2,0],[2,0,1],[2,1,0],[1,0,2],[0,2,1]])
    combos=src[:,orders].reshape(-1,3)
    tree=cKDTree(source[combos].reshape(-1,24))
    delta,match=tree.query(target[dst].reshape(-1,24))
    if delta.max()>1e-4:
        raise ValueError(f'{name}: unmatched CAST corner {delta.max()}')
    uv=mesh['u1'][combos[match]].reshape(-1,2)
    pairs,inv=np.unique(np.column_stack((idx,uv)),axis=0,return_inverse=True)
    out=data[pairs[:,0].astype(int)].copy()
    out[:,12:14]=pairs[:,1:]
    assert np.array_equal(out[inv.reshape(-1),12:14],uv)
    print(name,len(dst),'triangles; UV1 seams',len(out)-len(data),'max residual',delta.max())
    return out,inv.reshape(-1).astype('<u4')

def model(world):
    path = GAME / ('models/w_models/weapons/w_smg_a.mdl' if world else 'models/v_models/v_silenced_smg.mdl')
    mdl, vvd, vtx = (path.with_suffix(ext).read_bytes() for ext in ('.mdl','.vvd','.dx90.vtx'))
    assert mdl[8:12] == vvd[8:12] == vtx[16:20]
    assert read(vvd,48) == (0,) and read(vtx,20) == (1,)
    n, = read(vvd,16)
    start,tstart = read(vvd,56,'II')
    verts = np.ndarray((n,8),'<f4',vvd,start+16,(48,4))
    tangents = np.ndarray((n,4),'<f4',vvd,tstart)
    ids = np.ndarray(n,'u1',vvd,start+12,(48,))
    assert np.all(np.ndarray(n,'u1',vvd,start+15,(48,)) == 1)
    bones=[]
    for i in ([0] if world else list(range(65,92))):
        off = read(mdl,160)[0] + i*216
        name = mdl[off+read(mdl,off)[0]:].split(b'\0')[0]
        bones.append(pack('<32s48sI',name,mdl[off+96:off+144],i))
    # Preserve all 27 1P weapon bones (def_c_base + 24 side panels + mag + detailD) + 1 3P root bone.
    if world:
        assert np.all(ids==0)
        slots = np.full(n,27,'u1')
    else:
        assert ids.min()==65 and ids.max()==91
        slots = (ids-65).astype('u1')
    meshes=[]
    bodies,base = read(mdl,232,'II')
    vb = read(vtx,32)[0]
    for b in range(bodies):
        body = base+16*b
        tb = vb+8*b
        count,offset = read(vtx,tb,'II')
        for j in range(count):
            m=body+read(mdl,body+12)[0]+148*j
            tm=tb+offset+8*j
            lod=tm+read(vtx,tm+4)[0]
            num,offset2=read(vtx,lod,'II')
            for k in range(num):
                sub=m+read(mdl,m+76)[0]+116*k
                subtx=lod+offset2+9*k
                mat,_,nv,first=read(mdl,sub,'4I')
                first+=read(mdl,m+84)[0]//48
                groups,gstart=read(vtx,subtx,'II')
                indices=[]
                for l in range(groups):
                    g=subtx+gstart+25*l
                    cnt,vo,ni,io,ns,so=read(vtx,g,'6I')
                    orig=np.ndarray(cnt,'<u2',vtx,g+vo+4,(9,))
                    ix=np.ndarray(ni,'<u2',vtx,g+io)
                    for r in range(ns):
                        strip=g+so+27*r
                        numix,begin=read(vtx,strip,'II')
                        assert vtx[strip+18]==1 and numix%3==0
                        indices.append(orig[ix[begin:begin+numix]])
                idx=np.concatenate(indices).astype('<u4')
                assert idx.max()<nv
                sl=slice(first,first+nv)
                data=np.zeros((nv,17),'<f4')
                data[:,:8]=verts[sl]
                data[:,8:12]=tangents[sl]
                data.view('u1')[:,56]=slots[sl]
                data[:,15]=1
                assert np.isfinite(data).all()
                if not meshes:
                    data,idx=restore_uv1(data,idx,world)
                    nv=len(data)
                meshes.append((nv,len(idx),mat,data.tobytes()+idx.tobytes()))
    return bones,meshes

def mips(img,srgb):
    # Exact area average over each 2x2 footprint; retain linear intermediates (matches Flatline).
    im=img.convert('RGBA')
    side=im.width
    assert (im.height==side or im.size in ((64,256),(128,256))) and not side&(side-1)
    data=bytearray(im.tobytes('raw','BGRA'))
    a=np.array(im,dtype=np.float32)/255.0
    if srgb:
        x=a[:,:,:3]
        x[:]=np.where(x<=.04045,x/12.92,((x+.055)/1.055)**2.4)
    while len(a)>1:
        if a.shape[1]==1:
            a=(a[::2]+a[1::2])*.5
        else:
            a=(a[::2,::2]+a[::2,1::2]+a[1::2,::2]+a[1::2,1::2])*.25
        enc=a.copy()
        if srgb:
            x=enc[:,:,:3]
            x[:]=np.where(x<=.0031308,12.92*x,1.055*np.maximum(x,0)**(1/2.4)-.055)
        data.extend(np.rint(np.clip(enc[:,:,[2,1,0,3]],0,1)*255).astype('u1').tobytes())
    return side,im.height.bit_length(),int(srgb),data,im.height

def textures(name,include_ilm=False):
    path=next((ROOT/'stage0/exported_files/texture').rglob(name+'_col.png')).parent
    def tex(tag):
        return Image.open(path/(name+'_'+tag+'.png')).convert('RGB')
    col=tex('col')
    yield mips(col,True)
    # Raw Apex BC5 signed-slope normal map (rsx --nmlrecalc none), matching pbr_surface_ps30.hlsl.
    nml_path=next(RAW_NML_DIR.rglob(RAW_NML_GUIDS[name]+'.png'))
    normal=Image.open(nml_path).convert('RGBA')
    assert normal.size==col.size and normal.getextrema()[2]==(0,0), f'{nml_path} is not raw BC5'
    normal.putalpha(255)
    yield mips(normal,False)
    cavity=tex('cav').getchannel('R') if (path/(name+'_cav.png')).exists() else Image.new('L',col.size,255)
    yield mips(Image.merge('RGB',(tex('gls').getchannel('R'),tex('ao').getchannel('R'),cavity)),False)
    yield mips(tex('spc'),True)
    if include_ilm:
        ilm_path=next(RAW_NML_DIR.rglob(RAW_ILM_GUIDS[name]+'.png'))
        ilm=Image.open(ilm_path).convert('RGB')
        assert ilm.size==col.size
        yield mips(ilm,True)

def probe():
    # Exact GGX-prefiltered HDR daylight outdoor reflection probe shared with Flatline.
    raw=bytearray()
    with np.load(OUTDOOR_NPZ,allow_pickle=False) as levels:
        for lod in range(9):
            a=levels[str(lod)]
            assert a.shape==(6,256>>lod,256>>lod,4) and a.dtype=='<f2' and np.isfinite(a).all()
            raw.extend(a.tobytes())
    return 256,9,0,raw,256

FX_DIR=ROOT/'stage0/exported_files/texture'
CUT='models/fx/r99_abstract_glitch_01_cutout_'

# Supply raw little-endian BC chains in RPak order (smallest first).
# Regenerate from the local installation with py -3.13 -B plugin/pbr/r99_extract_mips.py.
def authored_levels(guid,w,h,bc):
    if any(d<=0 or d&(d-1) for d in (w,h)):
        raise ValueError(f'{guid}: invalid dimensions {w}x{h}')
    data=(WORK/'plugin/pbr/r99_inputs'/('0x'+guid+'.bc')).read_bytes()
    offset=0
    for lod in reversed(range(max(w,h).bit_length())):
        size=max(1,w>>lod),max(1,h>>lod)
        count=max(16,((size[0]+3)//4)*((size[1]+3)//4)*(16 if bc==5 else 8))
        block=data[offset:offset+count]
        if len(block)!=count: raise ValueError(f'{guid}: truncated mip {lod}')
        mode={1:'RGBA',4:'L',5:'RGB'}[bc]
        image=Image.frombytes(mode,size,block,'bcn',bc,'BC'+str(bc))
        yield image
        offset+=count
    if offset!=len(data): raise ValueError(f'{guid}: unexpected BC length')

def authored_mips(guid,w,h,bc):
    levels=[im.convert('RGBA').tobytes('raw','BGRA') for im in authored_levels(guid,w,h,bc)]
    return w,len(levels),int(bc==1),b''.join(reversed(levels)),h

def rt01_chunks():
    yield authored_mips('724E6C77507C6EF4',2048,2048,1)
    normal=authored_mips('690DF5E3FE0C9776',2048,2048,5)
    bgra=np.frombuffer(normal[3],dtype='u1').reshape(-1,4)
    assert not bgra[:,0].any() and (bgra[:,3]==255).all()
    yield normal
    # Merge corresponding authored BC4 levels, without filtering the mask channels.
    channels=[authored_levels(g,2048,2048,4) for g in
              ('AB28B79FA76405C2','6814B365FA8F6F8C','841DADE82AF6AF8D')]
    gac=[Image.merge('RGB',rgb).convert('RGBA').tobytes('raw','BGRA')
         for rgb in zip(*channels,strict=True)]
    yield 2048,len(gac),0,b''.join(reversed(gac)),2048
    for spec in [
        ('D7DB92AAD8B59C21',2048,2048,1), ('2FDB83AA277E1BD7',2048,2048,1),
        ('A4FF15B3F1764B71',256,256,1),
        ('9033EC39D570CB20',1024,256,1), ('F928585EF28667D9',512,512,1),
        ('89E41171F5BCD21A',128,128,1), ('9A422AF5FF4386DA',256,256,1),
        ('4A156E3E8B5627CB',256,256,4), ('9DE1B10BCACEBA04',32,256,1),
        ('9EBB2F8CD0A7F088',1024,512,5), ('A716488B638D3F3F',256,256,5)]:
        yield authored_mips(*spec)
    yield from fx_meshes(['R99_GlitchRT_Base_01','R99_GlitchRT_Hex_01',
                          'front_02','hex_back','hex_front'],59)

def body_flow():
    # t4, t9, t7, t8 (not sampler order).
    yield authored_mips('77210117B72C83CD',2048,2048,1)
    yield authored_mips('315F641EB8D20862',512,512,5)
    yield authored_mips('822285F0B88C09A6',256,256,1)
    yield authored_mips('6C9639DCFAFB6AF',64,256,5)

def fx_chunks():
    # t0 and t1 share the entire BC1 chain; verified during extraction.
    yield authored_mips('822285F0B88C09A6',256,256,1)
    yield authored_mips('AB453D9AB47D98D0',256,256,4)
    yield authored_mips('6DAABCBB63239F2E',1024,1024,5)
    yield authored_mips('C9D2B5AD0B0168D2',1024,1024,5)
    for name,w,h,srgb in [
            ('particle/glows/afterburner_white_col_000',256,256,1),
            ('particle/glows/rectangle_glow_01_trail_ob15_col',128,256,1),
            ('particle/icons/white_square_z_col',128,128,1),
            ('particle/glows/glow_pointlight_add_noz_ilm',256,256,1)]:
        im=Image.open(FX_DIR/(name+'.png'))
        assert im.size==(w,h), (name,im.size)
        yield mips(im,srgb)
    vxd=np.asarray(Image.open(FX_DIR/(CUT+'1_vxd.png')).convert('RGB'))[:,:,0]/255.
    assert vxd.shape==(64,64)
    names=['R99_GlitchGeo_01','front_01','front_01']
    names+=['panel_'+prefix+side+'0'+str(i) for prefix,count in [('',2),('wpn_',3)]
            for side in ('','r_') for i in range(1,count+1)]
    yield from fx_meshes(names,32,vxd)

def fx_meshes(names,start,vxd=None):
    from cast_reader import read_cast
    root=ROOT/'stage0/raw_models/mdl'
    for slot,name in enumerate(names,start):
        path=(root/'art/mshop/weapons/class/smg/r99/reactive/v23_outurbana'/name
              if name.startswith('R99_Glitch') else root/'fx'/('r99_reac_s20_'+name))
        mesh,=read_cast(Path(str(path)+'_LOD0.cast'))[0].of_type('modl')[0].of_type('mesh')
        m=mesh.properties
        p=m['vp'][:,[1,2,0]].astype(float)
        n=m['vn'][:,[1,2,0]].astype(float)
        n/=np.linalg.norm(n,axis=1,keepdims=True)
        uv=m['u0'].astype(float)
        f=m['f'].reshape(-1,3).astype('<u4')
        assert f.max()<len(p)
        if 34<=slot<=38:
            xy=uv*64-.5
            x,y=np.floor(xy).astype(int).T
            u,v=(xy-np.floor(xy)).T
            def row(j):
                return vxd[j%64,x%64]*(1-u)+vxd[j%64,(x+1)%64]*u
            r=row(y)*(1-v)+row(y+1)*v
        data=np.zeros((len(p),17),'<f4')
        if 34<=slot<=38:
            # Cutout has no UV1. Store the signed LOD0 sample, NOT a scaled position.
            data[:,12]=2*r-1
        if not 39<=slot<=44:
            # trans_ps.ll %21/%181 multiplies TEXCOORD3.w (vertex alpha) into opacity.
            vc=m.get('vc')
            data[:,13]=(np.asarray(vc,dtype='<u4').view('u1').reshape(-1,4)[:,3]/255. if vc is not None else 1.)
        data[:,:8]=np.column_stack((p,n,uv))
        data[:,15]=1
        if 39<=slot<=44:
            data[:,12:14]=m['u1']
            a,b,c=f.T
            e,g=p[b]-p[a],p[c]-p[a]
            du,dv=(uv[b]-uv[a]).T
            su,sv=(uv[c]-uv[a]).T
            det=du*sv-su*dv
            inv=np.divide(1.,det,out=np.zeros_like(det),where=abs(det)>1e-12)[:,None]
            def smooth(face):
                out=np.zeros_like(n)
                for ix in f.T: np.add.at(out,ix,face*inv)
                return out
            t=smooth(e*sv[:,None]-g*dv[:,None])
            bit=smooth(g*du[:,None]-e*su[:,None])
            t-=n*(n*t).sum(1,keepdims=True)
            t/=np.linalg.norm(t,axis=1,keepdims=True)
            data[:,8:11]=t
            data[:,11]=np.where((np.cross(n,t)*bit).sum(1)<0,-1,1)
        assert np.isfinite(data).all(), name
        yield len(p),f.size,0,data.tobytes()+f.tobytes(),0

def cro_chunks(vm,wm):
    # 1x Digital Threat (cro_threat_optic): 4 textures (512x512) + 3 meshes (1P body, 1P lens, 3P body).
    yield authored_mips('9DB9EE62FCE231AB',512,512,1)
    normal=authored_mips('3632063D1BD1E063',512,512,5)
    bgra=np.frombuffer(normal[3],dtype='u1').reshape(-1,4)
    assert not bgra[:,0].any() and (bgra[:,3]==255).all()
    yield normal
    channels=[authored_levels(g,512,512,4) for g in
              ('7FAD4EC00DC20B8C','CA26295689A0DD0','A183BCCF79EC9001')]
    gac=[Image.merge('RGB',rgb).convert('RGBA').tobytes('raw','BGRA')
         for rgb in zip(*channels,strict=True)]
    yield 512,len(gac),0,b''.join(reversed(gac)),512
    yield authored_mips('E3922FF3855DE0CC',512,512,1)

    from cast_reader import read_cast
    def pack_cro(world,prefix,bone_slot,is_lens=False):
        name='r99_react_v23_outurbana_'+('w' if world else 'v')+'_LOD0.cast'
        mdl=read_cast(next((ROOT/'stage0/raw_models').rglob(name)))[0].of_type('modl')[0]
        body=next(x.properties for x in mdl.of_type('mesh') if x.properties['n'].startswith('body_0_'))
        mesh=next(x.properties for x in mdl.of_type('mesh') if x.properties['n'].startswith(prefix))
        ref_n,_,_,ref_buf=(wm[0] if world else vm[0])
        ref_pos=np.frombuffer(ref_buf,'<f4',ref_n*17).reshape(ref_n,17)[:,:3].astype(float)
        bp=body['vp'].astype(float)
        p=mesh['vp'].astype(float)
        n=mesh['vn'].astype(float)
        if world:
            bp=bp[:,[0,2,1]]*[1,-1,1]
            p=p[:,[0,2,1]]*[1,-1,1]
            n=n[:,[0,2,1]]*[1,-1,1]
        shift=ref_pos.min(0)-bp.min(0)
        p+=shift
        n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-8)
        f=mesh['f'].reshape(-1,3).astype('<u4')
        assert f.max()<len(p)
        if is_lens:
            # Isotropic lens coordinates centered on ADS_CENTER_SIGHT_CRO (0, 6.340318, 6.953470):
            # u>0 right (-X in def_c_base), v>0 up (+Y); half-width 0.6855 in.
            uv=np.column_stack((-p[:,0]/0.6855,(p[:,1]-6.340318)/0.6855))
        else:
            uv=mesh['u0'].astype(float)
        data=np.zeros((len(p),17),'<f4')
        data[:,:8]=np.column_stack((p,n,uv))
        data.view('u1')[:,56]=bone_slot
        data[:,15]=1
        if is_lens:
            data[:,8:12]=[1,0,0,1]
        else:
            a,b,c=f.T
            e,g=p[b]-p[a],p[c]-p[a]
            du,dv=(uv[b]-uv[a]).T
            su,sv=(uv[c]-uv[a]).T
            det=du*sv-su*dv
            inv=np.divide(1.,det,out=np.zeros_like(det),where=abs(det)>1e-12)[:,None]
            def smooth(face):
                out=np.zeros_like(n)
                for ix in f.T: np.add.at(out,ix,face*inv)
                return out
            t=smooth(e*sv[:,None]-g*dv[:,None])
            bit=smooth(g*du[:,None]-e*su[:,None])
            t-=n*(n*t).sum(1,keepdims=True)
            tlen=np.linalg.norm(t,axis=1,keepdims=True)
            # Safe orthogonal fallback for any UV-degenerate vertex.
            ref=np.where(abs(n[:,2:3])<0.9,np.array([0.,0.,1.]),np.array([1.,0.,0.]))
            fb=np.cross(ref,n)
            fb/=np.maximum(np.linalg.norm(fb,axis=1,keepdims=True),1e-8)
            t=np.where(tlen>1e-8,t/np.maximum(tlen,1e-8),fb)
            data[:,8:11]=t
            data[:,11]=np.where((np.cross(n,t)*bit).sum(1)<0,-1,1)
        assert np.isfinite(data).all(), prefix
        return len(p),f.size,0,data.tobytes()+f.tobytes(),0

    yield pack_cro(False,'sight_cro_1_LOD0_cro_threat_optic',0,False)
    yield pack_cro(False,'sight_cro_1_LOD0_rifle_scope_lens',0,True)
    yield pack_cro(True,'sight_cro_1_LOD0_cro_threat_optic',27,False)

def assets(vm,wm):
    yield from textures('r99_react_v23_outurbana_main')
    yield from body_flow()
    yield probe()
    yield from textures('hcog_r1',include_ilm=True)
    yield mips(Image.open(GAME/'materialsrc/models/weapons/kanouaya_r99/lens.tga'),True)
    for mesh in vm+wm:
        yield (*mesh,0)
    yield from fx_chunks()
    yield from rt01_chunks()
    yield from cro_chunks(vm,wm)

def build():
    vb,vm=model(False)
    wb,wm=model(True)
    assert len(vm)==5 and len(wm)==4
    body=bytearray(b''.join(vb+wb))
    shapes=[]
    heights=[]
    for a,b,c,data,height in assets(vm,wm):
        heights.append(str(height))
        shapes.append('{%d,%d,%d,%d}'%(a,b,c,len(data)))
        # Retain the existing block ABI and never enlarge a chunk.
        fast=lz4.block.compress(data,store_size=False)
        dense=lz4.block.compress(data,mode='high_compression',compression=9,store_size=False)
        compressed=min(fast,dense,key=len)
        encoded=compressed if len(compressed)<len(data) else data
        body.extend(pack('<8I',len(shapes)-1,a,b,c,int(encoded is compressed),len(data),len(encoded),crc32(data)))
        body.extend(encoded)
    assert len(shapes)==CHUNKS
    # Verified from Apex common.rpak r99_react_v23_outurbana_main_sknp.rpak: cb0[356] albedo=(1,1,1), Stage 0 emission=(0,0,0).
    mat=pack('<25f',*([0.]*16+[1.,1.,1.,1.,1.,1.,0.,0.,0.]))
    header=pack('<8s4I',MAGIC,VERSION,28,CHUNKS,crc32(body))+mat*2
    assert len(header)+len(body)<=128*1024*1024
    OUT.parent.mkdir(parents=True,exist_ok=True)
    with OUT.open('wb') as stream:
        stream.write(header)
        stream.write(body)
    shader=strict_compile('ps_3_0',b'sampler2D lens:register(s0); float4 main(float2 uv:TEXCOORD0):COLOR0{float4 c=tex2D(lens,uv); return float4(c.rgb,saturate((c.a-0.15)/0.85));}')
    tables=(f'#pragma once\nstatic const unsigned r99_shapes[{CHUNKS}][4]={{\n'
            +',\n'.join(shapes)+'\n};\n'
            +f'static const unsigned r99_tex_heights[{CHUNKS}]={{\n'
            +',\n'.join(','.join(heights[i:i+8]) for i in range(0,CHUNKS,8))+'\n};\n')
    (SRC/'pbr_r99_assets.h').write_text(tables+array('r99_lens_ps',shader),encoding='ascii')

def verify():
    raw=OUT.read_bytes()
    assert len(raw)<=128*1024*1024
    assert read(raw,0,'8s4I')==(MAGIC,VERSION,28,CHUNKS,crc32(memoryview(raw)[224:]))
    for off in (24,124): assert read(raw,off+88,'3f')==(0,0,0)
    vb,vm=model(False)
    wb,wm=model(True)
    assert raw[224:224+28*84]==b''.join(vb+wb)
    pos=224+28*84
    for slot,expected in zip(range(CHUNKS),assets(vm,wm),strict=True):
        i,a,b,c,codec,length,size,crc=read(raw,pos,'8I')
        pos+=32
        data=memoryview(raw)[pos:pos+size]
        assert i==slot and codec in (0,1) and size==len(data)
        if codec: data=lz4.block.decompress(data,uncompressed_size=length)
        assert length==len(data) and crc32(data)==crc
        assert (a,b,c,data)==expected[:4],i
        height=expected[4]
        if height:
            assert b==max(a,height).bit_length()
            assert length==sum(max(1,a>>m)*max(1,height>>m) for m in range(b))*(48 if i==8 else 4)
        pos+=size
    assert pos==len(raw)
    print(MAGIC,len(raw),'bytes; version',VERSION,CHUNKS,'chunks verified')

if __name__=='__main__':
    if '--check' not in sys.argv: build()
    verify()

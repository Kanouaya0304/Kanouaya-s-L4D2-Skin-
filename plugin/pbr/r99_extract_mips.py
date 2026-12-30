"""Verify R99 resident and streamed BC chains against the local RPak. Run with py -3.13 -B."""
import ctypes as c
import sys,struct
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT.parent/'l4d2_apex_flatline_toptier/stage4/work/v0.8.0/efct_audit'))
from rpak import RPak,PAK
GUIDS=(0xab453d9ab47d98d0,0x822285f0b88c09a6,0x6c9639dcfafb6af,0x315f641eb8d20862,0xCB9098A84BB2DCF2,0x6DAABCBB63239F2E,0xC9D2B5AD0B0168D2,0x77210117B72C83CD)
GUIDS+=(
    0x724E6C77507C6EF4,0x690DF5E3FE0C9776,0xAB28B79FA76405C2,
    0x6814B365FA8F6F8C,0x841DADE82AF6AF8D,0xD7DB92AAD8B59C21,
    0x2FDB83AA277E1BD7,0xA4FF15B3F1764B71,0x8BABCFDB0CCAF9A5,
    0x9033EC39D570CB20,0xF928585EF28667D9,
    0x89E41171F5BCD21A,0x9A422AF5FF4386DA,0x4A156E3E8B5627CB,
    0x9DE1B10BCACEBA04,0x9EBB2F8CD0A7F088,0xA716488B638D3F3F,
    0x9DB9EE62FCE231AB,0x3632063D1BD1E063,0x7FAD4EC00DC20B8C,
    0xE3922FF3855DE0CC,0x0CA26295689A0DD0,0xA183BCCF79EC9001,
)
ALIASES={0xCB9098A84BB2DCF2:0x822285F0B88C09A6,
         0x8BABCFDB0CCAF9A5:0xA4FF15B3F1764B71}
def stream(path,offset,sizes,dll):
    with path.open('rb') as f:
        f.seek(-8,2)
        n,=struct.unpack('<Q',f.read(8))
        assert n<1000000
        f.seek(-8-16*n,2)
        packed=dict(struct.iter_unpack('<QQ',f.read(16*n)))[offset]
        assert sum(n for _,n in sizes)==packed and all(0<n<=s for s,n in sizes)
        f.seek(offset)
        data=f.read(packed)
        assert len(data)==packed
    out=[]; pos=0
    for size,n in sizes:
        out.append(decode(data[pos:pos+n],size,dll))
        pos+=n
    return b"".join(reversed(out))
def decode(data,size,dll):
    packed=len(data)
    if packed==size: return data
    buf=c.create_string_buffer(bytes(128)+data)
    handle=dll.decoder_open(buf,128+packed,128+size)
    assert handle
    try:
        ptr=dll.decoder_ensure(handle,128+size)
        assert ptr and dll.decoder_position(handle)==128+size
        return c.string_at(ptr+128,size)
    finally:
        dll.decoder_close(handle)
dest=ROOT/'plugin/pbr/r99_inputs'
with RPak(PAK) as p:
    assert p.read(128,sum(struct.unpack_from('<HH',p.input,72))).split(b'\0')[:2]==[b'paks\\Win64\\pc_all.starpak',b'paks\\Win64\\pc_all.opt.starpak']
    for g in GUIDS:
        a=p.assets[g]
        assert a.kind=='txtr' and a.version==10
        h=p.page_read(a.head,a.head_size)
        b,w,y=struct.unpack_from('<HHH',h,8)
        res,normal,opt=h[24:27]
        mips=res+normal+opt
        assert 0<mips<=max(w,y).bit_length() and b in (1,6,8)
        offsets=struct.unpack('<qq',p.read(a.table_offset+32,16))
        sizes=[max(16,((max(w>>i,1)+3)//4)*((max(y>>i,1)+3)//4)*(16 if b==8 else 8)) for i in range(mips)]
        chain=p.page_read(a.data,sum(sizes[opt+normal:]))
        chunks=list(zip(sizes,[4096*(k+1) for k in struct.unpack_from(f"<{opt+normal}H",h,32)]))
        for name,offset,group in zip(('pc_all.starpak','pc_all.opt.starpak'),offsets,(chunks[opt:opt+normal],chunks[:opt])):
            if group: chain+=stream(PAK.parent/name,offset,group,p.dll)
        assert len(chain)==sum(sizes)
        print(hex(g),b,w,y,mips,len(chain))
        if g in ALIASES:
            if chain!=(dest/f'0x{ALIASES[g]:X}.bc').read_bytes():
                raise ValueError(f'BC alias mismatch: {g:X}')
            print(f'{g:X} identical to {ALIASES[g]:X}')
        else:
            (dest/f'0x{g:X}.bc').write_bytes(chain)

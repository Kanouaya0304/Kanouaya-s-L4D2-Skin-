from pathlib import Path
import wave,struct,sys,numpy as np
from hashlib import sha256
root=Path(__file__).resolve().parent
b=(root/'legacy.ksfx').read_bytes()
if sha256(b).hexdigest().upper()!='C871D09FBA8ABC03D962ADADCE26FB57FA77B3CFA02AB3F2AA1BD19D5358F911':
 raise ValueError('Unrecognized base KSFX')
clips=[]
for i in range(29):
 j,n,o=struct.unpack_from('<III',b,32+i*32)
 assert j==i
 clips.append(b[o:o+8*n])
names='rifle_deploy_1 rifle_clip_out_1 rifle_clip_in_1 rifle_clip_locked_1 reload_charge rifle_slideback rifle_slideforward optic_attach_1x optic_attach_2x optic_drop'.split()
for name in names:
 with wave.open(str(root/(name+'.wav'))) as f:
  assert f.getparams()[:3]==(2,2,44100)
  pcm=np.frombuffer(f.readframes(f.getnframes()),'<i2')
  assert pcm.size==2*f.getnframes() and pcm.any()
  clips.append((pcm.astype('<f4')/32768).tobytes())
  print(len(clips)-1,name,f.getnframes())
header=struct.pack('<8sIII12x',b'KNSFX001',1,44100,len(clips))
o=32+len(clips)*32
for i,c in enumerate(clips):
 header+=struct.pack('<IIIf16x',i,len(c)//8,o,1.)
 o+=len(c)
out=header+b''.join(clips)
assert out[len(header):].startswith(b[960:])
if sha256(out).hexdigest().upper()!='7EC4EBB9A35278AC8E8CEC211BAA215A587E3B913C0D07A24920D1ED8FCC7521':
 raise ValueError('Audio content differs from validated v0.35.7')
Path(sys.argv[1]).write_bytes(out)

#!/usr/bin/env python3
"""Exercise the vendored neural engine with all eight real stock voices on the host.
Requires make fetch-voice. Does not test EFI playback or claim speech-quality scoring.
"""
import array,hashlib,json,math,pathlib,subprocess,wave
root=pathlib.Path(__file__).resolve().parent.parent
subprocess.run(['make','-C','third_party/pocket-tts','cpu'],cwd=root,check=True,stdout=subprocess.DEVNULL)
exe=root/'third_party/pocket-tts/ptts'
model=root/'models/pocket-tts'
out=root/'build/voice-host';out.mkdir(parents=True,exist_ok=True)
hashes=set()
manifest=json.loads((root/'tools/voice-model.json').read_text())
for name in manifest['files']:
 if not name.startswith('embeddings/'):continue
 voice=pathlib.Path(name).stem
 dest=out/(voice+'.wav')
 subprocess.run([str(exe),'-d',str(model),'-p','Hello from Tryon OS.','--voice',voice,'--seed','42','-o',str(dest)],check=True,cwd=root,stdout=subprocess.DEVNULL)
 with wave.open(str(dest),'rb') as f:
  assert f.getframerate()==24000 and f.getnchannels()==1 and f.getsampwidth()==2
  data=f.readframes(f.getnframes()); samples=array.array('h',data)
  assert len(samples)>2400
  rms=math.sqrt(sum(x*x for x in samples)/len(samples))
  assert rms>20,(voice,rms)
  hashes.add(hashlib.sha256(data).hexdigest())
 print(f'{voice}: {len(samples)/24000:.2f}s, non-silent PCM',flush=True)
assert len(hashes)==8,'voices unexpectedly generated identical audio'
print('PASS: eight distinct neural speech outputs; samples in build/voice-host/')

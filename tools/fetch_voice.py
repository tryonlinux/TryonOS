#!/usr/bin/env python3
"""Fetch pinned Pocket TTS weights, tokenizer and all eight stock voices."""
import hashlib, json, pathlib, urllib.request, shutil
ROOT=pathlib.Path(__file__).resolve().parent.parent
manifest=json.loads((ROOT/'tools/voice-model.json').read_text())
for name,digest in manifest['files'].items():
    dest=ROOT/'models/pocket-tts'/name
    def valid(p):
        if not p.exists(): return False
        h=hashlib.sha256()
        with p.open('rb') as f:
            for b in iter(lambda:f.read(1024*1024),b''): h.update(b)
        return h.hexdigest()==digest
    if valid(dest):
        print('verified',name,flush=True); continue
    dest.parent.mkdir(parents=True,exist_ok=True)
    tmp=dest.with_suffix(dest.suffix+'.part')
    url=f"https://huggingface.co/{manifest['repo']}/resolve/{manifest['revision']}/{name}"
    print('downloading',name,flush=True)
    try:
        with urllib.request.urlopen(url,timeout=60) as response, tmp.open('wb') as out:
            while b:=response.read(1024*1024): out.write(b)
        if not valid(tmp): raise RuntimeError('SHA-256 mismatch: '+name)
        tmp.replace(dest)
    finally:
        if tmp.exists(): tmp.unlink()
shutil.copyfile(ROOT/'docs/voice.md',ROOT/'models/pocket-tts/ATTRIBUTION.md')
print('Pocket TTS and all eight voices are ready in models/pocket-tts.')

#!/usr/bin/env python3
"""Boot a disposable VM and exercise real say settings; --speak also renders speech.
Build first: make HDA=1 build/EFI/BOOT/BOOTX64.EFI build/bin/apps/say.efi
Fetch first: make fetch-voice
"""
import os,pathlib,select,shutil,subprocess,sys,tempfile,time
root=pathlib.Path(__file__).resolve().parent.parent
work=pathlib.Path(tempfile.mkdtemp(prefix='voice-qemu-',dir=root/'build'))
disk=work/'disk'
for d in ('EFI/BOOT','bin/apps','home','models'): (disk/d).mkdir(parents=True)
shutil.copy(root/'build/EFI/BOOT/BOOTX64.EFI',disk/'EFI/BOOT/BOOTX64.EFI')
shutil.copy(root/'build/bin/apps/say.efi',disk/'bin/apps/say.efi')
shutil.copytree(root/'models/pocket-tts',disk/'models/pocket-tts',copy_function=os.link)
prefix=subprocess.check_output(['brew','--prefix','qemu'],text=True).strip()
p=subprocess.Popen(['qemu-system-x86_64','-m','3G','-cpu','max','-smp','2','-net','none',
 '-display','none','-vga','none','-serial','stdio','-monitor','none',
 '-audiodev',f'wav,id=audio,path={work}/audio.wav','-device','intel-hda','-device','hda-output,audiodev=audio',
 '-drive',f'if=pflash,format=raw,readonly=on,file={prefix}/share/qemu/edk2-x86_64-code.fd',
 '-drive',f'format=raw,file=fat:rw:{disk}'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
out=bytearray()
def wait(needle,start=0,timeout=45):
 end=time.monotonic()+timeout
 while needle.encode() not in out[start:]:
  if time.monotonic()>end or p.poll() is not None: raise AssertionError('missing '+needle)
  if select.select([p.stdout],[],[],.1)[0]:
   out.extend(os.read(p.stdout.fileno(),65536))
   (work/'serial.log').write_bytes(out)
def command(s,needle,timeout=45):
 start=len(out);p.stdin.write((s+'\r').encode());p.stdin.flush();wait(needle,start,timeout)
 print('checked: '+s,flush=True)
try:
 wait("Type 'help'")
 command('say -list','marius')
 command('say -default marius','Default voice: marius')
 command('say','Default: marius')
 command('say -default nonsense','unknown voice')
 command('say','Default: marius')
 command('say -voice alba','Default: alba')
 command('say','Default: marius')
 if '--speak' in sys.argv:
  command('say Hello.','voice: loading Pocket TTS')
  wait('tryonos:',len(out),300)
 print('PASS: voice list, persistent default, invalid-name rejection, one-off override; '+str(work),flush=True)
finally:
 p.terminate()
 try:p.wait(timeout=10)
 except subprocess.TimeoutExpired:p.kill();p.wait()
 (work/'serial.log').write_bytes(out)

if '--speak' in sys.argv:
 import wave,array,struct
 recording=work/'audio.wav'
 data=bytearray(recording.read_bytes())
 # QEMU's WAV backend can leave lengths zero when terminated with SIGTERM.
 if data[:4]==b'RIFF' and data[8:16]==b'WAVEfmt ' and data[36:40]==b'data' and data[4:8]==bytes(4):
  struct.pack_into('<I',data,4,len(data)-8);struct.pack_into('<I',data,40,len(data)-44)
  recording.write_bytes(data)
 with wave.open(str(work/'audio.wav'),'rb') as f:
  samples=array.array('h',f.readframes(f.getnframes()))
  assert samples and max(abs(x) for x in samples)>100,'no audible PCM output'
 print('PASS: QEMU captured non-silent PCM output')

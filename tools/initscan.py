"""Boot-hang check: list C++ global initialisers that touch external SDRAM.

SDRAM is only set up once main() runs, but global initialisers run before that.
An initialiser that writes to an EXTERNAL_RAM object hangs the Mini at boot
(blank screen after the bootloader's 100%). Types placed in EXTERNAL_RAM must
therefore be trivial: no member defaults; clear them explicitly at init.

Usage:  python3 tools/initscan.py platforms/imx/build-MINI/TrackerMini_<...>.axf

Baseline: 2 harmless references (cSampleEditor::sampleEditInstrument and
measureBuffer only store an address). Any new entry needs a closer look.
"""
import os, subprocess, sys, re
OD=os.path.join(os.path.dirname(os.path.abspath(__file__)),"..","agt","10.3","bin","arm-none-eabi-objdump"); NM=OD.replace("objdump","gcc-nm")
E=sys.argv[1]
syms=[l.split() for l in subprocess.run([NM,"-S",E],capture_output=True,text=True).stdout.splitlines()]
names={}
for p in subprocess.run([NM,"-S","-C",E],capture_output=True,text=True).stdout.splitlines():
    q=p.split(None,3)
    if len(q)==4: names.setdefault(int(q[0],16),q[3])
ext=sorted((a,s,n) for a,s,n in ((int(p[0],16),int(p[1],16),p[3]) for p in [x.split(None,3) for x in subprocess.run([NM,"-S","-C",E],capture_output=True,text=True).stdout.splitlines()] if len(p)==4) if 0x80000000<=a<0x84000000)
def owner(v):
    for a,s,n in ext:
        if a<=v<a+s: return n
    return "?"
hits=0
for p in syms:
    if len(p)==4 and "_GLOBAL__sub_I_" in p[3]:
        a=int(p[0],16)&~1; s=int(p[1],16)
        d=subprocess.run([OD,"-d",f"--start-address={a}",f"--stop-address={a+s}",E],capture_output=True,text=True).stdout
        for w in re.findall(r"\.word\s+0x(8[0-3][0-9a-f]{6})",d):
            hits+=1; print(p[3], "-> 0x"+w, owner(int(w,16)))
print("SDRAM refs in initialisers:",hits)

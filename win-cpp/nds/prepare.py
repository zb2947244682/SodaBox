from pathlib import Path
import hashlib, zipfile, re, subprocess
root=Path(__file__).resolve().parent
cache=root/'build'
cache.mkdir(exist_ok=True)
base='https://buildbot.libretro.com/'
packages={}
for row in (root/'packages.txt').read_text().splitlines():
    sha,name=row.split()
    f=cache/name
    url=base+'nightly/windows/x86_64/latest/'+name
    if not f.exists():
        subprocess.run(['curl.exe','-fsSL','--retry','2','-o',str(f),url],check=True)
    if hashlib.sha256(f.read_bytes()).hexdigest()!=sha:
        raise ValueError(f'{name} changed upstream. Restore the pinned package or review the new version.')
    packages[name]=f
(cache/'platforms.txt').write_text("nds|NDS|melondsds|nds\n",encoding="utf8")
with zipfile.ZipFile(cache/'runtime.zip','w',zipfile.ZIP_DEFLATED,compresslevel=5) as out:
    def put(name,data):
        out.writestr(zipfile.ZipInfo(name),data,compress_type=zipfile.ZIP_DEFLATED,compresslevel=5)
    for name,f in packages.items():
        dll=name[:-4]
        with zipfile.ZipFile(f) as z:put('cores/'+dll,z.read(dll))

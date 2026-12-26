"""Package existing project alarm recordings without modifying their bytes."""
import argparse, hashlib, json, re, shutil, wave
from pathlib import Path
IDS = ("morning_dew","forest_dawn","sunrise_bells","quiet_meadow","gentle_stream")
TITLES = {"morning_dew":"Jutranja rosa","forest_dawn":"Gozdno jutro","sunrise_bells":"Sončni vzhod","quiet_meadow":"Tihi travnik","gentle_stream":"Ob potočku"}
def package(source, output, version, titles=None):
    if not re.fullmatch(r"(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)", version) or any(int(v)>65535 for v in version.split(".")):
        raise ValueError("invalid version")
    output.mkdir(parents=True,exist_ok=True)
    titles=TITLES if titles is None else titles
    if not isinstance(titles,dict) or not 1<=len(titles)<=24:
        raise ValueError("invalid catalog size")
    entries=[]
    for name,title in titles.items():
        if not isinstance(name,str) or not re.fullmatch(r"[a-z0-9_]{1,31}",name) or name=="default":
            raise ValueError("invalid ID")
        if not isinstance(title,str) or not 1<=len(title.encode("utf-8"))<=63 or any(ord(c)<32 or 127<=ord(c)<=159 or c in '\"\\' or 0x202a<=ord(c)<=0x202e or 0x2066<=ord(c)<=0x2069 for c in title):
            raise ValueError("invalid title")
        src=source/f"{name}.wav"
        data=src.read_bytes()
        with wave.open(str(src),"rb") as wav:
            assert (wav.getnchannels(),wav.getsampwidth(),wav.getframerate(),wav.getcomptype())==(1,2,22050,"NONE")
            assert 46 <= len(data)<=2*1024*1024 and len(data)==44+2*wav.getnframes()
        asset=f"sound-{name}.wav"
        shutil.copyfile(src,output/asset)
        digest=hashlib.sha256(data).hexdigest()
        (output/f"sound-{name}.json").write_text(json.dumps({"product":"mateja-sound","version":version,"firmware":asset,"size":len(data),"sha256":digest}))
        entries.append(dict(id=name,title=title,version=version,asset=asset,size=len(data),sha256=digest))
    index=json.dumps(dict(product="mateja-sound-index",version=version,sounds=entries),ensure_ascii=False,separators=(",",":"))
    if len(index.encode("utf-8"))>8192: raise ValueError("catalog too large")
    (output/"sound-index.json").write_text(index,encoding="utf-8")
if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--version",required=True);p.add_argument("--source",type=Path,default=Path("assets/sd/audio/melodies"));p.add_argument("--output",type=Path,default=Path("."))
    p.add_argument("--titles",type=Path,help="Explicit JSON object mapping safe IDs to display titles for already-authorized WAV files")
    a=p.parse_args(); package(a.source,a.output,a.version,json.loads(a.titles.read_text()) if a.titles else None)

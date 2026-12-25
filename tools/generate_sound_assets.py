"""Package existing project alarm recordings without modifying their bytes."""
import argparse, hashlib, json, re, shutil, wave
from pathlib import Path
IDS = ("morning_dew","forest_dawn","sunrise_bells","quiet_meadow","gentle_stream")
def package(source, output, version):
    if not re.fullmatch(r"(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)", version) or any(int(v)>65535 for v in version.split(".")):
        raise ValueError("invalid version")
    output.mkdir(parents=True,exist_ok=True)
    for name in IDS:
        src=source/f"{name}.wav"
        data=src.read_bytes()
        with wave.open(str(src),"rb") as wav:
            assert (wav.getnchannels(),wav.getsampwidth(),wav.getframerate(),wav.getcomptype())==(1,2,22050,"NONE")
            assert 46 <= len(data)<=2*1024*1024 and len(data)==44+2*wav.getnframes()
        asset=f"sound-{name}.wav"
        shutil.copyfile(src,output/asset)
        (output/f"sound-{name}.json").write_text(json.dumps({"product":"mateja-sound","version":version,"firmware":asset,"size":len(data),"sha256":hashlib.sha256(data).hexdigest()}))
if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--version",required=True);p.add_argument("--source",type=Path,default=Path("assets/sd/audio/melodies"));p.add_argument("--output",type=Path,default=Path("."))
    a=p.parse_args(); package(a.source,a.output,a.version)

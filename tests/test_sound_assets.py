import hashlib, json, importlib.util
from pathlib import Path
import pytest
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location("sound_assets",ROOT/"tools/generate_sound_assets.py")
mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
def test_existing_assets(tmp_path):
    source=ROOT/"assets/sd/audio/melodies"
    mod.package(source,tmp_path,"1.1.6")
    assert len(list(tmp_path.iterdir()))==10
    for name in mod.IDS:
        a=(tmp_path/f"sound-{name}.wav").read_bytes()
        m=json.loads((tmp_path/f"sound-{name}.json").read_text())
        assert a==(source/f"{name}.wav").read_bytes()
        assert m==dict(product="mateja-sound",version="1.1.6",firmware=f"sound-{name}.wav",size=len(a),sha256=hashlib.sha256(a).hexdigest())
@pytest.mark.parametrize("version",["../1","01.1.1","1.2","1.2.65536","1.2.3/"])
def test_bad_version(version,tmp_path):
    with pytest.raises(ValueError): mod.package(ROOT/"assets/sd/audio/melodies",tmp_path,version)

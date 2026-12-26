import hashlib, json, importlib.util
from pathlib import Path
import pytest
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location("sound_assets",ROOT/"tools/generate_sound_assets.py")
mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
def test_existing_assets(tmp_path):
    source=ROOT/"assets/sd/audio/melodies"
    mod.package(source,tmp_path,"1.1.6")
    assert len(list(tmp_path.iterdir()))==11
    for name in mod.IDS:
        a=(tmp_path/f"sound-{name}.wav").read_bytes()
        m=json.loads((tmp_path/f"sound-{name}.json").read_text())
        assert a==(source/f"{name}.wav").read_bytes()
        assert m==dict(product="mateja-sound",version="1.1.6",firmware=f"sound-{name}.wav",size=len(a),sha256=hashlib.sha256(a).hexdigest())
@pytest.mark.parametrize("version",["../1","01.1.1","1.2","1.2.65536","1.2.3/"])
def test_bad_version(version,tmp_path):
    with pytest.raises(ValueError): mod.package(ROOT/"assets/sd/audio/melodies",tmp_path,version)

def test_real_sound_publish_policy(tmp_path):
    import subprocess
    fixture=ROOT/"assets/sd/audio/melodies/morning_dew.wav"
    digest=hashlib.sha256(fixture.read_bytes()).hexdigest()
    exe=tmp_path/"publish"
    subprocess.run(["g++","-std=c++11","-Wall","-Wextra","-Werror",
                    "-I",str(ROOT/"include"),str(ROOT/"tests/sound_publish_fixture.cpp"),
                    "-o",str(exe)],check=True)
    subprocess.run([str(exe),str(fixture),digest],check=True)


def test_sound_and_firmware_release_urls_are_distinct():
    ota=(ROOT/"src/OtaService.cpp").read_text()
    sound=ota.split("bool OtaService::requestSound",1)[1].split("bool OtaService::busy",1)[0]
    assert "/releases/download/alarm-sounds/sound-%s.json" in sound
    assert "/releases/download/alarm-sounds/sound-%s.wav" in sound
    assert "/releases/latest/download/" not in sound
    assert "availableVersion_[0]" not in sound
    assert "/releases/latest/download/manifest.json" in ota
    assert "/releases/latest/download/mateja-clock.bin" in ota

def test_firmware_release_does_not_duplicate_sound_pack():
    workflow=(ROOT/".github/workflows/firmware-release.yml").read_text()
    assert "generate_sound_assets.py" not in workflow
    assert "sound-*.wav" not in workflow
    assert "mateja-clock.bin manifest.json" in workflow

def test_live_catalog_parser_and_cache_atomicity(tmp_path):
    import subprocess
    mod.package(ROOT/"assets/sd/audio/melodies",tmp_path,"1.1.6")
    exe=tmp_path/"catalog"
    subprocess.run(["g++","-std=c++11","-Wall","-Wextra","-Werror",
                    "-I",str(ROOT/"include"),str(ROOT/"tests/sound_catalog_fixture.cpp"),
                    str(ROOT/"src/SoundCatalog.cpp"),str(ROOT/"src/OtaLogic.cpp"),
                    "-o",str(exe)],check=True)
    subprocess.run([str(exe),str(tmp_path/"sound-index.json")],check=True)

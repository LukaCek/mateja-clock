from pathlib import Path
import subprocess
import pytest
from tools.export_legacy_disabled import disabled_settings


def test_melody_upload(tmp_path):
    root = Path(__file__).resolve().parents[1]
    exe = tmp_path / 'melody'
    subprocess.run([
        'g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=undefined', '-fno-sanitize-recover=all',
        '-Itests/store', '-Iinclude', 'tests/store/melody.cpp',
        'src/MelodyUpload.cpp', '-o', str(exe),
    ], check=True, cwd=root)
    subprocess.run([exe], check=True, cwd=root)


def test_real_device_store_faults(tmp_path):
    root = Path(__file__).resolve().parents[1]
    exe = tmp_path / "store"
    subprocess.run([
        "g++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=undefined", "-fno-sanitize-recover=all",
        "-Itests/store", "-Iinclude", "tests/store/test.cpp",
        "src/DeviceStore.cpp", "src/AlarmLogic.cpp", "src/WifiConfig.cpp",
        "src/NtfyConfig.cpp", "src/ImmichConfig.cpp", "src/AnniversaryLogic.cpp", "-o", str(exe),
    ], check=True, cwd=root)
    subprocess.run([exe], check=True, cwd=tmp_path)
    snapshot = (tmp_path / "snapshot").read_bytes()
    settings = disabled_settings(snapshot)
    assert settings["alarm"] == dict(enabled=False, hour=6, minute=55,
                                     daysMask=127, snoozeMinutes=1, volume=25)
    assert settings["handled_occurrence"] == 202612120655
    with pytest.raises(ValueError):
        disabled_settings(snapshot[:-1] + b"\x01")

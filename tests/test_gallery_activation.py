"""Exercise the actual publication turns against an in-memory SD namespace."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_activation_turns(tmp_path):
    source = (ROOT / "src/ImmichSyncService.cpp").read_text()
    header = (ROOT / "include/ImmichSyncService.h").read_text()
    paths = source[source.index("constexpr char kRemotePath"):source.index("constexpr uint32_t kMaxRendition")]
    fields = header[header.index("  enum class Publication"):header.index("  void completeNoChange")]
    method = source[source.index("bool ImmichSyncService::activate()"):
                    source.index("void ImmichSyncService::completeNoChange")]
    fixture = (ROOT / "tests/gallery_activation.cpp").read_text()
    unit = tmp_path / "turns.cpp"
    unit.write_text(fixture.replace("// PATHS", paths).replace("// FIELDS", fields)
                    .replace("// METHOD", method))
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Werror", str(unit),
                    "-o", str(tmp_path / "turns")], check=True)
    subprocess.run([str(tmp_path / "turns")], check=True, timeout=5)


def test_alarm_pause_and_completion_boundary():
    source = (ROOT / "src/ImmichSyncService.cpp").read_text()
    update = source.split("void ImmichSyncService::update(")[1]
    guard = update.split("publication_ >= Publication::MoveOld")[1].split("deferActive(")[0]
    assert "if (conditions.abortNow || !conditions.sdMounted) return;" in guard
    activation = update.split("if (publication_ != Publication::Done)")[1].split("++completion_.sequence")[0]
    assert activation.index("if (!activate())") < activation.index("return;")


def test_retry_gate_does_not_rescan_all_images_in_one_turn():
    source = (ROOT / "src/ImmichSyncService.cpp").read_text()
    process = source.split("bool ImmichSyncService::processDownloaded(")[1].split(
        "bool ImmichSyncService::activate()")[0]
    assert "validateGeneration(" not in process
    gate = process.split("if (retryCheckCount_)")[1].split("return submitProcessing()")[0]
    assert gate.index("validateImage(") < gate.index("checked_ < retryCheckCount_")
    assert gate.index("photoretry::decide(") < gate.index("photoretry::kBackoffMs")
    assert 'fail("storage_fault")' in gate

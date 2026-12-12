"""Static ownership regressions, not an ESP32 concurrency or TLS acceptance test."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def functions():
    source = (ROOT / "src/NtfyClient.cpp").read_text()
    matches = list(re.finditer(r"^.*NtfyClient::(\w+)\([^\n]*", source, re.M))
    return {m[1]: source[m.start():matches[i + 1].start() if i + 1 < len(matches) else len(source)]
            for i, m in enumerate(matches)}


def test_tls_client_is_only_touched_by_worker_methods():
    for name, body in functions().items():
        if "tls_" in body:
            assert name.startswith("worker"), name


def test_message_store_is_never_called_from_worker():
    for name, body in functions().items():
        if "store_->" in body:
            assert name in {"begin", "publishCheckpoint", "consumeRecord", "update"}, name


def test_partial_writes_and_no_actor_deletion_from_main():
    source = (ROOT / "src/NtfyClient.cpp").read_text()
    assert "ntfyowner::writeAll" in functions()["workerWrite"]
    assert "vTaskDelete" not in source
    assert "setInsecure" not in source
    assert "xTaskCreatePinnedToCore" in functions()["begin"]
    assert "no synchronous fallback" in functions()["begin"]


def test_main_handoff_waits_for_quiescence_and_keeps_local_ota_health():
    source = (ROOT / "src/main.cpp").read_text()
    assert "immichSync != nullptr && ntfyClient.quiescent()" in source
    assert "otaService->updateLocalHealth()" in source
    assert "workerQuiescent && ntfyClient.quiescent()" in source
    assert "ntfyClient.setAudioMemoryRequirement" in source


def test_rollback_health_is_not_part_of_lazy_tls_object():
    source = (ROOT / "src/OtaService.cpp").read_text()
    health = source.split("void OtaService::updateFirstBootHealth()", 1)[1].split(
        "void OtaService::update(", 1)[0]
    assert "tls_" not in health
    assert "esp_ota_mark_app_valid_cancel_rollback" in health
    assert "esp_ota_mark_app_invalid_rollback_and_reboot" in health


def test_pause_and_idle_to_active_admission_share_short_lock():
    header = (ROOT / "include/NtfyClient.h").read_text()
    pause = header.split("void setPaused(bool value)", 1)[1].split("bool paused()", 1)[0]
    connect = functions()["workerConnect"]
    assert "portENTER_CRITICAL(&admissionMux_)" in pause
    assert "portENTER_CRITICAL(&admissionMux_)" in connect
    locked = connect.split("portENTER_CRITICAL(&admissionMux_)", 1)[1]
    assert locked.index("if (interrupted())") < locked.index("quiescent_.store(false)")
    assert locked.index("quiescent_.store(false)") < locked.index("tls_.acquire()")

"""Scheduler ownership contracts; hardware timing is a separate gate."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def test_blocking_requests_are_not_in_the_production_loop():
    source = (ROOT / "src/ImmichSyncService.cpp").read_text()
    methods = re.split(r"^(?:bool|void) ImmichSyncService::", source, flags=re.M)
    callers = {method.split("(")[0] for method in methods[1:]
               if re.search(r"\b(?:postJson|openGet|fetchAlbum|fetchMetadataPage|fetchEditDigest)\(",
                            method.split("{", 1)[-1])}
    # update has one development-only read-only probe.
    assert callers == {"startFetch", "fetchAlbum", "fetchMetadataPage",
                       "fetchEditDigest", "update"}
    update = next(m for m in methods if m.startswith("update("))
    assert update.count("openGet(") == 1
    assert "openGet(" in update.split("if (diagnosticReadOnlyProbePending_)")[1].split(
        "if (workerSelfTestRequested_)")[0]
    assert update.index("finishFetch();") < update.index("deferActive(")
    assert "xTaskCreate" not in source


def test_incompatible_revision_is_checked_before_staging():
    source = (ROOT / "src/ImmichSyncService.cpp").read_text()
    compare = source.split("bool ImmichSyncService::compareNextRecord()")[1].split(
        "bool ImmichSyncService::beginNextRecord()")[0]
    guard, rest = compare.split('fail("source_incompatible_cached")')
    assert "item.id, incompatibleSourceId_" in guard
    assert "item.version, incompatibleSourceVersion_" in guard
    assert "removeTree(kStagePath)" in rest


def test_fetch_deadline_covers_core_zero_handshake():
    source = (ROOT / "src/ImmichSyncService.cpp").read_text()
    assert "kFetchHandshakeSeconds = 10;" in source
    for method in ("openGet", "postJson"):
        body = source.split(f"bool ImmichSyncService::{method}(")[1].split("\n}")[0]
        assert "setHandshakeTimeout(kFetchHandshakeSeconds)" in body
        assert "setCACert(" in body


def test_beta_ringing_status_returns_before_verbose_uart_output():
    source = (ROOT / "src/main.cpp").read_text()
    status = source.split("case alarmclock::AlarmSerialCommandType::Status:")[1]
    guard = status.split("alarmService.printStatus();")[0]
    assert "AlarmState::Ringing" in guard and "return;" in guard

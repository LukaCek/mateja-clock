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

"""Run the actual pure deferred OTA policy and check the wiring contract."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_deferred_policy(tmp_path):
    src = tmp_path / "deferred.cpp"
    src.write_text(r'''
        #include <cassert>
        #include "PortalOtaPolicy.h"
        using namespace portalota;
        int main() {
            Deferred q;
            assert(q.next(10,true,true,true,false,true)==Decision::Wait);
            assert(!q.queue(Action::None,10));
            assert(q.queue(Action::Check,10));
            assert(!q.queue(Action::Install,11));
            assert(q.next(11,false,true,true,false,true)==Decision::Wait);
            assert(q.next(11,true,false,true,false,true)==Decision::Wait);
            assert(q.next(11,true,true,false,false,true)==Decision::Wait);
            assert(q.next(11,true,true,true,false,false)==Decision::Alarm);
            assert(q.next(11,false,false,false,true,true)==Decision::Alarm);
            assert(q.next(11,true,true,true,false,true)==Decision::Dispatch);
            assert(q.take()==Action::Check);
            assert(q.take()==Action::None);
            assert(q.queue(Action::Install,0xfffffff0u));
            assert(q.next(0x10,true,false,true,false,true)==Decision::Wait);
            assert(q.next(0xfffffff0u+kReconnectDeadlineMs,true,true,true,false,true)
                   ==Decision::Timeout);
            assert(q.take()==Action::Install);
            assert(!q.active());
        }
    ''')
    binary = tmp_path / "deferred"
    subprocess.run(["g++", "-std=c++11", "-I", str(ROOT / "include"),
                    str(src), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)


def test_portal_ota_wiring():
    setup = (ROOT / "src/SetupPortal.cpp").read_text()
    services = (ROOT / "src/PortalServices.cpp").read_text()
    main = (ROOT / "src/main.cpp").read_text()
    ota = (ROOT / "src/OtaService.cpp").read_text()
    assert "if (server_->closeDelivered)" in setup and "server_->services.commitOtaOnClose();" in setup
    assert "if(safeClose){anniversaryPreviewReady_=" in setup and "PortalServices::requestUploadBatch(true);}server_->services.commitOtaOnClose();" in setup
    assert "closeDelivered = n == 0;" in setup
    assert "ota->queuePortalRequest(otaAction_)" in services
    assert 'strcmp(repo,ota->repository())' in services
    assert "otaService->tickPortalRequest(otaConditions, setupPortal.stationRestored())" in main
    assert main.index("otaService->tickPortalRequest(") < main.index("const bool otaExclusive", main.index("otaService->tickPortalRequest("))
    assert "requestUpdate() : requestCheck()" in ota
    assert "esp_ota_set_boot_partition(target_)" in ota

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


def test_shared_connector_admission_and_cancel(tmp_path):
    source=(ROOT/'src/OtaService.cpp').read_text()
    methods=source[source.index('void OtaService::startConnection('):source.index('bool OtaService::beginManifest(')]
    unit=tmp_path/'connector.cpp'
    unit.write_text(r'''
#include <cassert>
#include <atomic>
#include <cstring>
#include "OtaAdmission.h"
namespace otalogic {enum class OtaState{kIdle,kChecking,kFailed,kCancelled};}
unsigned freeBytes=otaadmission::kTlsFree+otaadmission::kStackBytes+otaadmission::kTaskOverhead;
unsigned largest=otaadmission::kTlsLargest;
constexpr auto kConnectorStackBytes=otaadmission::kStackBytes;
constexpr unsigned kInternalCaps=1,tskIDLE_PRIORITY=0,pdPASS=1;
unsigned heap_caps_get_free_size(unsigned){return freeBytes;}
unsigned heap_caps_get_largest_free_block(unsigned){return largest;}
#define DIAG_PRINTF(...)
unsigned launched=0,deleted=0;bool launchOK=true;
int xTaskCreatePinnedToCore(void(*)(void*),const char*,unsigned stack,void*,unsigned priority,void*,int core){++launched;assert(stack==kConnectorStackBytes&&priority==0&&core==0);return launchOK?pdPASS:0;}
void vTaskDelete(void*){++deleted;}
struct OtaService {
 struct Conditions{bool alarmActive=false,alarmAudioPlaying=false,rebootSafe=true,wifiConnected=true,timeValid=true;};
 otalogic::OtaState state_=otalogic::OtaState::kIdle;
 bool connecting_=false,firmwareConnection_=false,soundMode_=false,catalogMode_=false,automatic_=false,autoApproval_=false;
 std::atomic<bool> cancelConnection_{false},connectionDone_{false};
 const char* connectionError_=nullptr;const char* cancelReason_=nullptr;const char* error=nullptr;const char* opened=nullptr;const char* result=nullptr;
 const char* soundUrl_="audio",*firmwareUrl_="fw",*catalogUrl_="catalog",*soundManifestUrl_="audio-meta",*manifestUrl_="fw-meta",*autoUrl_="exact-tag-auto";
 struct {unsigned size=10;}manifest_;
 unsigned closed=0,body=0;
 void startConnection(bool);static void connectTask(void*);void finishConnection(const Conditions&);
 const char* openUrl(const char* url,unsigned n,bool length){opened=url;assert(length==(n==10));return result;}
 void closeHttp(){++closed;}
 void fail(const char* s){error=s;state_=otalogic::OtaState::kFailed;}
 void abortDownload(const char* s,bool cancelled){assert(cancelled);error=s;state_=otalogic::OtaState::kCancelled;}
 void beginSound(){body=1;}void beginFirmwareDownload(){body=2;}void beginManifest(){body=3;}
};
''' + methods + r'''
int main(){using namespace otaadmission;
 assert(beforeTask(freeBytes,largest));assert(!beforeTask(freeBytes-1,largest));assert(!beforeTask(freeBytes,largest-1));
 assert(beforeTls(kTlsFree,kTlsLargest,kStackFree));assert(!beforeTls(kTlsFree-1,kTlsLargest,kStackFree));assert(!beforeTls(kTlsFree,kTlsLargest-1,kStackFree));assert(!beforeTls(kTlsFree,kTlsLargest,kStackFree-1));
 OtaService skipped;--freeBytes;skipped.startConnection(false);assert(!skipped.connecting_&&launched==0&&strcmp(skipped.error,"connector memory unavailable")==0);++freeBytes;
 launchOK=false;skipped.startConnection(false);assert(!skipped.connecting_&&launched==1);launchOK=true;
 OtaService::Conditions c;
 // All seven actual entry modes share the same connector and guarded reserve.
 for(unsigned mode=0;mode<7;mode++){
  OtaService s;s.soundMode_=mode==1||mode==4;s.catalogMode_=mode==2;s.automatic_=mode>=5;s.autoApproval_=mode==5;
  s.startConnection(mode==3||mode==4||mode==6);assert(s.connecting_&&!s.connectionDone_);
  OtaService::connectTask(&s);assert(s.connectionDone_&&s.closed==0);s.finishConnection(c);
  const char* names[]={"fw-meta","audio-meta","catalog","fw","audio","exact-tag-auto","exact-tag-auto"};
  assert(strcmp(s.opened,names[mode])==0&&s.body==(mode==3||mode==6?2:mode==4?1:3)&&!s.connecting_);
 }
 OtaService interrupted;interrupted.startConnection(false);c.alarmActive=true;interrupted.finishConnection(c);
 assert(interrupted.cancelConnection_&&interrupted.connecting_&&interrupted.body==0);c.alarmActive=false;
 OtaService::connectTask(&interrupted);assert(interrupted.closed==1);interrupted.finishConnection(c);
 assert(!interrupted.connecting_&&interrupted.body==0&&strcmp(interrupted.error,"alarm started")==0);
 OtaService refused;refused.result="TLS memory unavailable";refused.startConnection(false);OtaService::connectTask(&refused);refused.finishConnection(c);
 assert(refused.closed==1&&refused.body==0&&strcmp(refused.error,"TLS memory unavailable")==0);
 OtaService missing;missing.automatic_=missing.autoApproval_=true;missing.result="automatic approval absent";missing.startConnection(false);OtaService::connectTask(&missing);missing.finishConnection(c);assert(missing.closed==1&&missing.body==0&&missing.state_==otalogic::OtaState::kIdle&&!missing.autoApproval_);
 OtaService low;low.automatic_=true;--largest;const unsigned old=launched;low.startConnection(false);assert(!low.connecting_&&launched==old);++largest;
 assert(deleted==10);
}
''')
    exe=tmp_path/'connector';subprocess.run(['g++','-std=c++11','-I',str(ROOT/'include'),str(unit),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
    hop=source[source.index('const char* OtaService::openUrl('):source.index('void OtaService::abortDownload(')]
    assert hop.index('otaadmission::beforeTls(')<hop.index('http_.GET()')
    assert hop.index('tls_.acquire()')<hop.index('otaadmission::beforeTls(')
    assert 'setCACertBundle(x509_crt_bundle_start)' in hop and 'setInsecure' not in hop
    assert 'setConnectTimeout(kConnectTimeoutMs)' in hop and 'redirect <= kMaxRedirects' in hop
    assert hop.index('if(cancelConnection_) return "cancelled";',hop.index('http_.GET()'))<hop.index('if (status == HTTP_CODE_MOVED_PERMANENTLY')
    main=(ROOT/'src/main.cpp').read_text();assert 'otaExclusive && workerQuiescent && ntfyClient.quiescent()' in main
    assert 'reset_reason=%u' in main and 'esp_reset_reason()' in main
    relay=(ROOT/'src/RtcLinkService.cpp').read_text();assert relay.count('unsigned(esp_reset_reason())')==2
    assert 'doc["resetReason"] = unsigned(esp_reset_reason())' in (ROOT/'src/PortalServices.cpp').read_text()


def test_github_tls_timeout_matches_physically_qualified_bound():
    source=(ROOT/'src/OtaService.cpp').read_text()
    assert 'kHandshakeTimeoutSeconds = 15' in source
    assert 'kSocketTimeoutSeconds = 10' in source
    assert 'kConnectTimeoutMs = 10000' in source
    assert 'tls_->setHandshakeTimeout(kHandshakeTimeoutSeconds)' in source
    assert 'tls_->setTimeout(kSocketTimeoutSeconds)' in source
    assert 'millis()-started' in source and 'TLS error=%d' in source


def test_redirect_full_cleanup_reconstructs_before_release(tmp_path):
    src=tmp_path/'lifecycle.cpp'
    src.write_text(r'''
#include <cassert>
#include "OtaHttpLifecycle.h"
#include "DetachingHttpClient.h"
unsigned constructed=0,destroyed=0,stopped=0,detached=0;
bool tlsLive=true,borrowed=false;
struct MockClient{void stop(){assert(tlsLive);++stopped;}};MockClient client;
struct Base {
 Base(){++constructed;}
 MockClient* _client=nullptr;
 bool retained=false;
 void end(){if(_client){assert(tlsLive);if(borrowed)_client->stop();}}
 ~Base(){assert(!_client);retained=false;++destroyed;}
};
struct Lease{void reset(){assert(destroyed==constructed);tlsLive=false;++detached;}};
int main(){using Http=DetachingHttpClient<Base>;Http http;Lease lease;
 for(unsigned hop=0;hop<3;++hop){tlsLive=true;borrowed=hop%2;http._client=&client;http.retained=true;
  otahttp::renew(http,lease);assert(!http.retained&&http._client==nullptr&&!tlsLive);assert(detached==hop+1);}
 assert(constructed==4&&destroyed==3&&stopped==1);
}
''')
    binary=tmp_path/'lifecycle'
    subprocess.run(['g++','-std=c++11','-I',str(ROOT/'include'),str(src),'-o',str(binary)],check=True);subprocess.run([str(binary)],check=True)
    source=(ROOT/'src/OtaService.cpp').read_text()
    cleanup=source[source.index('void OtaService::closeHttp()'):source.index('const char* OtaService::stateName(')]
    assert cleanup.index('stream_ = nullptr')<cleanup.index('otahttp::renew(http_,tls_)')
    assert 'hop cleanup internal8=' in cleanup
    redirect=source[source.index('if (status == HTTP_CODE_MOVED_PERMANENTLY'):source.index('if (status != HTTP_CODE_OK)')]
    assert redirect.index('const String location')<redirect.index('closeHttp()')<redirect.index('continue;')
    assert 'static_cast<size_t>(n) >= sizeof(url)' in redirect
    assert 'kTlsLargest = 34U*1024U' in (ROOT/'include/OtaAdmission.h').read_text()

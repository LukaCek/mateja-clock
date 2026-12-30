"""Physical watchdog and durable run-latch scheduler safety guards."""
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def test_background_scheduler_priority_and_latch():
    s=(ROOT/'src/PortalServices.cpp').read_text()
    assert 'background||(!localmem::backgroundPaused()&&allowed' in s
    assert 'if(localmem::backgroundPaused()){if(uploadBatch.active){uploadBatch.detail=localupload::Detail::Paused;uploadBatch.end(now,localupload::Reason::Pending);}return;}' in s
    assert 'if(!allowed||!parked||pending' in s
    assert s.index('localmem::beginRemoteRun(unsigned(j->slot))')<s.index('xTaskCreatePinnedToCore(worker,"local_memory_sync"')
    assert '12288,j.get(),tskIDLE_PRIORITY' in s
    assert 'terminal=persisted&&localmem::finishRemoteRun()' in s
    worker=s[s.index('void worker(void*'):s.index('immichconfig::Config storedPhotos()')]
    assert worker.index('deferred post-allocation memory') < worker.index('verifyQueueFile(job)')
    assert 'localmem::verifyRemoteStateWithRetry' in worker
    assert 'localmem::remoteAdmission' in s[s.index('bool mediaConnectAttempt'):s.index('void mediaFault')]
    assert 'doc["localBackground"]=!localmem::backgroundPaused()' in s
    assert 'd.localBackground===false' in (ROOT/'include/PortalPage.h').read_text()
    assert 'id="localRetry"' in (ROOT/'src/SetupPortal.cpp').read_text()
    assert 'id="remoteUpload"' not in (ROOT/'src/SetupPortal.cpp').read_text()
    assert 'strcmp(confirm,"yes")||!localmem::backgroundPaused()||!soundDeleteAvailable()' in s
    assert 'form.count!=2||background' in s and 'localRetryAllowed' in s

"""Volatile preview policy, production close handoff and read-only wiring."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_preview_policy_and_safety(tmp_path):
    p=tmp_path/'preview.cpp';p.write_text(r'''
#include "AnniversaryPreview.h"
#include <cassert>
int main(){using anniversarypreview::Session;Session s;uint32_t t=0xfffffff0;
 assert(s.request(t)&&!s.request(t)&&s.waiting()&&!s.active());
 assert(!s.start(t,false,2)&&s.waiting());assert(!s.expired(t+Session::kWaitMs-1)&&s.expired(t+Session::kWaitMs));
 assert(!s.start(t+Session::kWaitMs,true,2));s.cancel();assert(!s.active()&&!s.waiting());
 assert(s.request(t)&&s.start(t+123,true,2)&&s.active()&&s.count()==2&&!s.gallery());
 assert(s.open()&&s.gallery()&&s.index()==0);s.move(true);assert(s.index()==0);s.move(false);s.move(false);assert(s.index()==1);s.back();assert(!s.gallery()&&s.active());
 assert(!s.expired(t+123+Session::kViewMs-1)&&s.expired(t+123+Session::kViewMs));s.cancel();
 assert(s.request(0)&&s.start(1,true,0)&&!s.open());s.cancel();assert(!s.active());Session reboot;assert(!reboot.waiting()&&!reboot.active());
}
''');exe=tmp_path/'preview';subprocess.run(['g++','-std=c++11','-Wall','-Werror','-I',str(ROOT/'include'),str(p),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
    setup=(ROOT/'src/SetupPortal.cpp').read_text();main=(ROOT/'src/main.cpp').read_text()
    assert 'server_->closeDelivered' in setup and 'anniversaryPreviewReady_=server_->services.anniversaryPreviewQueued()&&server_->services.anniversaryPreviewAvailable()' in setup
    assert setup.count('anniversaryPreviewReady_=server_')==1
    assert 'if(setupPortal.takeAnniversaryPreview())anniversaryPreview.request(millis());' in main
    preview=main[main.index('void drawAnniversaryPreviewInvitation(){'):main.index('bool requestSetup(')]
    for forbidden in ('markViewed(', 'prepareGallery(', 'completeSync(', 'completeLocal(', 'ensureMonth(', 'setStart(', 'requestSync(', 'save(', 'SD.remove(', 'requestUploadBatch('):assert forbidden not in preview
    assert 'localmem::galleryItem(anniversaryPreview.index(),true' in preview and 'photos.renderAssetId(id)' in preview
    assert 'if(handleAnniversaryPreviewTap(x,y))return;' in main
    assert 'anniversaryPreview.waiting()&&!foregroundAfterPortal&&!networkExclusive&&!immichDemand&&!localSyncDemand' in main

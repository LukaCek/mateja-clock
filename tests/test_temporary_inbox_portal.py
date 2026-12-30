"""Temporary browser maintenance is retired; valid former requests reject."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_temporary_inbox_retired(tmp_path):
    src=tmp_path/'inbox.cpp';src.write_text(r'''
#include <cassert>
#include <string>
#include "SetupPolicy.h"
int main(){using setupportal::Route;
 for(const auto body:{std::string("op=list&page=0"),std::string("op=delete&id=fixture&channel=17&confirm=yes")}){
  const std::string h="POST /inbox-maintenance HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: http://192.168.4.1\r\nX-Session: session\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
  std::string req=h;assert(setupportal::route(&req[0],"session")==Route::Reject);
 }
}
''');exe=tmp_path/'inbox';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(src),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
    files=['include/PortalPage.h','include/SetupPolicy.h','include/PortalServices.h','src/SetupPortal.cpp','src/PortalServices.cpp','src/main.cpp']
    for path in files:
        text=(ROOT/path).read_text()
        for forbidden in ('/inbox-maintenance','inboxMaintenance','temporaryInbox','deleteInboxMessage'):
            assert forbidden not in text,path
    assert 'id="inbox"' in (ROOT/'src/SetupPortal.cpp').read_text() # NTFY config retained

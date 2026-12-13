"""Host policy checks (no physical SD, network or audio claims)."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_ringtone_catalog(tmp_path):
    src=tmp_path/"test.cpp"
    src.write_text(r'''
        #include <cassert>
        #include "RingtoneCatalog.h"
        using namespace ringtone;
        int main(){
            Catalog c;
            assert(c.freeSlot()==0);
            Entry e;
            strcpy(e.hash,"059dc3126dc94279b65d9f42ca8f3c90141db2a8ee5ab6b39639eea48c79ec30");
            strcpy(e.name,"Nezno jutro");e.size=176444;
            assert(e.valid());c.slots[0]=e;
            assert(c.find(e.hash)==0 && c.freeSlot()==1);
            assert(c.find("../alarm.wav")==-1);
            e.hash[0]='Z';assert(!e.valid());e=c.slots[0];e.size=kMaxBytes+1;assert(!e.valid());
            unsigned char w[44]={82,73,70,70,52,177,2,0,87,65,86,69,102,109,116,32,
                16,0,0,0,1,0,1,0,34,86,0,0,68,172,0,0,2,0,16,0,100,97,116,97,16,177,2,0};
            // 176444 = 0x2b13c; RIFF size 0x2b134; data size 0x2b110
            assert(canonicalWav(w,44,176444));
            w[22]=2;assert(!canonicalWav(w,44,176444));
            w[22]=1;assert(!canonicalWav(w,43,176444));
        }
    ''')
    binary=tmp_path/"test"
    subprocess.run(["g++","-std=c++11","-I",str(ROOT/"include"),str(src),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)

def test_ringtone_integration_contract():
    service=(ROOT/"src/PortalServices.cpp").read_text()
    store=(ROOT/"src/RingtoneStore.cpp").read_text()
    audio=(ROOT/"src/AlarmAudio.cpp").read_text()
    assert "tls.setCACertBundle(roots)" in service
    assert "ringtone::readStage" in service
    assert "!strcmp(hex,job.tone.hash)" in service
    assert "ringtone::publish(job.slot,job.tone)" in service
    assert "cached.slots[slot].valid()" in store
    assert "ringtone::activePath()" in audio and "connected=connect(path)" in audio

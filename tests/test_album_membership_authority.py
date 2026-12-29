"""Compile actual committed snapshot membership verification; no server or device."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_exact_complete_album_list_required(tmp_path):
    s=(ROOT/'src/ImmichSyncService.cpp').read_text()
    record=s[s.index('struct Record {'):s.index('\n};',s.index('struct Record {'))+3]
    parse=s[s.index('bool parseRecord('):s.index('bool readLine(')]
    member=s[s.index('bool membershipUuid('):s.index('bool validateState(')]
    p=tmp_path/'member.cpp';p.write_text(r'''
#include <ArduinoJson.h>
#include "ImmichConfig.h"
#include <cassert>
#include <cstring>
#include <string>
#include <cstdio>
namespace immichsync{constexpr unsigned kMaxAssets=128;}
constexpr int kMainSdWaitMs=25,FILE_READ=0;
std::string content;
struct File{size_t at=0;explicit operator bool(){return true;}bool available(){return at<content.size();}int read(){return available()?uint8_t(content[at++]):-1;}};
struct SDT{File open(const char*,int){return {};}}SD;
struct SdArbiter{struct Guard{Guard(unsigned){}explicit operator bool(){return true;}};};
'''+record+parse+member+r'''
int main(){const char* a="11111111-1111-1111-1111-111111111111",*b="22222222-2222-2222-2222-222222222222",*c="33333333-3333-3333-3333-333333333333";std::string h="{\"version\":2,\"records\":2,\"last_successful_remote_count\":2}\n";
 auto line=[](const char* id,int n){char f[32];snprintf(f,sizeof(f),"photo_%04d.jpg",n);return std::string("{\"id\":\"")+id+"\",\"version\":\""+std::string(64,'a')+"\",\"filename\":\""+f+"\"}\n";};
 bool present=false;content=h+line(a,1)+line(b,2);assert(completeAlbumMembership("/mock",2,a,present)&&present);assert(completeAlbumMembership("/mock",2,c,present)&&!present);
 assert(!completeAlbumMembership("/mock",3,c,present));content=h+line(a,1);assert(!completeAlbumMembership("/mock",2,c,present));content=h+line(a,1)+line(a,2);assert(!completeAlbumMembership("/mock",2,c,present));content=h+line(a,1)+line(b,3);assert(!completeAlbumMembership("/mock",2,c,present));content=h+line(a,1)+line("wrong",2);assert(!completeAlbumMembership("/mock",2,c,present));content=h+line(a,1)+line(b,2)+"garbage";assert(!completeAlbumMembership("/mock",2,c,present));content=h+line(a,1)+line(b,2);content.pop_back();assert(!completeAlbumMembership("/mock",2,c,present));
}
''')
    json_header=ROOT/'.pio/libdeps/cyd_tiny_wav_development/ArduinoJson/src'
    exe=tmp_path/'member';subprocess.run(['g++','-std=c++17','-I',str(json_header),'-I',str(ROOT/'include'),str(p),str(ROOT/'src/ImmichConfig.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
    assert s.index('if (publication_ != Publication::Done)')<s.index('if(localReconcileSlot_<localmem::kSlots+localmem::kDeleteSlots)')
    assert 'completeAlbumMembership(kStatePath,remoteCount_,asset,present)' in s
    assert 'localReconcileSlot_=0' in s
    main=(ROOT/'src/main.cpp').read_text();i=main.index('if(!strncmp(command,"localmem"');x=main[i:main.index('if (strncmp(command, "photos"',i)]
    assert 'networkLease().owner()==NetworkOwner::None' in x and '!setupPortal.active()' in x and 'minutesUntilNextScheduledAlarm()>15' in x
    assert 'strlen(text)==33&&!strcmp(text+29," YES")' in x

"""Compile actual dual-copy SD manifest implementation against a faulting fake filesystem."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_manifest_power_loss_capacity_and_recovery(tmp_path):
    src=(ROOT/'src/PortalServices.cpp').read_text()
    logic=src[src.index('constexpr const char* queueCopies'):src.index('void digestHex(')]
    cpp=tmp_path/'queue.cpp'
    cpp.write_text(r'''
#include "PhotoQueue.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <algorithm>
#include <memory>
#include <new>
#include <cstdlib>
bool failAlloc=false;void* operator new(size_t n,const std::nothrow_t&) noexcept {if(failAlloc&&n==sizeof(photoqueue::Manifest))return nullptr;return std::malloc(n);}
std::map<std::string,std::string> files;constexpr char stagePath[]="/mock/stage";
bool tear=false,readFail=false;
struct File{std::string path;size_t off=0;bool valid=false;explicit operator bool(){return valid;}
 size_t size(){return files[path].size();}
 size_t read(uint8_t* d,size_t n){if(readFail)return 0;auto& v=files[path];n=std::min(n,v.size()-off);memcpy(d,v.data()+off,n);off+=n;return n;}
 size_t write(const uint8_t* d,size_t n){if(tear)n/=2;files[path].append(reinterpret_cast<const char*>(d),n);return n;}
 void flush(){}void close(){valid=false;}};
constexpr int FILE_READ=0,FILE_WRITE=1;
struct SDT{File open(const char* p,int mode){if(mode==FILE_WRITE)files[p]="";return {p,0,files.count(p)!=0};}bool exists(const char* p){return files.count(p);}bool remove(const char* p){return files.erase(p);}bool rename(const char* a,const char* b){if(!exists(a)||exists(b))return false;files[b]=files[a];files.erase(a);return true;}}SD;
struct SdArbiter{struct Guard{Guard(unsigned){}explicit operator bool(){return true;}};};
''' +logic+r'''
void fill(photoqueue::Item& i,uint32_t bytes){i={};i.bytes=bytes;i.kind=1;i.state=photoqueue::State::Queued;memset(i.sha1,'a',40);memset(i.sha256,'b',64);}
int main(){using namespace photoqueue;
 assert(loadQueue()&&queueCopy==-1);queueValid=true;
 auto m=queueManifest;memset(m.destination,'c',64);fill(m.items[0],kMaxFile);
 assert(admit(queueManifest,kMaxFile,kMaxFile+kReserve));assert(!admit(queueManifest,kMaxFile,kMaxFile+kReserve-1));
 assert(saveQueue(m)&&queueManifest.generation==1&&queueCopy==0);
 auto next=queueManifest;fill(next.items[1],kMaxFile);const auto beforeAlloc=files;failAlloc=true;assert(!saveQueue(next)&&files==beforeAlloc&&queueValid&&queueManifest.generation==1);failAlloc=false;tear=true;assert(!saveQueue(next));tear=false;
 queueManifest={};assert(loadQueue()&&queueManifest.generation==1&&count(queueManifest)==1);queueValid=true;
 assert(saveQueue(next)&&queueManifest.generation==2&&count(queueManifest)==2);
 // New slot may have reached disk even if acknowledgment/read-back was lost.
 next=queueManifest;next.items[0].state=State::Uncertain;next.items[0].attempts=1;readFail=true;assert(!saveQueue(next));readFail=false;
 queueManifest={};assert(loadQueue()&&queueManifest.generation==3&&queueManifest.items[0].state==State::Uncertain);queueValid=true;
 next=queueManifest;fill(next.items[2],kMaxFile);assert(saveQueue(next));assert(!admit(queueManifest,46,100000000));
 next=queueManifest;for(unsigned i=0;i<kSlots;i++)fill(next.items[i],46);assert(saveQueue(next));assert(!admit(queueManifest,46,100000000));
 // Recover a power loss between manifest intent and rename.
 next=queueManifest;next.items[0].state=State::Staging;assert(saveQueue(next));files[stagePath]=std::string(46,'x');assert(loadQueue()&&recoverQueue()&&queueManifest.items[0].state==State::Queued&&!SD.exists(stagePath));
 // Invalid both copies: fail closed rather than silently reclaiming data.
 files[queueCopies[0]]="corrupt";files[queueCopies[1]]="corrupt";assert(!loadQueue());
}
''')
    subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(cpp),'-o',str(tmp_path/'queue')],check=True)
    subprocess.run([str(tmp_path/'queue')],check=True)

def test_sequential_queue_scheduler(tmp_path):
    src=(ROOT/'src/PortalServices.cpp').read_text()
    logic=src[src.index('bool runQueue(Job& j)'):src.index('#if defined(ARDUINO)',src.index('bool runQueue(Job& j)'))]
    cpp=tmp_path/'schedule.cpp'
    cpp.write_text(r'''
#include "PhotoQueue.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace photoqueue;
Manifest queueManifest{};bool queueValid=true;unsigned t=0;bool cancel=false;
std::vector<int> calls;unsigned counts[kSlots]{};
uint32_t millis(){return t++;}void delay(unsigned n){t+=n;}
void queuePath(unsigned i,char (&p)[48]){snprintf(p,sizeof(p),"slot-%u",i);}
struct File{bool open=false;explicit operator bool(){return open;}void close(){open=false;}};
struct SdArbiter{struct Guard{Guard(unsigned){}explicit operator bool(){return true;}};};
struct Job{int slot=-1;unsigned bytes=0,uploaded=0;bool mayHaveUploaded=false;File file;const char* mediaResult=nullptr;char path[48]{},extension[5]{},digest[65]{},sha1Hex[41]{};bool interrupted(){return cancel;}};
bool verifyQueueFile(Job& j){return j.slot!=3;}
bool queueUpdate(Job& j,State s){queueManifest.items[j.slot].state=s;return true;}
bool photoUpload(Job& j){calls.push_back(j.slot);auto& i=queueManifest.items[j.slot];++counts[j.slot];if(j.slot==0&&counts[0]==1){i.state=State::Uncertain;++i.attempts;return false;}if(j.slot==2){i.state=State::Uncertain;++i.attempts;return false;}if(j.slot==4){cancel=true;return false;}i.state=State::Done;return true;}
''' +logic+r'''
int main(){for(unsigned i=0;i<kSlots;i++){queueManifest.items[i].state=State::Queued;queueManifest.items[i].bytes=64;queueManifest.items[i].kind=1;}
queueManifest.items[1].state=State::Blocked;queueManifest.items[2].attempts=2;Job j;
assert(!runQueue(j));assert((calls==std::vector<int>{0,0,2,4}));assert(queueManifest.items[0].state==State::Done);assert(queueManifest.items[1].state==State::Blocked);assert(queueManifest.items[2].attempts==3);assert(queueManifest.items[3].state==State::Blocked);assert(queueManifest.items[4].state==State::Queued);assert(t>=2000&&t<2500);
}
''')
    subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(cpp),'-o',str(tmp_path/'schedule')],check=True)
    subprocess.run([str(tmp_path/'schedule')],check=True)

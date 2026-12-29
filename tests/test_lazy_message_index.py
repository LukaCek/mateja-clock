"""Actual MessageService with disposable SD fixture; allocation failures preserve durable inbox."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_message_index_capacity_and_oom(tmp_path):
    (tmp_path/'Arduino.h').write_text('#pragma once\n#include <cstdint>\nstruct Console{void println(const char*){}void printf(const char*,...){} }; inline Console Serial;\n')
    (tmp_path/'SdArbiter.h').write_text('#pragma once\nstruct SdArbiter{struct Guard{Guard(unsigned){} explicit operator bool() const{return true;}};};\n')
    (tmp_path/'SD.h').write_text(r'''
#pragma once
#include <map>
#include <set>
#include <string>
#include <cstring>
#include <algorithm>
#include <cstdint>
constexpr int FILE_READ=0,FILE_WRITE=1;
struct File{std::string* data=nullptr;bool dir=false;size_t off=0;explicit operator bool() const{return data||dir;}bool isDirectory()const{return dir;}size_t size()const{return data?data->size():0;}size_t readBytes(char* out,size_t n){if(!data)return 0;n=std::min(n,data->size()-off);memcpy(out,data->data()+off,n);off+=n;return n;}int read(){char c;return readBytes(&c,1)==1?uint8_t(c):-1;}size_t write(const uint8_t* d,size_t n){if(!data)return 0;data->append(reinterpret_cast<const char*>(d),n);return n;}void close(){data=nullptr;dir=false;}void flush(){}};
inline struct Card{std::map<std::string,std::string> files;std::set<std::string> dirs;bool failRename=false;bool exists(const char* p){return files.count(p)||dirs.count(p);}File open(const char* p,int mode){if(dirs.count(p))return {nullptr,true};if(mode==FILE_WRITE)files[p].clear();if(!files.count(p))return {};return {&files[p]};}bool mkdir(const char* p){dirs.insert(p);return true;}bool remove(const char* p){return files.erase(p)>0;}bool rename(const char* a,const char* b){if(failRename||!files.count(a)||files.count(b))return false;files[b]=files[a];files.erase(a);return true;}} SD;
''')
    (tmp_path/'test.cpp').write_text(r'''
#include "MessageService.h"
#include <SD.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <new>
static unsigned blocks=0;static int failAfter=-1;
void* operator new[](std::size_t n,const std::nothrow_t&) noexcept {if(failAfter==0)return nullptr;if(failAfter>0)--failAfter;++blocks;return ::operator new[](n);}
using Result=MessageService::AddResult;
static constexpr char path[]="/clock/messages/messages.json";
static constexpr char checkpoint[]="/clock/messages/processed.json";
static messagelogic::InboxMessage message(unsigned n){messagelogic::InboxMessage m;m.channel=42;m.time=1700000000+n;snprintf(m.id,sizeof(m.id),"message-%u",n);snprintf(m.sender,sizeof(m.sender),"Synthetic sender %u",n);snprintf(m.text,sizeof(m.text),"Synthetic text %u",n);return m;}
int main(){
 MessageService a;a.begin(true);a.selectChannel(42);assert(a.count()==0&&blocks==0&&a.at(0).id[0]==0&&a.latestArrival().generation==0);
 failAfter=0;assert(a.addIncoming(message(0))==Result::kStorageWriteFailed&&a.count()==0&&!SD.exists(path));failAfter=-1;
 for(unsigned i=0;i<10;++i)assert(a.addIncoming(message(i))==Result::kAccepted);
 assert(blocks==1&&a.count()==10&&a.status().unreadCount==10&&a.saveProcessedId("message-9"));assert(a.latestArrival().generation==10&&a.latestArrival().channel==42&&!strcmp(a.latestArrival().id,"message-9"));
 const auto prior=SD.files[path], priorCheckpoint=SD.files[checkpoint];failAfter=0;assert(a.addIncoming(message(10))==Result::kStorageWriteFailed&&a.count()==10&&SD.files[path]==prior&&SD.files[checkpoint]==priorCheckpoint);failAfter=-1;
 for(unsigned i=10;i<100;++i)assert(a.addIncoming(message(i))==Result::kAccepted);
 assert(blocks==10&&a.count()==100&&a.status().unreadCount==100&&a.indexOfId("message-0")==99&&a.indexOfId("message-99")==0);
 const auto full=SD.files[path];assert(a.addIncoming(message(100))==Result::kStorageWriteFailed&&SD.files[path]==full&&a.count()==100);
 assert(a.addIncoming(message(50))==Result::kDuplicate&&a.latestArrival().generation==100);char sender[128],text[128];assert(a.openDetail(99,sender,sizeof(sender),text,sizeof(text))&&!strcmp(text,"Synthetic text 0"));
 assert(a.markReadAtIndex(99)&&a.firstPendingAckIndex()==99&&a.markAckSentAtIndex(99));assert(a.addIncoming(message(100))==Result::kAccepted&&a.count()==100&&blocks==10&&a.indexOfId("message-0")==-1);
 // Reboot restores all rows, order and read/ack state; existing disk layout unchanged.
 assert(a.markReadAtIndex(20)&&a.markAckSentAtIndex(20));const auto before=SD.files[path];
 MessageService b;b.begin(true);b.selectChannel(42);assert(b.latestArrival().generation==0&&b.count()==100&&b.at(20).read&&b.at(20).seenAckSent&&b.indexOfId("message-100")==0&&SD.files[path]==before);
 // Partial restore induced on block two: no writes, duplicate checkpoint or ACK permitted.
 failAfter=1;MessageService incomplete;incomplete.begin(true);incomplete.selectChannel(42);assert(incomplete.count()==10&&incomplete.firstPendingAckIndex()==-1);assert(!incomplete.markReadAtIndex(0)&&!incomplete.markAckSentAtIndex(0)&&!incomplete.saveProcessedId("message-100")&&!incomplete.resetProcessedId());assert(incomplete.addIncoming(message(100))==Result::kStorageWriteFailed&&incomplete.addIncoming(message(101))==Result::kStorageWriteFailed&&SD.files[path]==before&&SD.files[checkpoint]==priorCheckpoint);failAfter=-1;
 // A later normal reboot recovers all rows, explicit clear releases all blocks.
 incomplete.begin(true);assert(incomplete.count()==100&&incomplete.at(20).seenAckSent&&SD.files[path]==before);assert(incomplete.clearAll()&&incomplete.count()==0&&!SD.exists(path)&&SD.files[checkpoint]==priorCheckpoint);auto oldBlocks=blocks;assert(incomplete.addIncoming(message(101))==Result::kAccepted&&blocks==oldBlocks+1);
 // Exact delete only, other channel same ID retained, checkpoint unchanged.
 assert(incomplete.saveProcessedId("message-101"));auto checkpointBefore=SD.files[checkpoint];
 auto other=message(101);other.channel=99;assert(incomplete.addIncoming(other)==Result::kAccepted);
 auto dataBefore=SD.files[path];assert(!incomplete.deleteExact("message-101",77)&&!incomplete.deleteExact("missing",42)&&SD.files[path]==dataBefore);
 SD.failRename=true;assert(!incomplete.deleteExact("message-101",42)&&incomplete.count()==2&&SD.files[path]==dataBefore);SD.failRename=false;
 assert(incomplete.deleteExact("message-101",42)&&incomplete.count()==1&&incomplete.at(0).channel==99&&SD.files[checkpoint]==checkpointBefore);
 MessageService reboot;reboot.begin(true);reboot.selectChannel(42);assert(reboot.count()==1&&reboot.at(0).channel==99);
 auto kept=SD.files[path];SD.files[path]+="broken line\n";assert(!reboot.deleteExact("message-101",99)&&reboot.count()==1);SD.files[path]=kept;
 // Interrupted rename restores old final after reboot, then deleting final row commits a valid empty store.
 assert(SD.rename(path,"/clock/messages/messages.json.bak"));MessageService interrupted;interrupted.begin(true);interrupted.selectChannel(42);assert(interrupted.count()==1&&SD.files[path]==kept);
 assert(interrupted.deleteExact("message-101",99)&&interrupted.count()==0&&SD.exists(path)&&SD.files[path].empty()&&SD.files[checkpoint]==checkpointBefore);
 MessageService empty;empty.begin(true);empty.selectChannel(42);char last[32];empty.lastProcessedId(last,sizeof(last));assert(empty.count()==0&&!strcmp(last,"message-101"));
 // Refuse to delete an arrival whose checkpoint was not yet durably advanced.
 assert(empty.addIncoming(message(102))==Result::kAccepted&&empty.saveProcessedId("message-102"));assert(empty.addIncoming(message(103))==Result::kAccepted);
 assert(!empty.deleteExact("message-103",42)&&empty.count()==2);assert(empty.saveProcessedId("message-103")&&empty.deleteExact("message-103",42));

}
''')
    exe=tmp_path/'test'
    subprocess.run(['g++','-std=c++17','-I'+str(tmp_path),'-I'+str(ROOT/'include'),str(ROOT/'src/MessageService.cpp'),str(ROOT/'src/MessageLogic.cpp'),str(tmp_path/'test.cpp'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

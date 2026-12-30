from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_exact_photo_delete_service(tmp_path):
 src=(ROOT/'src/PortalServices.cpp').read_text();methods=src[src.index('const char* PortalServices::deletePhoto('):src.index('bool PortalServices::anniversaryPreviewAvailable()')]
 unit=tmp_path/'delete.cpp';unit.write_text(r'''
#include <cassert>
#include <cstring>
#include <string>
#include <ArduinoJson.h>
#include "SetupEdit.h"
#include "PortalServices.h"
#include "ImmichConfig.h"
constexpr char asset[]="11111111-1111-1111-1111-111111111111",album[]="22222222-2222-2222-2222-222222222222",wrong[]="33333333-3333-3333-3333-333333333333",localId[]="L-00-aaaaaaaaaaaaaaaaaaaaaaaa";
bool sdMounted=true,safe=true,occupied=false,complete=true,available=true,mapped=false;void* background=nullptr;
unsigned localCalls=0,remoteCalls=0;
bool mediaSafe(){return safe;}bool PortalServices::busy()const{return occupied;}PortalServices::~PortalServices(){}
immichconfig::Config config;immichconfig::Config storedPhotos(){return config;}
void destinationDigest(const immichconfig::Config&,char (&dest)[65]){memset(dest,'b',64);dest[64]=0;}
void mbedtls_platform_zeroize(void* p,size_t n){memset(p,0,n);}
std::string cache;
struct File{size_t pos=0;bool valid=false;explicit operator bool(){return valid;}bool available(){return pos<cache.size();}int read(){return available()?uint8_t(cache[pos++]):-1;}size_t readBytes(char* out,size_t n){n=std::min(n,cache.size()-pos);memcpy(out,cache.data()+pos,n);pos+=n;return n;}void close(){valid=false;}};
constexpr unsigned FILE_READ=0;struct SDT{File open(const char*,unsigned){return {0,true};}bool exists(const char*){return available;}}SD;
struct SdArbiter{struct Guard{Guard(unsigned){}explicit operator bool(){return true;}};};
struct PhotoService{static const char* committedStatePath(){return "/mock/state";}};
struct ImmichSyncService{static bool completeCachedMembership(const char*,uint16_t expected,const char* id,bool& present){present=!strcmp(id,asset);return complete&&expected==2;}};
namespace immichsync{constexpr unsigned kMaxAssets=128;}
bool remoteFrame(const char* name,char* path,size_t cap){if(strcmp(name,"photo_0001.jpg"))return false;snprintf(path,cap,"/mock/photo.jpg");return true;}
namespace localmem{bool deletionSpaceAvailable(bool){return true;}bool deletionHidden(const char*){return false;}bool isLocalId(const char* s){return !strcmp(s,localId);}bool remoteMapped(const char*){return mapped;}bool requestLocalDeletion(const char* id,const char*,const char*,bool& queued){assert(!strcmp(id,localId));++localCalls;queued=false;return true;}bool requestRemoteDeletion(const char* id,const char* dest,const char* a){assert(!strcmp(id,asset)&&(!strcmp(a,album)||!*a)&&strlen(dest)==64);++remoteCalls;return true;}}
'''+methods+r'''
int main(){cache=std::string("{\"records\":2}\n{\"id\":\"")+asset+"\",\"filename\":\"photo_0001.jpg\"}\n";
 PortalServices s;config.valid=true;strcpy(config.albumId,album);auto run=[&](std::string text){char body[512];strcpy(body,text.c_str());return strstr(s.deletePhoto(body),"\"ok\":true")!=nullptr;};
 const auto selected=std::string("id=")+asset+"&confirm=yes";
 assert(!run("id=../private&confirm=yes")&&!run(std::string("id=")+asset+"&confirm=no")&&!run(selected+"&extra=x")&&!run(selected+"&id=x"));assert(!remoteCalls&&!localCalls);
 safe=false;assert(!run(selected));safe=true;occupied=true;assert(!run(selected));occupied=false;
 complete=false;assert(!run(selected));complete=true;mapped=true;assert(!run(selected));mapped=false;
 assert(!run(std::string("id=")+wrong+"&confirm=yes"));config.albumId[0]=0;assert(run(selected)&&remoteCalls==1);strcpy(config.albumId,album);available=false;assert(!run(selected));available=true;
 assert(run(selected)&&remoteCalls==2);config.valid=false;assert(run(std::string("id=")+localId+"&confirm=yes")&&localCalls==1&&remoteCalls==2);
}
''')
 exe=tmp_path/'delete';json=ROOT/'.pio/libdeps/cyd_tiny_wav_development/ArduinoJson/src';subprocess.run(['g++','-std=c++17','-I',str(json),'-I',str(ROOT/'include'),str(unit),str(ROOT/'src/ImmichConfig.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)

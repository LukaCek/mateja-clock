"""Actual upload worker with synthetic bytes and fake TLS; never reads any device or real album."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_original_photo_upload_worker(tmp_path):
    source=(ROOT/'src/PortalServices.cpp').read_text()
    worker=source[source.index('bool mediaConnectAttempt('):source.index('bool verifyQueueFile(')]+source[source.index('__attribute__((noinline)) bool legacyInAlbum('):source.index('bool runQueue(')]
    body=source[source.index('struct Body {'):source.index('bool readAlbums(')]
    header=r'''
#include <ArduinoJson.h>
#include <cassert>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <memory>
 #include "ImmichConfig.h"
#include "PinnedTlsCleanup.h"
#include "PhotoQueue.h"
#include "LocalMemoryStore.h"
#include "NtfyTimeouts.h"
#include "LocalUploadBatch.h"
static int tlsLive=0,originalOpen=0;
namespace localmem{bool hiddenAsset=false;int failState=-1;bool deletionHidden(const char*){return hiddenAsset;}bool updateRemote(unsigned,SyncMeta& m,uint8_t state,const char* asset,bool attempt,RemoteBlock block,bool explicitRound,bool legacyConfirmed){(void)explicitRound;(void)legacyConfirmed;if(int(state)==failState)return false;if((state==2||state==3)&&(tlsLive||originalOpen))return false;m.state=state;m.reserved=state==4?uint8_t(block):0;if(attempt){if(m.attempts==5)m.attempts=0;++m.attempts;}if(asset)strcpy(m.asset,asset);return true;}bool recordRemoteAlbum(unsigned,const char*,const char*){return true;}bool bindAlbumMembership(unsigned,const char*,const char*,const char*){return true;}bool bindDeletionAlbum(unsigned,DeleteMeta& d,const char* album){if(d.album[0])return false;strcpy(d.album,album);return true;}bool updateDeletion(unsigned,DeleteMeta& d,uint8_t state,const char* asset,uint32_t,bool){d.state=state;if(asset)strcpy(d.asset,asset);return true;}}
constexpr int MBEDTLS_ERR_SSL_WANT_READ=-1,MBEDTLS_ERR_SSL_WANT_WRITE=-2,MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY=-3,MBEDTLS_ERR_SSL_ALLOC_FAILED=-32512;
static const char album[]="11111111-1111-1111-1111-111111111111";
static const char asset[]="22222222-2222-2222-2222-222222222222";
static const char key[]="mock-key-only";
static std::vector<std::string> replies,requests;
static size_t index_=0,largestWrite=0;
static int connectFailureRc=0;
static unsigned t=0,attempts=0,failConnect=0,failConnectAt=0,deadline=0;static std::vector<unsigned> handshakeBudget;static unsigned handshakeRequired=0;
static size_t partial=0;static int writeFault=0;static unsigned waits=0,readWaits=0;static const uint8_t* wantPtr=nullptr;static size_t wantLen=0;static bool bodyWait=false,bodyStall=false;static unsigned bodyWaits=0;static bool cancelOnWait=false;static bool permanentWant=false,cancelNow=false,sdFail=false,footerFault=false;
uint32_t millis(){return ++t;}
void delay(unsigned ms){t+=ms;}
unsigned esp_random(){return 123;}
void mbedtls_platform_zeroize(void* p,size_t n){memset(p,0,n);}
unsigned char roots[]{0};const char kMATEJA_NTFY_CA_CERT[]="mock";
constexpr char stagePath[]="/mock";
std::string pixels("abc\0ghijklmnop",14);
struct File {
 bool open=false;size_t off=0;void close(){if(open)--originalOpen;open=false;}
 explicit operator bool()const{return open;}
 size_t size(){return pixels.size();}
 size_t read(uint8_t* v,size_t n){if(sdFail)return 0;n=std::min(n,pixels.size()-off);memcpy(v,pixels.data()+off,n);off+=n;return n;}
};
constexpr int FILE_READ=0;
bool removed=false;struct SDT{File open(const char*,int){++originalOpen;return {true,0};}bool remove(const char*){removed=true;return true;}}SD;
photoqueue::Manifest queueManifest{},queueScratch{};bool saveQueue(photoqueue::Manifest& next){queueManifest=next;return true;}
struct SdArbiter{struct Guard{Guard(unsigned){} explicit operator bool(){return true;}};};
struct WiFiClient {
 std::string readbuf;
 size_t off=0,ix=0;
 int read(){return off<readbuf.size()?uint8_t(readbuf[off++]):-1;}
 bool connected(){return off<readbuf.size();}
};
struct OwnedSecureClient:WiFiClient{
 OwnedSecureClient(){++tlsLive;}~OwnedSecureClient(){--tlsLive;}
 void setCACertBundle(unsigned char*){}void setCACert(const char*){}
 void setHandshakeTimeout(int n){handshakeBudget.push_back(unsigned(n));}void setTimeout(int n){assert(n==3);}
 bool portalConnect(const char* host,unsigned port,int timeout,int& rc,uint32_t& flags){rc=50;flags=0;assert(!strcmp(host,"example.invalid")&&port==443&&timeout==5000);
 ++attempts;if(handshakeRequired&&handshakeBudget.back()<handshakeRequired){t+=handshakeBudget.back()*1000;rc=-1;return false;}if(handshakeRequired)t+=handshakeRequired*1000;if(failConnectAt==attempts||failConnect){if(failConnect)--failConnect;rc=connectFailureRc;return false;}if(index_>=replies.size())return false;ix=index_++;readbuf=replies[ix];requests.emplace_back();return true;}
 int portalReadStep(uint8_t* d,size_t n){assert(n==1);if(ix==0&&off>40&&readWaits){--readWaits;return MBEDTLS_ERR_SSL_WANT_READ;}int c=read();if(c<0)return 0;*d=uint8_t(c);return 1;}
 void portalWait(int){delay(100);if(cancelOnWait)cancelNow=true;}
 int portalWriteStep(const uint8_t* d,size_t n){if(wantPtr){assert(d==wantPtr&&n==wantLen);}largestWrite=std::max(largestWrite,n);if(footerFault&&n>=4&&!memcmp(d,"\r\n--",4)&&requests[ix].find("POST /api/assets ")!=std::string::npos)return -90;if(ix==1){if(bodyWait&&requests[ix].find("filename=")!=std::string::npos&&(bodyWaits||bodyStall)){wantPtr=d;wantLen=n;if(bodyWaits)--bodyWaits;return MBEDTLS_ERR_SSL_WANT_WRITE;}if(permanentWant)return MBEDTLS_ERR_SSL_WANT_WRITE;if(waits){--waits;return MBEDTLS_ERR_SSL_WANT_READ;}if(writeFault&&requests[ix].size()>1000)return writeFault;if(partial)n=std::min(n,partial);}wantPtr=nullptr;wantLen=0;requests[ix].append(reinterpret_cast<const char*>(d),n);return n;}
};
enum class MediaPhase { Ready, Receiving, Connecting, Album, Upload, Associate };
struct Job{
 MediaPhase phase=MediaPhase::Ready;size_t uploaded=0;
 immichconfig::Config photos;
 size_t bytes=pixels.size();
 char digest[65]="0000000000000000000000000000000000000000000000000000000000000000",extension[5]="jpg";
 bool mayHaveUploaded=false,queueRun=false,localSync=false,foregroundHardFailure=false,retryRound=false,retryRenewAllowed=false,retryRenewed=false;localupload::Reason foregroundReason=localupload::Reason::None;uint32_t localEpoch=1798549000;localmem::SyncMeta syncMeta{};localmem::DeleteMeta deletion{};int slot=0;char path[48]="/mock",sha1Hex[41]="0000000000000000000000000000000000000000";
 const char* mediaResult=nullptr;
 File file;
 bool interrupted(){return cancelNow||(deadline&&t>=deadline);}
};
template<size_t N> bool copyField(char(&out)[N],const char* v){if(!v||strlen(v)>=N)return false;strcpy(out,v);return true;}
namespace immichsync{constexpr size_t kMaxAssets=128;}
std::string response(int status,std::string body){return "HTTP/1.1 "+std::to_string(status)+" Result\r\nContent-Type: application/json\r\n\r\n"+body;}
Job fixture(){Job j;strcpy(j.photos.baseUrl,"https://example.invalid");strcpy(j.photos.apiKey,key);strcpy(j.photos.album,immichconfig::kAlbum);return j;}
std::string record(int count=3){return std::string("{\"id\":\"")+album+"\",\"albumName\":\"Mateja CLK\",\"assetCount\":"+std::to_string(count)+"}";}
void reset(std::vector<std::string> r){assert(tlsLive==0&&originalOpen==0);replies=r;requests.clear();handshakeBudget.clear();handshakeRequired=0;connectFailureRc=0;index_=0;largestWrite=0;t=0;attempts=failConnect=failConnectAt=deadline=0;partial=writeFault=waits=readWaits=0;permanentWant=cancelNow=sdFail=footerFault=bodyWait=bodyStall=cancelOnWait=false;localmem::failState=-1;bodyWaits=0;wantPtr=nullptr;wantLen=0;}
'''
    checks=r'''
int main(){
 const std::string albumProof=std::string("{\"id\":\"")+album+"\",\"assetCount\":2}";
 const std::string removal=std::string("[{\"id\":\"")+asset+"\",\"success\":true}]";
 auto deletionJob=[](){Job j=fixture();strcpy(j.deletion.album,album);strcpy(j.deletion.asset,asset);return j;};
 reset({response(200,albumProof),response(200,removal)});auto del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Confirmed&&requests.size()==2);assert(requests[1].find(std::string("DELETE /api/albums/")+album+"/assets")!=std::string::npos&&requests[1].find(asset)!=std::string::npos&&requests[1].find("DELETE /api/assets")==std::string::npos);
 reset({response(403,"")});del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Denied&&requests.size()==1);
 reset({response(200,"{\"id\":\"partial")});del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Unknown&&requests.size()==1);
 reset({response(200,albumProof),response(403,"")});del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Denied&&requests.size()==2);
 reset({response(200,albumProof),response(200,"[]")});del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Unknown&&requests.size()==2);
 reset({response(200,albumProof),response(200,std::string("[{\"id\":\"")+album+"\",\"success\":true}]")});del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Unknown);
 reset({response(200,albumProof),response(200,std::string("[{\"id\":\"")+asset+"\",\"success\":false,\"error\":\"not_found\"}]")});del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Confirmed);
 reset({response(200,"{\"results\":[{\"id\":\"slot\",\"action\":\"accept\"}]}")});del=deletionJob();del.deletion.asset[0]=0;strcpy(del.deletion.sha1,"0000000000000000000000000000000000000000");assert(removeAlbumMember(del)==RemovalResult::Confirmed&&requests.size()==1&&requests[0].find("bulk-upload-check")!=std::string::npos);
 reset({response(200,std::string("{\"results\":[{\"id\":\"slot\",\"action\":\"reject\",\"reason\":\"duplicate\",\"isTrashed\":false,\"assetId\":\"")+asset+"\"}]}"),response(200,albumProof),response(200,removal)});del=deletionJob();del.deletion.asset[0]=0;strcpy(del.deletion.sha1,"0000000000000000000000000000000000000000");assert(removeAlbumMember(del)==RemovalResult::Confirmed&&requests.size()==3&&!strcmp(del.deletion.asset,asset));
 // Offline named-album intent cannot mutate until exact unique name is resolved and persisted.
 reset({});del=deletionJob();del.deletion.album[0]=0;assert(removeAlbumMember(del)==RemovalResult::Unknown&&requests.empty());
 reset({response(200,"["+record()+","+record()+"]")});del=deletionJob();del.deletion.album[0]=0;assert(removeAlbumMember(del)==RemovalResult::Denied&&requests.size()==1&&requests[0].find("DELETE")==std::string::npos);
 reset({response(200,"[]")});del=deletionJob();del.deletion.album[0]=0;assert(removeAlbumMember(del)==RemovalResult::Denied&&requests.size()==1);
 reset({response(200,std::string("{\"id\":\"")+asset+"\",\"assetCount\":2}")});del=deletionJob();assert(removeAlbumMember(del)==RemovalResult::Denied&&requests.size()==1);
 reset({response(401,"")});del=deletionJob();del.deletion.album[0]=0;assert(removeAlbumMember(del)==RemovalResult::Denied&&requests.size()==1);
 reset({response(200,"["+record()+"]"),response(403,"")});del=deletionJob();del.deletion.album[0]=0;del.deletion.asset[0]=0;strcpy(del.deletion.sha1,"0000000000000000000000000000000000000000");assert(removeAlbumMember(del)==RemovalResult::Denied&&requests.size()==2);
 reset({response(200,"["+record(0)+"]"),response(200,albumProof),response(200,removal)});del=deletionJob();del.deletion.album[0]=0;assert(removeAlbumMember(del)==RemovalResult::Confirmed&&requests.size()==3&&!strcmp(del.deletion.album,album));
 // Existing legacy state 4: read-only exact membership proof or review, never PUT/asset POST.
 const std::string legacyDuplicate=std::string("{\"results\":[{\"id\":\"slot\",\"action\":\"reject\",\"reason\":\"duplicate\",\"isTrashed\":false,\"assetId\":\"")+asset+"\"}]}";
 const std::string positive=std::string("{\"id\":\"")+album+"\",\"assetCount\":1,\"assets\":[{\"id\":\""+asset+"\"}]}";
 reset({response(200,"["+record()+"]"),response(200,legacyDuplicate),response(200,positive)});
 Job legacy=fixture();legacy.localSync=true;legacy.retryRound=true;legacy.syncMeta.state=4;legacy.syncMeta.attempts=5;
 assert(photoUpload(legacy)&&legacy.syncMeta.state==3&&!legacy.mayHaveUploaded&&requests.size()==3&&requests[2].find("GET /api/albums/")!=std::string::npos);
 reset({response(200,"["+record()+"]"),response(200,"{\"results\":[{\"id\":\"slot\",\"action\":\"accept\"}]}")});
 legacy=fixture();legacy.localSync=true;legacy.retryRound=true;legacy.syncMeta.state=4;legacy.syncMeta.attempts=5;
 assert(!photoUpload(legacy)&&legacy.foregroundHardFailure&&!legacy.mayHaveUploaded&&requests.size()==2);
 reset({response(200,"["+record()+"]"),response(200,legacyDuplicate),response(200,"{\"id\":\"partial")});
 legacy=fixture();legacy.localSync=true;legacy.retryRound=true;legacy.syncMeta.state=4;legacy.syncMeta.attempts=5;
 assert(!photoUpload(legacy)&&legacy.foregroundHardFailure&&!legacy.mayHaveUploaded&&requests.size()==3);
 assert(portalPeerVerified(50,50,0));
 assert(!portalPeerVerified(0,0,0));assert(!portalPeerVerified(0,50,0));
 assert(!portalPeerVerified(-9984,50,8));assert(!portalPeerVerified(50,50,8));
 assert(!portalPeerVerified(50,51,0));assert(!portalPeerVerified(50,50,UINT32_MAX));
 const std::string returned=std::string("{\"id\":\"")+asset+"\",\"status\":\"created\"}";
 const std::string duplicate=std::string("{\"id\":\"")+asset+"\",\"status\":\"duplicate\"}";
 const std::string added=std::string("[{\"id\":\"")+asset+"\",\"success\":true}]";
 const std::string already=std::string("[{\"id\":\"")+asset+"\",\"success\":false,\"error\":\"duplicate\"}]";
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});
 Job j=fixture();assert(photoUpload(j));assert(index_==3);assert(!strcmp(j.photos.albumId,album));
 assert(requests[1].find(pixels)!=std::string::npos);assert(requests[1].find("POST /api/assets")!=std::string::npos);
 assert(requests[2].find(std::string("PUT /api/albums/")+album+"/assets")!=std::string::npos);
 assert(requests[2].find(asset)!=std::string::npos);assert(j.uploaded==pixels.size()&&j.phase==MediaPhase::Associate);
 for(auto& r:requests)assert(r.find("x-api-key: mock-key-only")!=std::string::npos);
 reset({response(200,"["+record()+"]"),response(200,duplicate),response(200,already)});
 j=fixture();assert(photoUpload(j));
 reset({response(200,"["+record()+","+record()+"]")});j=fixture();assert(!photoUpload(j)&&index_==1&&!j.mayHaveUploaded);
 reset({response(200,"["+record(128)+"]")});j=fixture();assert(!photoUpload(j)&&index_==1);
 reset({response(403,"")});j=fixture();assert(!photoUpload(j)&&j.foregroundHardFailure&&!j.mayHaveUploaded&&strstr(j.mediaResult,"zavrnil"));
 reset({});j=fixture();assert(!photoUpload(j)&&!j.mayHaveUploaded&&strstr(j.mediaResult,"HTTPS"));
 reset({response(200,"["+record()+"]")});j=fixture();assert(!photoUpload(j)&&!j.mayHaveUploaded&&strstr(j.mediaResult,"HTTPS"));
 auto longHeader=response(200,"["+record()+"]");longHeader.insert(longHeader.find("\r\n")+2,"X-Test: "+std::string(700,'A')+"\r\n");
 reset({longHeader,response(201,returned),response(200,added)});j=fixture();assert(photoUpload(j));
 reset({response(200,"["+record()+"]"),response(500,"")});j=fixture();assert(!photoUpload(j)&&!j.foregroundHardFailure&&j.mayHaveUploaded&&index_==2);
 reset({response(200,"["+record()+"]"),response(413,"")});j=fixture();assert(!photoUpload(j)&&j.foregroundHardFailure&&j.mayHaveUploaded&&index_==2);
 reset({response(200,"["+record()+"]"),response(201,returned),response(403,"")});
 j=fixture();assert(!photoUpload(j)&&j.foregroundHardFailure&&j.mayHaveUploaded&&index_==3);
 reset({response(200,record()),response(201,returned),response(200,added)});
 j=fixture();strcpy(j.photos.albumId,album);assert(photoUpload(j)&&requests[0].find(std::string("/api/albums/")+album)!=std::string::npos);
 // Handshake-before-POST may safely retry with a fresh context. No POST duplication.
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();failConnectAt=2;
 assert(photoUpload(j)&&attempts==4&&requests.size()==3);
 // Partial writes and repeated WANT retry the same bytes rather than resending the HTTP request.
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();partial=7;waits=10;
 assert(photoUpload(j)&&requests[1].find(pixels)!=std::string::npos&&requests[1].find("POST /api/assets",1)==std::string::npos);
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();permanentWant=true;
 assert(!photoUpload(j)&&j.mayHaveUploaded&&requests.size()==2&&t>=12000&&t<13000);
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();sdFail=true;
 assert(!photoUpload(j)&&j.mayHaveUploaded&&requests.size()==2);
 pixels.assign(6821,'Q');reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();writeFault=-90;
 assert(!photoUpload(j)&&j.mayHaveUploaded&&requests.size()==2&&j.uploaded<pixels.size());
 // Delayed album body (~4.8 s: beyond the old 3 s timeout) stays live.
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();readWaits=800;
 assert(photoUpload(j)&&attempts==3&&t>3000);
 // Truncated JSON followed by a clean fresh GET: exactly one mutation.
 reset({response(200,"[{\"id\": "),response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();
 assert(photoUpload(j)&&requests.size()==4&&requests[0].find("GET /api/albums")!=std::string::npos&&requests[1].find("GET /api/albums")!=std::string::npos&&requests[2].find("POST /api/assets")!=std::string::npos);
 // First GET stalls >12 s; second GET succeeds. Two attempts only.
 reset({response(200,"["+record()+"]"),response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();readWaits=3000;
 assert(photoUpload(j)&&requests.size()==4&&t>12000);
 reset({response(200,"[{"),response(200,"[{")});j=fixture();assert(!photoUpload(j)&&requests.size()==2&&!j.mayHaveUploaded);
 // A malformed complete semantic response and full album must not retry.
 reset({response(200,"[]"),response(200,"["+record()+"]")});j=fixture();assert(!photoUpload(j)&&j.foregroundHardFailure&&requests.size()==1&&!j.mayHaveUploaded);
 reset({response(200,"["+record(128)+"]"),response(200,"["+record()+"]")});j=fixture();assert(!photoUpload(j)&&j.foregroundHardFailure&&requests.size()==1&&!j.mayHaveUploaded);
 // A lost response after POST is never retried, even when body is incomplete.
 reset({response(200,"["+record()+"]"),response(201,"{"),response(201,returned)});j=fixture();assert(!photoUpload(j)&&requests.size()==2&&j.mayHaveUploaded);
 // 20 seconds of WANT_WRITE during the image body: same pointer/length
 // on every retry; recovery is continuation, never a repeated HTTP POST.
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();bodyWait=true;bodyWaits=190;
 assert(photoUpload(j)&&t>19000&&requests.size()==3&&requests[1].find(pixels)!=std::string::npos);
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();bodyWait=bodyStall=true;
 assert(!photoUpload(j)&&j.mayHaveUploaded&&requests.size()==2&&t>=30000&&t<32000);
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();bodyWait=bodyStall=cancelOnWait=true;
 assert(!photoUpload(j)&&j.mayHaveUploaded&&requests.size()==2&&t<3000);
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();bodyWait=bodyStall=true;deadline=5000;
 assert(!photoUpload(j)&&j.mayHaveUploaded&&requests.size()==2&&t>=5000&&t<5200);
 // Read-only checksum gating: clean accept permits exactly one POST, duplicate skips it.
 const std::string accept="{\"results\":[{\"id\":\"slot\",\"action\":\"accept\"}]}";
 const std::string found=std::string("{\"results\":[{\"id\":\"slot\",\"action\":\"reject\",\"reason\":\"duplicate\",\"isTrashed\":false,\"assetId\":\"")+asset+"\"}]}";
 queueManifest={};queueManifest.items[0].state=photoqueue::State::Queued;
 reset({response(200,"["+record()+"]"),response(200,accept),response(201,returned),response(200,added)});j=fixture();j.queueRun=true;
 assert(photoUpload(j)&&requests.size()==4&&requests[1].find("bulk-upload-check")!=std::string::npos&&requests[2].find("POST /api/assets ")!=std::string::npos&&queueManifest.items[0].state==photoqueue::State::Done&&queueManifest.items[0].attempts==1);
 queueManifest.items[0].state=photoqueue::State::Uncertain;reset({response(200,"["+record()+"]"),response(200,found),response(200,already)});j=fixture();j.queueRun=true;
 assert(photoUpload(j)&&requests.size()==3&&requests[2].find("PUT /api/albums/")!=std::string::npos);
 // Exact removed asset cannot be re-associated by a stale upload job.
 queueManifest.items[0].state=photoqueue::State::Uncertain;reset({response(200,"["+record()+"]"),response(200,found)});j=fixture();j.queueRun=true;localmem::hiddenAsset=true;assert(!photoUpload(j)&&requests.size()==2&&queueManifest.items[0].state==photoqueue::State::Blocked);localmem::hiddenAsset=false;
 queueManifest.items[0].state=photoqueue::State::Uncertain;reset({response(200,"["+record()+"]"),response(403,"")});j=fixture();j.queueRun=true;
 assert(!photoUpload(j)&&requests.size()==2&&!j.mayHaveUploaded&&queueManifest.items[0].state==photoqueue::State::Uncertain);
 auto trashed=found;trashed.replace(trashed.find("false"),5,"true");reset({response(200,"["+record()+"]"),response(200,trashed)});j=fixture();j.queueRun=true;
 assert(!photoUpload(j)&&requests.size()==2&&queueManifest.items[0].state==photoqueue::State::Blocked);
 queueManifest.items[0].state=photoqueue::State::Uncertain;queueManifest.items[0].attempts=photoqueue::kAttempts;reset({response(200,"["+record()+"]"),response(200,accept)});j=fixture();j.queueRun=true;
 assert(!photoUpload(j)&&requests.size()==2&&!j.mayHaveUploaded);
 // Local background copy uses the same checksum gate, durable intent and
 // confirmed association, but never removes the original or display frame.
 reset({response(200,"["+record()+"]"),response(200,accept),response(201,returned),response(200,added)});j=fixture();j.localSync=true;removed=false;
 assert(photoUpload(j)&&j.syncMeta.state==3&&j.syncMeta.attempts==1&&!removed);
 assert(handshakeBudget.size()==4&&std::all_of(handshakeBudget.begin(),handshakeBudget.end(),[](unsigned n){return n==15;}));
 // Full body 100% is not confirmation: fail after body but before multipart footer/HTTP response.
 reset({response(200,"["+record()+"]"),response(200,accept),response(201,returned),response(200,added)});j=fixture();j.localSync=true;footerFault=true;
 assert(!photoUpload(j)&&j.uploaded==j.bytes&&j.syncMeta.state==1&&j.syncMeta.attempts==1&&requests.size()==3&&!removed);
 auto uncertain=j.syncMeta;reset({response(200,"["+record()+"]"),response(200,found),response(200,already)});j=fixture();j.localSync=true;j.syncMeta=uncertain;
 assert(photoUpload(j)&&j.syncMeta.state==3&&requests.size()==3&&requests[2].find("PUT /api/albums/")!=std::string::npos);
 reset({response(200,"["+record()+"]"),response(200,accept),response(201,"{" )});j=fixture();j.localSync=true;
 assert(!photoUpload(j)&&j.uploaded==j.bytes&&j.syncMeta.state==1&&requests.size()==3);
 uncertain=j.syncMeta;reset({response(200,"["+record()+"]"),response(200,accept),response(201,returned),response(200,added)});j=fixture();j.localSync=true;j.syncMeta=uncertain;
 assert(photoUpload(j)&&j.syncMeta.attempts==2&&requests[1].find("bulk-upload-check")!=std::string::npos&&requests[2].find("POST /api/assets ")!=std::string::npos);
 reset({response(200,"["+record()+"]"),response(200,accept),response(201,returned),response(200,"[")});j=fixture();j.localSync=true;
 assert(!photoUpload(j)&&j.uploaded==j.bytes&&j.syncMeta.state==2&&requests.size()==4);
 auto confirmed=j.syncMeta;reset({response(200,"["+record()+"]"),response(200,found),response(200,already)});j=fixture();j.localSync=true;j.syncMeta=confirmed;
 assert(photoUpload(j)&&j.syncMeta.state==3&&requests.size()==3&&requests[2].find("PUT /api/albums/")!=std::string::npos);
 reset({response(200,"["+record()+"]"),response(200,accept)});j=fixture();j.localSync=true;j.syncMeta=confirmed;
 assert(!photoUpload(j)&&j.syncMeta.state==4&&j.foregroundHardFailure&&requests.size()==2&&!j.mayHaveUploaded);
 reset({response(200,"["+record()+"]"),response(200,accept),response(201,returned),response(200,added)});j=fixture();j.localSync=true;localmem::failState=3;
 assert(!photoUpload(j)&&j.uploaded==j.bytes&&j.syncMeta.state==2&&j.foregroundHardFailure&&requests.size()==4&&!removed);
 // The measured 11.145 s handshake fits idle-priority 15 s, but interactive
 // portal remains bounded to 8 s. Neither failed CONNECT can emit HTTP.
 reset({response(200,"["+record()+"]"),response(200,accept),response(201,returned),response(200,added)});j=fixture();j.localSync=true;handshakeRequired=12;
 assert(photoUpload(j)&&j.syncMeta.state==3&&handshakeBudget.size()==4&&t>=48000);
 reset({response(200,"["+record()+"]")});j=fixture();handshakeRequired=12;
 assert(!photoUpload(j)&&attempts==2&&requests.empty()&&handshakeBudget.size()==2&&handshakeBudget[0]==8&&handshakeBudget[1]==8);
 reset({response(200,"["+record()+"]")});j=fixture();j.localSync=true;handshakeRequired=16;
 assert(!photoUpload(j)&&attempts==2&&requests.empty()&&j.syncMeta.attempts==0&&handshakeBudget[0]==15&&handshakeBudget[1]==15);
 reset({response(200,"["+record()+"]")});j=fixture();j.localSync=true;handshakeRequired=12;deadline=10000;
 assert(!photoUpload(j)&&attempts==1&&requests.size()==1&&requests[0].empty()&&j.syncMeta.attempts==0);
 reset({response(200,"["+record()+"]"),response(200,found),response(200,already)});j=fixture();j.localSync=true;j.syncMeta.state=1;removed=false;
 assert(photoUpload(j)&&requests.size()==3&&j.syncMeta.state==3&&!removed);
 reset({response(200,"["+record()+"]"),response(403,"")});j=fixture();j.localSync=true;j.syncMeta.state=1;removed=false;
 assert(!photoUpload(j)&&j.foregroundHardFailure&&requests.size()==2&&!j.mayHaveUploaded&&!removed);
 // A known TLS allocation error has an exact diagnosis; generic failure does not.
 reset({response(200,"["+record()+"]")});j=fixture();j.localSync=true;failConnect=2;connectFailureRc=MBEDTLS_ERR_SSL_ALLOC_FAILED;
 assert(!photoUpload(j)&&j.foregroundReason==localupload::Reason::Memory&&requests.empty()&&!j.mayHaveUploaded);
 reset({response(200,"["+record()+"]")});j=fixture();j.localSync=true;failConnect=2;connectFailureRc=-1;
 assert(!photoUpload(j)&&j.foregroundReason==localupload::Reason::None&&requests.empty()&&!j.mayHaveUploaded);
 // A full-size 12 MiB synthetic original traverses the actual worker in 1.2 KiB or smaller writes. The image stream itself is 1 KiB.
 pixels.assign(12U*1024U*1024U,'x');pixels[12345]='\0';
 reset({response(200,"["+record()+"]"),response(201,returned),response(200,added)});j=fixture();
 assert(photoUpload(j)&&j.uploaded==pixels.size()&&largestWrite<=1200&&requests[1].find(pixels)!=std::string::npos);
 // Check multipart length across the split header/body/footer, exact bytes and one POST.
 const auto& postRequest=requests[1];const auto payload=postRequest.find("\r\n\r\n");const auto len=postRequest.find("Content-Length: ");
 assert(payload!=std::string::npos&&len!=std::string::npos);assert(std::stoul(postRequest.substr(len+16))==postRequest.size()-payload-4);
 assert(postRequest.find(pixels)==postRequest.rfind(pixels));
}
'''
    unit=tmp_path/'media.cpp'
    unit.write_text(header+body+worker+checks)
    json_header=ROOT/'.pio/libdeps/cyd_tiny_wav_development/ArduinoJson/src'
    if not json_header.exists():
        raise AssertionError("ArduinoJson development dependencies required")
    subprocess.run(['g++','-std=c++17','-I',str(json_header),'-I',str(ROOT/'include'),str(unit),str(ROOT/'src/ImmichConfig.cpp'),'-o',str(tmp_path/'media')],check=True)
    subprocess.run([str(tmp_path/'media')],check=True)

def test_media_staging_and_wav_publication(tmp_path):
    src=(ROOT/'src/PortalServices.cpp').read_text()
    methods=src[src.index('bool PortalServices::mediaStart('):src.index('bool PortalServices::busy()')]
    unit=tmp_path/'stage.cpp'
    unit.write_text(r'''
#include <cassert>
#include <memory>
#include <new>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <map>
#include <algorithm>
#include <fstream>
#include <iterator>
#include "OriginalImageValidation.h"
#include "PortalServices.h"
#include "SoundLogic.h"
#include "PhotoQueue.h"
#include "LocalMemoryStore.h"
#include "NtfyTimeouts.h"
#include "ImmichConfig.h"
namespace localmem {bool stageOriginal(uint32_t,const char*,const char*,const char*,int,unsigned& slot,bool& frame){slot=0;frame=true;return true;}bool stageFrame(unsigned,uint32_t){return true;}}
struct TimeService{struct Snapshot{int year=2026,month=11,day=28;bool valid=true;} now;const Snapshot& snapshot(){return now;}} clockTime;TimeService* timeService=&clockTime;
photoqueue::Manifest queueManifest{},queueScratch{};bool queueValid=true,publishOk=true,queueOrphan=false;
void queuePath(unsigned i,char (&p)[48]){snprintf(p,sizeof(p),"/mock/slot-%u",i);}
void digestHex(const uint8_t* src,size_t n,char* out){for(size_t i=0;i<n;++i)snprintf(out+i*2,3,"%02x",src[i]);}
void destinationDigest(const immichconfig::Config&,char (&o)[65]){memset(o,'0',64);o[64]=0;}
bool saveQueue(photoqueue::Manifest& next){if(!publishOk)return false;queueManifest=next;return true;}
constexpr char stagePath[]="/clock/.portal-media.part";
std::map<std::string,std::string> files;
bool permit=true,shortWrite=false,renameOK=true;
bool mediaSafe(){return permit;}
struct File{
 std::string path;size_t off=0;bool valid=false;
 explicit operator bool()const{return valid;}
 size_t size(){return files[path].size();}
 size_t read(uint8_t* d,size_t n){auto& v=files[path];n=std::min(n,v.size()-off);memcpy(d,v.data()+off,n);off+=n;return n;}
 size_t write(const uint8_t* p,size_t n){if(shortWrite)return 0;files[path].append(reinterpret_cast<const char*>(p),n);return n;}
 void close(){valid=false;}void seek(size_t at){off=at;}
};
constexpr int FILE_READ=0,FILE_WRITE=1;
struct SDT{
 bool remove(const char* p){return files.erase(p);}
 File open(const char* p,int mode){if(mode==FILE_WRITE)files[p]="";return {p,0,files.count(p)!=0};}
 bool exists(const char* p){return files.count(p);}
 bool rename(const char* a,const char* b){if(!renameOK||!exists(a)||exists(b))return false;files[b]=files[a];files.erase(a);return true;}
} SD;
struct SdArbiter{struct Guard{Guard(unsigned){}explicit operator bool(){return true;}};};
struct PortalWifi{int renewed=0,reset=0;void renew(){renewed++;}void resetAttempts(){reset++;}};
using mbedtls_sha256_context=int;
int mbedtls_sha1_starts_ret(int*){return 0;}int mbedtls_sha1_update_ret(int*,const uint8_t*,size_t){return 0;}int mbedtls_sha1_finish_ret(int*,uint8_t* out){memset(out,0,20);return 0;}
int mbedtls_sha256_starts_ret(int*,int){return 0;}
int mbedtls_sha256_update_ret(int*,const uint8_t*,size_t){return 0;}
int mbedtls_sha256_finish_ret(int*,uint8_t* out){memset(out,0,32);return 0;}
uint32_t millis(){return 100;}
enum class MediaPhase { Ready, Receiving, Connecting, Album, Upload, Associate };
struct Job{
 MediaPhase phase=MediaPhase::Ready;uint32_t stagedAt=0;
 bool media=true,received=false,receiving=false,cancel=false,launched=false,wav=false;const char* cancelReason=nullptr;
 size_t bytes=46,written=0;File file;originalimage::Validator originalCheck;int sha,sha1;bool queueStage=false,preserveStage=false,localOriginal=false,localFrame=false;int slot=-1;char path[48]="/clock/.portal-media.part";immichconfig::Config photos;char sha1Hex[41]{};
 char digest[65]{},slug[19]="test",extension[5]="wav";
 ~Job(){if(!preserveStage)SD.remove(stagePath);}
};
Job* pending;
struct AlarmAudio{unsigned saved=0,paused=0;void pauseSoundIndex(){++paused;}void noteSavedSound(const char* id,const char* version){assert(!strcmp(id,"own_test_00000000")&&!strcmp(version,"1.0.0"));++saved;}} audioFixture;AlarmAudio* audio=&audioFixture;
PortalServices::~PortalServices(){delete pending;pending=nullptr;}
const char* PortalServices::describe(const PortalWifi&){return result_;}
''' +methods+r'''
static const uint8_t good[]={
 'R','I','F','F',38,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,
 1,0,1,0,0x22,0x56,0,0,0x44,0xac,0,0,2,0,16,0,'d','a','t','a',2,0,0,0,0,0};
void newJob(){delete pending;pending=new Job;pending->wav=true;shortWrite=false;renameOK=true;}
int main(int argc,char** argv){assert(argc==2);
 PortalServices s;PortalWifi wifi;newJob();
 assert(!s.mediaStart(45));permit=false;assert(!s.mediaStart(46));permit=true;
 assert(s.mediaStart(46));assert(s.mediaWrite(good,20));assert(s.mediaWrite(good+20,26));
 s.mediaFinish(wifi);assert(!pending);assert(!SD.exists(stagePath));assert(audioFixture.saved==1&&audioFixture.paused==1);
 const char* path="/clock/audio/own_test_00000000-1.0.0.wav";
 assert(SD.exists(path)&&files[path]==std::string(reinterpret_cast<const char*>(good),46));
 assert(strstr(s.describe(wifi),"shranjena"));
 newJob();assert(s.mediaStart(46));assert(s.mediaWrite(good,46));s.mediaFinish(wifi);
 assert(!pending&&strstr(s.describe(wifi),"ni bila")&&files[path].size()==46);
 uint8_t bad[46];memcpy(bad,good,46);bad[20]=2;newJob();assert(s.mediaStart(46));assert(s.mediaWrite(bad,46));
 s.mediaFinish(wifi);assert(!pending&&strstr(s.describe(wifi),"poškodovana"));
 newJob();assert(s.mediaStart(46));assert(s.mediaWrite(good,5));s.mediaFinish(wifi);assert(pending&&pending->cancel);
 newJob();assert(s.mediaStart(46));shortWrite=true;assert(!s.mediaWrite(good,46));s.mediaAbort();assert(pending->cancel);
 newJob();strcpy(pending->slug,"new");assert(s.mediaStart(46));assert(s.mediaWrite(good,46));renameOK=false;
 s.mediaFinish(wifi);assert(!pending&&!SD.exists(stagePath)&&!SD.exists("/clock/audio/own_new_00000000-1.0.0.wav"));
 // Actual staging intent and publication: validated original remains in
 // a fixed slot; failure before confirmation preserves the staged copy.
 std::ifstream in(argv[1],std::ios::binary);std::string jpg((std::istreambuf_iterator<char>(in)),{});assert(jpg.size()>46);
 newJob();pending->wav=false;pending->queueStage=true;strcpy(pending->extension,"jpg");pending->bytes=jpg.size();assert(s.mediaStart(jpg.size())&&s.mediaWrite(reinterpret_cast<const uint8_t*>(jpg.data()),jpg.size()));
 s.mediaFinish(wifi);assert(!pending&&queueManifest.items[0].state==photoqueue::State::Queued&&SD.exists("/mock/slot-0")&&files["/mock/slot-0"]==jpg);
 newJob();pending->wav=false;pending->queueStage=true;strcpy(pending->extension,"jpg");pending->bytes=jpg.size();assert(s.mediaStart(jpg.size())&&s.mediaWrite(reinterpret_cast<const uint8_t*>(jpg.data()),jpg.size()));publishOk=false;
 s.mediaFinish(wifi);assert(!pending&&!queueValid&&SD.exists(stagePath));
 char name[32];assert(soundlogic::ownDisplayName("own_my_song_12345678",name,sizeof(name))&&!strcmp(name,"My song"));
 assert(soundlogic::ownDisplayName("own_old_tune_1234abcd",name,sizeof(name))&&!strcmp(name,"Old tune"));
 assert(soundlogic::ownDisplayName("own___u7as_za_7aj_12345678",name,sizeof(name))&&!strcmp(name,u8"Čas za čaj"));
 assert(soundlogic::ownDisplayName("own___u7_8_9_07080900_12345678",name,sizeof(name))&&!strcmp(name,u8"Č š ž 7890"));
 assert(!soundlogic::ownDisplayName("own___u0_12345678",name,sizeof(name)));
 char exactPath[96];assert(soundlogic::path("own_old_tune_1234abcd","1.0.0",exactPath,sizeof(exactPath))&&!strcmp(exactPath,"/clock/audio/own_old_tune_1234abcd-1.0.0.wav"));
 assert(!soundlogic::ownDisplayName("morning_dew",name,sizeof(name)));
}
''')
    subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(unit),str(ROOT/'src/OtaLogic.cpp'),'-o',str(tmp_path/'stage')],check=True)
    from PIL import Image
    motion=tmp_path/'motion.jpg';Image.new('RGB',(320,240),(71,100,140)).save(motion,'JPEG');motion.write_bytes(motion.read_bytes()+b'\x00\x00\x00\x10ftypmp42\x00\x00\x00\x00')
    subprocess.run([str(tmp_path/'stage'),str(motion)],check=True)

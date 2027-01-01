#include "PortalServices.h"
#include "DiagnosticLog.h"
#include "AnniversaryState.h"
#include "OtaService.h"
#include "RtcLinkService.h"
#include "HomeLogic.h"
#include <SD.h>
#include "SdArbiter.h"
#include "AlarmService.h"
#include "AlarmAudio.h"
#include "BrightnessService.h"
#include <mbedtls/sha256.h>
#include <mbedtls/sha1.h>
#include "PhotoQueue.h"
#include "LocalMemoryStore.h"
#include "OriginalImageValidation.h"
#include "PhotoService.h"
#include "NetworkLease.h"
#include "DeviceStore.h"
#include "ImmichSyncService.h"
#include "ImmichDestination.h"
#include "OwnedSecureClient.h"
#include "PortalWifi.h"
#include "NtfyClient.h"
#include "NtfyConfig.h"
#include "NtfyTimeouts.h"
#include "ntfy_ca_cert.h"
#include <ArduinoJson.h>
#include <atomic>
#include <memory>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

namespace {
extern const uint8_t roots[] asm("_binary_certs_x509_crt_bundle_bin_start");
ImmichSyncService* syncService;
NtfyClient* notificationsClient;
ntfyconfig::Config* notificationsConfig;
AnniversaryState* anniversaryData;
TimeService* timeService;
OtaService* ota;
RtcLinkService* rtc;
// Existing C3 observation only: batteryMv() returns zero when stale/disconnected.
void describeBattery(JsonDocument& doc) {
  const uint16_t mv=rtc?rtc->batteryMv():0;
  const int percent=home::batteryPercentFromMv(mv);
  doc["batteryPercent"]=percent;
  doc["batteryMv"]=percent>=0?mv:0;
}
AlarmService* alarmSettingsService;
AlarmAudio* audio;
BrightnessService* brightness;
int (*minutesUntilAlarm)()=nullptr;
bool mediaSafe(){return minutesUntilAlarm&&minutesUntilAlarm()>15;}
constexpr char stagePath[]="/clock/.portal-media.part";
constexpr const char* queueCopies[]={"/clock/.memory-queue-a","/clock/.memory-queue-b"};
photoqueue::Manifest queueManifest{};
int queueCopy=-1;
bool queueValid=false,queueOrphan=false;
void queuePath(unsigned i,char (&path)[48]){snprintf(path,sizeof(path),"/clock/.memory-slot-%u",i);}
bool readQueueCopy(unsigned i,photoqueue::Manifest& out){File f=SD.open(queueCopies[i],FILE_READ);return f&&f.size()==sizeof(out)&&f.read(reinterpret_cast<uint8_t*>(&out),sizeof(out))==sizeof(out)&&photoqueue::valid(out);}
bool loadQueue(){
  SdArbiter::Guard guard(30);if(!guard)return false;
  photoqueue::Manifest a{},b{};bool av=readQueueCopy(0,a),bv=readQueueCopy(1,b);queueCopy=photoqueue::newest(a,av,b,bv);
  if(queueCopy<0){if(SD.exists(queueCopies[0])||SD.exists(queueCopies[1]))return false;queueManifest={};return true;}
  queueManifest=queueCopy==0?a:b;return true;
}
bool saveQueue(photoqueue::Manifest& next){
  SdArbiter::Guard guard(30);if(!guard||!queueValid||queueManifest.generation==UINT32_MAX){queueValid=false;return false;}
  // Readback scratch is needed only for a legacy queue write, not local sync.
  std::unique_ptr<photoqueue::Manifest> verify(new(std::nothrow) photoqueue::Manifest{});
  if(!verify)return false;
  photoqueue::seal(next,queueManifest.generation+1);if(!photoqueue::valid(next)){queueValid=false;return false;}
  const unsigned target=queueCopy==0?1:0;SD.remove(queueCopies[target]);File f=SD.open(queueCopies[target],FILE_WRITE);if(!f){queueValid=false;return false;}
  const bool written=f.write(reinterpret_cast<const uint8_t*>(&next),sizeof(next))==sizeof(next);f.flush();f.close();
  if(!written||!readQueueCopy(target,*verify)||memcmp(&next,verify.get(),sizeof(next))){queueValid=false;return false;}
  queueManifest=next;queueCopy=target;return true;
}
bool recoverQueue(){
  // Called only at portal entry, before a fresh job, under the SD arbiter.
  for(unsigned i=0;i<photoqueue::kSlots;i++)if(queueManifest.items[i].state==photoqueue::State::Staging){
    SdArbiter::Guard guard(30);if(!guard)return false;
    char path[48];queuePath(i,path);if(!SD.exists(path)&&SD.exists(stagePath))SD.rename(stagePath,path);
    File file=SD.open(path,FILE_READ);const bool complete=file&&file.size()==queueManifest.items[i].bytes;if(file)file.close();
    std::unique_ptr<photoqueue::Manifest> next(new(std::nothrow) photoqueue::Manifest(queueManifest));if(!next)return false;next->items[i].state=complete?photoqueue::State::Queued:photoqueue::State::Blocked;
    if(!saveQueue(*next))return false;
  }
  return true;
}
void digestHex(const uint8_t* src,size_t n,char* out){for(size_t i=0;i<n;++i)snprintf(out+i*2,3,"%02x",src[i]);}
void destinationDigest(const immichconfig::Config& c,char (&out)[65]){immichdestination::digest(c,out);}
bool number(const char* x,unsigned min,unsigned max,unsigned& n){
  if(!x||!*x)return false;
  n=0;for(;*x;++x){if(*x<'0'||*x>'9'||n>max/10||(n==max/10&&unsigned(*x-'0')>max%10))return false;n=n*10+(*x-'0');}
  return n>=min;
}
bool sdMounted;
uint64_t totalBytes, freeBytes;
const char* priorNtfy;
constexpr size_t pageBytes = 2048;
constexpr unsigned pageSize = 6;
constexpr char invalid[] = "Preveri vnesene podatke.";
constexpr char failed[] = "Preizkus ni uspel. Preveri strežnik, dostop in uro.";
constexpr char storageError[] = "Shranjevanje ni uspelo. Prejšnje nastavitve ostajajo.";
constexpr char saved[] = "Nastavitve so shranjene.";

template<size_t N> bool copyField(char (&out)[N], const char* value) {
  if (!value || strlen(value) >= N) return false;
  strcpy(out, value);
  return true;
}

// Only loopTask touches NVS and the live services. A temporary worker owns
// its own credentials, client and result until it publishes done.
enum class MediaPhase : uint8_t { Ready, Receiving, Connecting, Album, Upload, Associate };

struct Job {
  std::atomic<bool> cancel{false}, done{false};
  bool launched = false, success = false, list = false, save = false;
  uint32_t started = millis(), networkStart = 0;
  unsigned page = 0;
  bool media=false,wav=false,receiving=false,received=false,mayHaveUploaded=false;
  size_t bytes=0,written=0;
  uint32_t stagedAt=0;
  std::atomic<MediaPhase> phase{MediaPhase::Ready};
  std::atomic<size_t> uploaded{0};
  char extension[5]{}, digest[65]{}, slug[19]{}, sha1Hex[41]{}, path[48]{};
  bool queueStage=false,queueRun=false,preserveStage=false,localOriginal=false,localFrame=false,localSync=false;localmem::RemoteVerify localVerify=localmem::RemoteVerify::Ok;bool localPersisted=false,foregroundHardFailure=false,retryRound=false,retryRenewAllowed=false,retryRenewed=false;int slot=-1;uint32_t localEpoch=0;localmem::SyncMeta syncMeta{};bool removeMemory=false;localmem::DeleteMeta deletion{};localupload::Reason foregroundReason=localupload::Reason::None;
  const char* mediaResult=nullptr;
  const char* cancelReason=nullptr;
  File file;
  originalimage::Validator originalCheck;
  mbedtls_sha256_context sha;mbedtls_sha1_context sha1;
  Job(){mbedtls_sha256_init(&sha);mbedtls_sha1_init(&sha1);strcpy(path,stagePath); }

  immichconfig::Config photos;
  std::unique_ptr<ntfyconfig::Config> ntfy;
  // Album-list result is allocated only for the explicit discovery operation.
  std::unique_ptr<char[]> albums;
  bool interrupted() const { return cancel || millis() - networkStart >= (media?150000:25000); }
  ~Job() {
    if(media){SdArbiter::Guard guard(30); if(guard){if(file)file.close(); if(!queueRun&&!localSync&&!preserveStage)SD.remove(path);}}
    mbedtls_sha256_free(&sha);mbedtls_sha1_free(&sha1);
    if (ntfy) mbedtls_platform_zeroize(ntfy.get(), sizeof(*ntfy));
    mbedtls_platform_zeroize(&photos, sizeof(photos));
  }
};
Job* pending;Job* background=nullptr;uint32_t backgroundNext=60000;
localupload::Batch uploadBatch;bool backgroundBatch=false,backgroundDeferred=false,backgroundLinkCancelled=false;

// Immich's album collection is an array, not a paginated endpoint. Decode
// one filtered object at a time and return only the selected window.
struct Body {
  Job& job;
  WiFiClient& input;
  size_t remaining;
  OwnedSecureClient* mediaInput=nullptr;
  size_t consumed=0;
  int readError=0;
  int lookahead=-1;
  // 0=none, 1=peer closed, 2=stalled, 3=fatal TLS, 4=cancelled, 5=limit.
  unsigned readFailure=0;
  Body(Job& j, WiFiClient& in, size_t limit, OwnedSecureClient* media=nullptr) : job(j),input(in),remaining(limit),mediaInput(media) {}
  int read() {
    if(lookahead>=0){const int c=lookahead;lookahead=-1;return c;}
    uint32_t start = millis();
    if(mediaInput){
      while(remaining&&!job.interrupted()){
        uint8_t byte=0;
        const int rc=mediaInput->portalReadStep(&byte,1);
        if(rc==1){--remaining;++consumed;readError=0;return byte;}
        readError=rc;
        if(rc==0||rc==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY){readFailure=1;return -1;}
        if(rc!=MBEDTLS_ERR_SSL_WANT_READ&&rc!=MBEDTLS_ERR_SSL_WANT_WRITE){readFailure=3;return -1;}
        if(millis()-start>=12000){readFailure=2;return -1;}
        delay(5);
      }
      readFailure=job.interrupted()?4:5;
      return -1;
    }
    while (remaining && !job.interrupted()) {
      int b = input.read();
      if (b >= 0) { --remaining; return b; }
      if (!input.connected() || millis()-start >= 3000) break;
      delay(2);
    }
    return -1;
  }
  size_t readBytes(char* dst, size_t count) {
    size_t i = 0;
    for (; i < count; ++i) {
      int c = read();
      if (c < 0) break;
      dst[i] = char(c);
    }
    return i;
  }
  int next() {
    int c;
    do { c = read(); } while (c >= 0 && c <= 32);
    return c;
  }
};

bool readAlbums(Job& job, Body& body) {
  StaticJsonDocument<160> filter;
  filter["id"] = true;
  filter["albumName"] = true;
  filter["assetCount"] = true;
  DynamicJsonDocument page(pageBytes);
  JsonArray rows = page.createNestedArray("rows");
  page["page"] = job.page;
  int sep = job.list ? body.next() : 0;
  if (job.list && sep != '[') return false;
  for (unsigned index = 0; index < 512; ++index) {
    StaticJsonDocument<768> entry;
    if (deserializeJson(entry, body, DeserializationOption::Filter(filter))) return false;
    const char* id = entry["id"] | "";
    const char* name = entry["albumName"] | "";
    int count = entry["assetCount"] | -1;
    if (!immichconfig::validAlbumId(id) || !*name) return false;
    if (!job.list) {
      if (strcmp(id, job.photos.albumId) || count < 2 || count > int(immichsync::kMaxAssets))
        return false;
      return copyField(job.photos.album, strlen(name) <= 96 ? name : id);
    }
    if (index >= job.page * pageSize) {
      JsonArray row = rows.createNestedArray();
      row.add(entry["id"]);
      if (strlen(name) <= 96) row.add(entry["albumName"]);
      else row.add(entry["id"]);
      row.add(count);
    }
    sep = body.next();
    if (sep != ',' && sep != ']') return false;
    if (sep == ']' || rows.size() == pageSize) {
      page["more"] = sep == ',';
      const size_t bytes=measureJson(page);if(page.overflowed()||bytes>=pageBytes)return false;
      std::unique_ptr<char[]> result(new(std::nothrow) char[bytes+1]);if(!result)return false;
      if(serializeJson(page,result.get(),bytes+1)!=bytes)return false;
      job.albums=std::move(result);return true;
    }
  }
  return false;
}

bool validate(Job& job) {
  OwnedSecureClient tls;
  if (job.ntfy) tls.setCACert(*job.ntfy->caCert ? job.ntfy->caCert : kMATEJA_NTFY_CA_CERT);
  else if (!job.photos.publicRoots) tls.setCACert(kMATEJA_NTFY_CA_CERT);
  else tls.setCACertBundle(roots);
  tls.setHandshakeTimeout(8);
  // The parsers accept HTTPS authorities only. Keep the hostname for SNI
  // and verification, and bound the whole header (including slow trickles).
  const char* authority = (job.ntfy ? job.ntfy->baseUrl : job.photos.baseUrl) + 8;
  char host[128], path[96];
  if (!copyField(host,authority)) return false;
  char* portText = strchr(host, ':');
  unsigned port = 443;
  if (portText) {
    *portText++ = 0;
    port = atoi(portText);
  }
  if (!*host || !port || port>65535 || job.interrupted() ||
      !tls.connect(host,port,5000) || job.interrupted()) return false;
  tls.setTimeout(3);
  if (job.ntfy) snprintf(path,sizeof(path),"/%s/auth",job.ntfy->inboxTopic);
  else if (job.list) strcpy(path,"/api/albums");
  else snprintf(path,sizeof(path),"/api/albums/%s?withoutAssets=true",job.photos.albumId);
  const char* key = job.ntfy ? job.ntfy->accessToken : job.photos.apiKey;
  const char* header = !job.ntfy ? "x-api-key: " : *key ? "Authorization: Bearer " : "";
  char request[640];
  int n = snprintf(request,sizeof(request),
      "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\nAccept: application/json\r\n%s%s%s\r\n",
      path, authority, header, key, *key ? "\r\n" : "");
  const bool sent = n>0 && size_t(n)<sizeof(request) &&
      tls.write(reinterpret_cast<uint8_t*>(request),n)==size_t(n);
  mbedtls_platform_zeroize(request,sizeof(request));
  if (!sent) return false;
  Body body{job, tls, 8192};
  char line[16]{};
  for (unsigned i=0;;++i) {
    unsigned length=0;
    int b;
    while ((b=body.read())!='\n') {
      if (b<=0) return false;
      if (b!='\r' && length<sizeof(line)-1) line[length++]=char(b);
    }
    line[length]=0;
    if (!i && (strncmp(line,"HTTP/1.",7) || length<12 ||
        strncmp(line+8," 200",4) || (line[12] && line[12]!=' '))) return false;
    if (!length) break;
  }
  body.remaining=512*1024;
  if (job.ntfy) {
    body.remaining = 1024;
    StaticJsonDocument<256> result;
    return !deserializeJson(result, body) && result["success"] == true;
  }
  return readAlbums(job, body);
}


bool mediaConnectAttempt(Job& job,OwnedSecureClient& tls){
#ifdef ARDUINO
  constexpr uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
  DIAG_PRINTF("[PORTAL_MEDIA] TLS before heap=%u largest=%u internal8=%u largest8=%u stack=%u priority=%u\n",ESP.getFreeHeap(),ESP.getMaxAllocHeap(),unsigned(heap_caps_get_free_size(caps)),unsigned(heap_caps_get_largest_free_block(caps)),unsigned(uxTaskGetStackHighWaterMark(nullptr)),unsigned(uxTaskPriorityGet(nullptr)));
#endif
#ifdef ARDUINO
  if(job.localSync&&!localmem::remoteAdmission(heap_caps_get_free_size(caps),heap_caps_get_largest_free_block(caps),uxTaskGetStackHighWaterMark(nullptr))){DIAG_PRINTLN("[LOCAL_SYNC] TLS admission deferred");job.foregroundReason=localupload::Reason::Memory;return false;}
#endif
  if(job.photos.publicRoots)tls.setCACertBundle(roots);else tls.setCACert(kMATEJA_NTFY_CA_CERT);
  // Local worker uses the same idle-priority scheduling as NTFY, where a
  // physical 11.145 s handshake required the qualified 15 s allowance.
  // Interactive portal transfers retain their original 8 s policy.
  tls.setHandshakeTimeout(job.localSync?ntfytimeouts::kTinyWavHandshakeSeconds:8);tls.setTimeout(3);
  char host[128];if(!copyField(host,job.photos.baseUrl+8))return false;
  char* portText=strchr(host,':');unsigned port=443;
  if(portText){*portText++=0;port=atoi(portText);}
  int rc=0;uint32_t verifyFlags=UINT32_MAX;
  const bool ok=*host&&port&&port<=65535&&!job.interrupted()&&tls.portalConnect(host,port,5000,rc,verifyFlags)&&!job.interrupted();
#ifdef ARDUINO
  DIAG_PRINTF("[PORTAL_MEDIA] TLS ok=%u rc=%d verify=0x%08lx epoch=%lld publicRoots=%u fd=%d errno=%d sta=%d ap=%u ch=%u heap=%u largest=%u stack=%u\n",unsigned(ok),rc,(unsigned long)verifyFlags,(long long)time(nullptr),unsigned(job.photos.publicRoots),tls.fd(),errno,int(WiFi.status()),unsigned(WiFi.softAPgetStationNum()),unsigned(WiFi.channel()),ESP.getFreeHeap(),ESP.getMaxAllocHeap(),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
#endif
  if(ok)job.foregroundReason=localupload::Reason::None;else if(rc==MBEDTLS_ERR_SSL_ALLOC_FAILED)job.foregroundReason=localupload::Reason::Memory;
  return ok;
}
std::unique_ptr<OwnedSecureClient> mediaConnect(Job& j){
  // Each attempt owns a fresh TLS context. No HTTP bytes were sent, so a
  // second connection attempt cannot duplicate an asset or album mutation.
  for(unsigned attempt=0;attempt<2&&!j.interrupted();++attempt){
    std::unique_ptr<OwnedSecureClient> tls(new(std::nothrow) OwnedSecureClient);
    if(!tls){j.foregroundReason=localupload::Reason::Memory;return nullptr;}
    if(mediaConnectAttempt(j,*tls))return tls;
    tls.reset();
    if(!j.interrupted()&&!attempt)delay(250);
  }
  return nullptr;
}
void mediaFault(const Job& j,const char* where,int code,size_t off=0,size_t count=0){
#ifdef ARDUINO
  DIAG_PRINTF("[PORTAL_MEDIA] fault=%s rc=%d errno=%d phase=%u offset=%u size=%u sta=%d ap=%u ch=%u heap=%u largest=%u\n",where,code,errno,unsigned(j.phase.load()),unsigned(off),unsigned(count),int(WiFi.status()),unsigned(WiFi.softAPgetStationNum()),unsigned(WiFi.channel()),ESP.getFreeHeap(),ESP.getMaxAllocHeap());
#endif
}
void mediaWriteDiagnostic(const Job& j,OwnedSecureClient& tls,const char* where,int rc,size_t sent,size_t n,uint32_t waited,bool terminal){
#ifdef ARDUINO
  int incoming=-1,readable=-1,writable=-1,socketError=-1;
  const int lastErrno=errno;
  tls.portalSocketState(readable,writable,incoming,socketError,terminal);
  DIAG_PRINTF("[PORTAL_MEDIA] write=%s rc=%d errno=%d tcpError=%d readable=%d writable=%d incoming=%d rssi=%d fileSent=%u chunkSent=%u chunkSize=%u waitMs=%u heap=%u\n",where,rc,lastErrno,socketError,readable,writable,incoming,WiFi.RSSI(),unsigned(j.uploaded.load()),unsigned(sent),unsigned(n),unsigned(waited),ESP.getFreeHeap());
#endif
}
bool sendBytes(Job& j,OwnedSecureClient& tls,const char* data,size_t n,bool imageBody=false){
  size_t sent=0;uint32_t lastProgress=millis();bool logged=false;
  // lwIP RTO starts at 3 s, then backs off; 12 s can expire before a
  // retransmission sequence recovers. Only the image body gets 30 s idle.
  // The existing job deadline (150 s) and cancellation override this limit.
  const uint32_t idleLimit=imageBody?30000:12000;
  while(sent<n){
    if(j.interrupted()){mediaFault(j,"write-cancel",0,sent,n);return false;}
    const int rc=tls.portalWriteStep(reinterpret_cast<const uint8_t*>(data+sent),n-sent);
    if(rc>0&&size_t(rc)<=n-sent){
      if(logged)mediaWriteDiagnostic(j,tls,"recovered",rc,sent,n,millis()-lastProgress,false);
      sent+=size_t(rc);lastProgress=millis();logged=false;continue;
    }
    if(rc==MBEDTLS_ERR_SSL_WANT_READ||rc==MBEDTLS_ERR_SSL_WANT_WRITE){
      // WANT_* requires the identical pointer/size until progress. Only
      // acknowledged positive partial writes advance to the unsent suffix.
      const uint32_t waited=millis()-lastProgress;
      if(!logged&&waited>=3000){mediaWriteDiagnostic(j,tls,"backpressure",rc,sent,n,waited,false);logged=true;}
      if(waited<idleLimit){tls.portalWait(rc);delay(5);continue;}
      mediaWriteDiagnostic(j,tls,"timeout",rc,sent,n,waited,true);
      mediaFault(j,"write-timeout",rc,sent,n);return false;
    }
    mediaWriteDiagnostic(j,tls,"failed",rc,sent,n,millis()-lastProgress,true);
    mediaFault(j,"write-failed",rc,sent,n);return false;
  }
  return true;
}
bool requestHead(Job& j,OwnedSecureClient& tls,const char* method,const char* path,const char* type,size_t bytes){
  char buf[800];
  int n=snprintf(buf,sizeof(buf),"%s %s HTTP/1.0\r\nHost: %s\r\nx-api-key: %s\r\nConnection: close\r\nAccept: application/json\r\n",
    method,path,j.photos.baseUrl+8,j.photos.apiKey);
  if(n<=0||size_t(n)>=sizeof(buf)){mbedtls_platform_zeroize(buf,sizeof(buf));return false;}
  bool ok=sendBytes(j,tls,buf,n);
  mbedtls_platform_zeroize(buf,sizeof(buf));
  if(!ok)return false;
  if(type){
    n=snprintf(buf,sizeof(buf),"Content-Type: %s\r\nContent-Length: %u\r\n",type,unsigned(bytes));
    if(n<=0||size_t(n)>=sizeof(buf)||!sendBytes(j,tls,buf,n))return false;
  }
  return sendBytes(j,tls,"\r\n",2);
}
int responseStatus(Body& b){
  char line[256]; int code=0;
  for(unsigned i=0;i<64;i++){
    unsigned n=0,total=0;int c;
    while((c=b.read())!='\n'){
      if(c<=0||++total>4096)return 0;
      if(c!='\r'&&n<sizeof(line)-1)line[n++]=char(c);
    }
    line[n]=0;
    if(!i){if(strncmp(line,"HTTP/1.",7)||n<12||line[8]!=' ')return 0;code=atoi(line+9);}
    else if(!n)return code;
    else if(!strncasecmp(line,"Transfer-Encoding:",18))return 0; // HTTP/1.0 close framing
  }
  return 0;
}
void logMediaBody(const Job& j,const Body& b,const char* where,int code){
#ifdef ARDUINO
  DIAG_PRINTF("[PORTAL_MEDIA] response=%s code=%d readFailure=%u tls=%d consumed=%u phase=%u sta=%d ap=%u ch=%u\n",where,code,b.readFailure,b.readError,unsigned(b.consumed),unsigned(j.phase.load()),int(WiFi.status()),unsigned(WiFi.softAPgetStationNum()),unsigned(WiFi.channel()));
#endif
}
enum class AlbumResult { Success, RetryRead, Fail, Denied };
// A definite client/policy rejection is not a transient transfer failure.
bool hardUploadHttp(int code){return code>=400&&code<500&&code!=408&&code!=409&&code!=429;}
AlbumResult albumReadFailure(Job& j,Body& b,const char* where,int code){
  logMediaBody(j,b,where,code);
  if(b.readFailure>=1&&b.readFailure<=3&&!j.interrupted()){
    j.mediaResult="Odgovor Immich ni prispel v celoti. Fotografija ni bila naložena.";
    return AlbumResult::RetryRead;
  }
  j.mediaResult="Immich je vrnil neveljaven odgovor o albumu. Fotografija ni bila naložena.";
  if(!j.interrupted())j.foregroundHardFailure=true;
  return AlbumResult::Fail;
}
__attribute__((noinline)) AlbumResult readUploadAlbum(Job& j,OwnedSecureClient& tls,bool removal){
  char path[96]="/api/albums";
  if(*j.photos.albumId)snprintf(path,sizeof(path),"/api/albums/%s?withoutAssets=true",j.photos.albumId);
  if(!requestHead(j,tls,"GET",path,nullptr,0)){
    j.mediaResult="Zahteva za album ni uspela. Fotografija ni bila naložena.";
    return j.interrupted()?AlbumResult::Fail:AlbumResult::RetryRead;
  }
  Body b{j,tls,8192,&tls};const int code=responseStatus(b);
  logMediaBody(j,b,"album-http",code);
  if(!code)return albumReadFailure(j,b,"album-header",code);
  if(code!=200){
    if(hardUploadHttp(code))j.foregroundHardFailure=true;
    j.mediaResult=(code==401||code==403)?"Immich je zavrnil dostop do albuma. Fotografija ni bila naložena.":"Immich ni potrdil albuma. Fotografija ni bila naložena.";
    return code==401||code==403?AlbumResult::Denied:AlbumResult::Fail;
  }b.remaining=512*1024;
  StaticJsonDocument<160> filter;filter["id"]=true;filter["albumName"]=true;filter["assetCount"]=true;
  const bool fixed=*j.photos.albumId;
  if(!fixed){if(b.next()!='[')return albumReadFailure(j,b,"album-array",0);const int first=b.next();if(first==']')return AlbumResult::Denied;if(first<0)return albumReadFailure(j,b,"album-array-empty-read",0);b.lookahead=first;}
  unsigned matches=0;char found[37]{};
  for(unsigned i=0;i<512;i++){
    StaticJsonDocument<768> entry;
    const auto parse=deserializeJson(entry,b,DeserializationOption::Filter(filter));
    if(parse)return albumReadFailure(j,b,"album-json",int(parse.code()));
    const char* id=entry["id"]|"", *name=entry["albumName"]|"";
    int count=entry["assetCount"]|-1;
    if(!immichconfig::validAlbumId(id)){logMediaBody(j,b,"album-id-shape",0);j.foregroundHardFailure=true;return AlbumResult::Fail;}
    bool match=fixed?!strcmp(id,j.photos.albumId):!strcmp(name,j.photos.album);
    if(match){if(++matches!=1||count<0||(!removal&&(count<2||count>=int(immichsync::kMaxAssets)))){
      logMediaBody(j,b,"album-count-or-duplicate",count);j.foregroundHardFailure=true;return matches>1?AlbumResult::Denied:AlbumResult::Fail;}strcpy(found,id);}
    int sep=fixed?']':b.next();if(sep==']'){
      if(matches!=1){logMediaBody(j,b,"album-matches",int(matches));return AlbumResult::Denied;}
      strcpy(j.photos.albumId,found);logMediaBody(j,b,"album-selected",count);return AlbumResult::Success;
    }
    if(sep!=',')return albumReadFailure(j,b,"album-separator",0);
  }
  logMediaBody(j,b,"album-list-limit",512);j.foregroundHardFailure=true;return AlbumResult::Fail;
}
AlbumResult selectUploadAlbumOnce(Job& j,bool removal=false){
  auto connection=mediaConnect(j);if(!connection){j.mediaResult="Povezava HTTPS z Immich ni uspela. Fotografija ni bila naložena.";return AlbumResult::Fail;}
  return readUploadAlbum(j,*connection,removal);
}
AlbumResult selectUploadAlbumResult(Job& j,bool removal=false){
  for(unsigned attempt=0;attempt<2&&!j.interrupted();++attempt){
    // The local match/JSON state starts from scratch. Album ID is committed
    // only after a complete uniquely matched response. GET is read-only.
    const auto result=selectUploadAlbumOnce(j,removal);
    if(result!=AlbumResult::RetryRead)return result;
    if(!attempt&&!j.interrupted())delay(250);
  }
  return AlbumResult::Fail;
}
bool selectUploadAlbum(Job& j){return selectUploadAlbumResult(j)==AlbumResult::Success;}
enum class ChecksumResult { Unknown, Accept, Duplicate, Blocked, Denied };
__attribute__((noinline)) ChecksumResult readChecksum(Job& j,OwnedSecureClient& tls,char (&asset)[37]){
  char body[128];const int n=snprintf(body,sizeof(body),"{\"assets\":[{\"id\":\"slot\",\"checksum\":\"%s\"}]}",j.sha1Hex);
  if(n<=0||size_t(n)>=sizeof(body)||!requestHead(j,tls,"POST","/api/assets/bulk-upload-check","application/json",n)||!sendBytes(j,tls,body,n))return ChecksumResult::Unknown;
  Body b{j,tls,8192,&tls};const int code=responseStatus(b);logMediaBody(j,b,"checksum-check",code);
  if(code==401||code==403)return ChecksumResult::Denied;if(code!=200){if(hardUploadHttp(code))j.foregroundHardFailure=true;return ChecksumResult::Unknown;}
  StaticJsonDocument<512> reply;const auto err=deserializeJson(reply,b);if(err||!reply["results"].is<JsonArray>()||reply["results"].size()!=1)return ChecksumResult::Unknown;
  auto row=reply["results"][0];if(strcmp(row["id"]|"","slot"))return ChecksumResult::Unknown;
  const char* action=row["action"]|"";if(!strcmp(action,"accept")&&!row.containsKey("assetId"))return ChecksumResult::Accept;
  if(strcmp(action,"reject")||strcmp(row["reason"]|"","duplicate")||!immichconfig::validAlbumId(row["assetId"]|""))return ChecksumResult::Unknown;
  if(!row["isTrashed"].is<bool>()||row["isTrashed"].as<bool>())return ChecksumResult::Blocked;
  strcpy(asset,row["assetId"].as<const char*>());return ChecksumResult::Duplicate;
}
ChecksumResult checksumCheck(Job& j,char (&asset)[37]){
  auto connection=mediaConnect(j);if(!connection)return ChecksumResult::Unknown;return readChecksum(j,*connection,asset);
}
enum class RemovalResult { Unknown, Confirmed, Denied };
RemovalResult removeAlbumMember(Job& j){
  auto& d=j.deletion;char id[37]{};
  // Destination is already matched before worker launch; an unresolved name
  // is never used in a DELETE path. Persist the unique UUID first.
  if(!d.album[0]){const auto resolved=selectUploadAlbumResult(j,true);if(resolved==AlbumResult::Denied)return RemovalResult::Denied;if(resolved!=AlbumResult::Success||!localmem::bindDeletionAlbum(unsigned(j.slot),d,j.photos.albumId))return RemovalResult::Unknown;}
if(d.asset[0])strcpy(id,d.asset);else{
    strcpy(j.sha1Hex,d.sha1);auto check=checksumCheck(j,id);
    if(check==ChecksumResult::Accept)return RemovalResult::Confirmed;
    if(check!=ChecksumResult::Duplicate)return (check==ChecksumResult::Blocked||check==ChecksumResult::Denied)?RemovalResult::Denied:RemovalResult::Unknown;
    if(!localmem::updateDeletion(unsigned(j.slot),d,1,id,0,false))return RemovalResult::Unknown;
  }
  // Bind to exact album UUID with authenticated read before any mutation.
  {auto connection=mediaConnect(j);if(!connection)return RemovalResult::Unknown;auto& tls=*connection;
    char path[96];snprintf(path,sizeof(path),"/api/albums/%s?withoutAssets=true",d.album);
    if(!requestHead(j,tls,"GET",path,nullptr,0))return RemovalResult::Unknown;
    Body b{j,tls,8192,&tls};int code=responseStatus(b);if(code==401||code==403)return RemovalResult::Denied;if(code!=200)return RemovalResult::Unknown;
    StaticJsonDocument<256> filter,reply;filter["id"]=true;filter["assetCount"]=true;
    if(deserializeJson(reply,b,DeserializationOption::Filter(filter))||!reply["assetCount"].is<unsigned>()||!immichconfig::validAlbumId(reply["id"]|""))return RemovalResult::Unknown;if(strcmp(reply["id"]|"",d.album))return RemovalResult::Denied;
  }
  auto connection=mediaConnect(j);if(!connection)return RemovalResult::Unknown;auto& tls=*connection;
  char path[96],body[64];snprintf(path,sizeof(path),"/api/albums/%s/assets",d.album);int n=snprintf(body,sizeof(body),"{\"ids\":[\"%s\"]}",id);
  if(j.interrupted()||!requestHead(j,tls,"DELETE",path,"application/json",n)||!sendBytes(j,tls,body,n))return RemovalResult::Unknown;
  Body b{j,tls,8192,&tls};int code=responseStatus(b);if(code==401||code==403)return RemovalResult::Denied;if(code!=200)return RemovalResult::Unknown;
  StaticJsonDocument<512> reply;if(deserializeJson(reply,b)||!reply.is<JsonArray>()||reply.size()!=1||strcmp(reply[0]["id"]|"",id)||!reply[0]["success"].is<bool>())return RemovalResult::Unknown;
  if(reply[0]["success"].as<bool>()||!strcmp(reply[0]["error"]|"","not_found"))return RemovalResult::Confirmed;
  if(!strcmp(reply[0]["error"]|"","no_permission"))return RemovalResult::Denied;
  return RemovalResult::Unknown;
}
bool queueUpdate(Job& j,photoqueue::State state,const char* asset=nullptr,bool attempt=false){
  if(j.slot<0||j.slot>=int(photoqueue::kSlots))return false;
  std::unique_ptr<photoqueue::Manifest> scratch(new(std::nothrow) photoqueue::Manifest(queueManifest));if(!scratch)return false;auto& next=*scratch;auto& item=next.items[j.slot];if(attempt){if(item.attempts>=photoqueue::kAttempts)return false;++item.attempts;}
  item.state=state;if(asset)strcpy(item.asset,asset);return saveQueue(next);
}
bool managedUpdate(Job& j,photoqueue::State state,const char* asset=nullptr,bool attempt=false,localmem::RemoteBlock block=localmem::RemoteBlock::Hard,bool legacyConfirmed=false){
  if(j.localSync){const uint8_t s=state==photoqueue::State::Uncertain?1:state==photoqueue::State::AssetConfirmed?2:state==photoqueue::State::Done?3:state==photoqueue::State::Blocked?4:0;
    const bool renew=attempt&&j.syncMeta.attempts>=localmem::kRemoteAttempts;
    if(renew&&!j.retryRenewAllowed)return false;
    const bool ok=localmem::updateRemote(unsigned(j.slot),j.syncMeta,s,asset,attempt,block,j.retryRound,legacyConfirmed);if(ok&&renew)j.retryRenewed=true;
    if(ok&&s==3&&asset)localmem::bindAlbumMembership(unsigned(j.slot),j.syncMeta.destination,j.photos.albumId,asset);return ok;}
  return queueUpdate(j,state,asset,attempt);
}
bool attemptsExhausted(const Job& j){return j.localSync?j.syncMeta.attempts>=localmem::kRemoteAttempts:queueManifest.items[j.slot].attempts>=photoqueue::kAttempts;}
// ESP32 GCC reserves the largest locals for the whole function. Keep
// network handshake, multipart headers, streaming, and parsing in separate
// non-inlined frames, so the latched task high-water mark cannot be consumed
// by dormant buffers on later TLS connections. No heap/stack guard changes.
__attribute__((noinline)) bool sendAssetHeader(Job& j,OwnedSecureClient& tls,char (&boundary)[64]){
    time_t now=j.localSync?time_t(j.localEpoch):time(nullptr);struct tm utc{};
    if(now<1700000000||!gmtime_r(&now,&utc))return false;
    char date[32];strftime(date,sizeof(date),"%Y-%m-%dT%H:%M:%SZ",&utc);
    // Random boundary plus stable content-derived asset identity. Original bytes are never transcoded.
    snprintf(boundary,sizeof(boundary),"Mateja_%08lx_%08lx_%08lx_%08lx", (unsigned long)esp_random(),(unsigned long)esp_random(),(unsigned long)esp_random(),(unsigned long)esp_random());
    char pre[1200],type[100];
    int a=snprintf(pre,sizeof(pre),
      "--%s\r\nContent-Disposition: form-data; name=\"deviceAssetId\"\r\n\r\n%s\r\n"
      "--%s\r\nContent-Disposition: form-data; name=\"deviceId\"\r\n\r\nmateja-clock\r\n"
      "--%s\r\nContent-Disposition: form-data; name=\"fileCreatedAt\"\r\n\r\n%s\r\n"
      "--%s\r\nContent-Disposition: form-data; name=\"fileModifiedAt\"\r\n\r\n%s\r\n"
      "--%s\r\nContent-Disposition: form-data; name=\"assetData\"; filename=\"spomin-%.20s.%s\"\r\nContent-Type: image/%s\r\n\r\n",
      boundary,j.digest,boundary,boundary,date,boundary,date,boundary,j.digest,j.extension,!strcmp(j.extension,"jpg")?"jpeg":"png");
    char post[80];int z=snprintf(post,sizeof(post),"\r\n--%s--\r\n",boundary);
    snprintf(type,sizeof(type),"multipart/form-data; boundary=%s",boundary);
    if(a<=0||size_t(a)>=sizeof(pre)||z<=0||size_t(z)>=sizeof(post))return false;
    if((j.queueRun||j.localSync)&&!managedUpdate(j,photoqueue::State::Uncertain,nullptr,true)){j.foregroundHardFailure=true;return false;}
    j.mayHaveUploaded=true;
    j.mediaResult="Nalaganje ni potrjeno. Preveri Immich; ne izbriši izvirnika. Isti posnetek lahko izbereš znova.";
    return requestHead(j,tls,"POST","/api/assets",type,size_t(a)+j.bytes+size_t(z))&&sendBytes(j,tls,pre,a);
}
__attribute__((noinline)) bool streamAsset(Job& j,OwnedSecureClient& tls){
    size_t off=0;char buf[1024];
    while(off<j.bytes&&!j.interrupted()){
      size_t n=0;{SdArbiter::Guard guard(20);if(!guard){j.foregroundHardFailure=true;mediaFault(j,"sd-lock",0,off,j.bytes);return false;}
        if(!j.file){j.file=SD.open(j.path,FILE_READ);if(!j.file||j.file.size()!=j.bytes){j.foregroundHardFailure=true;mediaFault(j,"sd-open",0,off,j.bytes);return false;}}
        n=j.file.read(reinterpret_cast<uint8_t*>(buf),std::min(sizeof(buf),j.bytes-off));}
      if(!n){j.foregroundHardFailure=true;mediaFault(j,"sd-read",0,off,j.bytes);return false;}
      if(!sendBytes(j,tls,buf,n,true))return false;
      off+=n;j.uploaded=off;delay(3);
    }
    if(off!=j.bytes){mediaFault(j,"body-cancel",0,off,j.bytes);return false;}
    return true;
}
__attribute__((noinline)) bool readAssetReply(Job& j,OwnedSecureClient& tls,char (&id)[37]){
    Body b{j,tls,8192,&tls};int status=responseStatus(b);
    logMediaBody(j,b,"asset-response",status);
#ifdef ARDUINO
    DIAG_PRINTF("[PORTAL_MEDIA] asset HTTP=%d bytes=%u\n",status,unsigned(j.uploaded.load()));
#endif
    if(status!=200&&status!=201){
      if(hardUploadHttp(status))j.foregroundHardFailure=true;
      if(status==401||status==403)j.mediaResult="Immich je zavrnil nalaganje fotografije.";
      else if(status==413)j.mediaResult="Strežnik Immich je zavrnil velikost fotografije.";
      return false;
    }
    StaticJsonDocument<384> reply;const auto parse=deserializeJson(reply,b);if(parse){logMediaBody(j,b,"asset-json",int(parse.code()));return false;}
    const char* asset=reply["id"]|"",*state=reply["status"]|"";
    if(!immichconfig::validAlbumId(asset)||(strcmp(state,"created")&&strcmp(state,"duplicate")))return false;
    strcpy(id,asset);
    return true;
}
__attribute__((noinline)) bool uploadAsset(Job& j,char (&id)[37]){
    j.phase=MediaPhase::Upload;
    j.mediaResult="Povezava HTTPS za nalaganje ni uspela. Fotografija ni bila naložena.";
    auto connection=mediaConnect(j);if(!connection)return false;
    auto& tls=*connection;
    char boundary[64];
    if(!sendAssetHeader(j,tls,boundary))return false;
    const bool streamed=streamAsset(j,tls);
    // Do not retain the SD original across response parsing/metadata writes.
    bool closed=!j.file;
    for(unsigned attempt=0;!closed&&attempt<3;++attempt){
      {SdArbiter::Guard guard(30);if(guard){j.file.close();closed=!j.file;}}
      if(!closed)delay(10);
    }
    if(!closed){j.foregroundHardFailure=true;mediaFault(j,"sd-close",0,j.uploaded,j.bytes);return false;}
    if(!streamed)return false;
    char post[80];const int z=snprintf(post,sizeof(post),"\r\n--%s--\r\n",boundary);
    if(z<=0||size_t(z)>=sizeof(post)||!sendBytes(j,tls,post,z))return false;
    const bool confirmed=readAssetReply(j,tls,id);
    connection.reset(); // release TLS buffers before FAT/SD journal readback
    if(!confirmed)return false;
    if((j.queueRun||j.localSync)&&!managedUpdate(j,photoqueue::State::AssetConfirmed,id)){j.foregroundHardFailure=true;return false;}
    return true;
}
__attribute__((noinline)) bool associateAsset(Job& j, OwnedSecureClient& tls,const char (&id)[37]){
  char path[96],body[64];snprintf(path,sizeof(path),"/api/albums/%s/assets",j.photos.albumId);
  int n=snprintf(body,sizeof(body),"{\"ids\":[\"%s\"]}",id);
  if(!requestHead(j,tls,"PUT",path,"application/json",n)||!sendBytes(j,tls,body,n))return false;
  Body b{j,tls,8192,&tls};int status=responseStatus(b);
  logMediaBody(j,b,"association-response",status);
#ifdef ARDUINO
  DIAG_PRINTF("[PORTAL_MEDIA] association HTTP=%d\n",status);
#endif
  if(status!=200&&status!=201){if(hardUploadHttp(status))j.foregroundHardFailure=true;return false;}
  StaticJsonDocument<512> reply;const auto parse=deserializeJson(reply,b);if(parse||!reply.is<JsonArray>()||reply.size()!=1){logMediaBody(j,b,"association-json",int(parse.code()));return false;}
  if(strcmp(reply[0]["id"]|"",id))return false;
  if(!(reply[0]["success"]==true)&&strcmp(reply[0]["error"]|"","duplicate")){const char* error=reply[0]["error"]|"";if(!strcmp(error,"no_permission")||!strcmp(error,"not_found")||!strcmp(error,"validation"))j.foregroundHardFailure=true;return false;}
  return true;
}


bool verifyQueueFile(Job& j){
  mbedtls_sha1_context sha;mbedtls_sha1_init(&sha);mbedtls_sha1_starts_ret(&sha);
  mbedtls_sha256_context sha2;mbedtls_sha256_init(&sha2);mbedtls_sha256_starts_ret(&sha2,0);
  File file;{SdArbiter::Guard guard(30);if(guard)file=SD.open(j.path,FILE_READ);}
  size_t off=0;uint8_t buf[2048],h[20],h2[32];bool ok=file&&file.size()==j.bytes;
  while(ok&&off<j.bytes&&!j.interrupted()){
    size_t n=0;{SdArbiter::Guard guard(30);if(guard)n=file.read(buf,std::min(sizeof(buf),j.bytes-off));}
    if(!n||mbedtls_sha1_update_ret(&sha,buf,n)||mbedtls_sha256_update_ret(&sha2,buf,n)){ok=false;break;}off+=n;delay(1);
  }
  {SdArbiter::Guard guard(30);if(guard&&file)file.close();}
  ok=ok&&off==j.bytes&&!j.interrupted()&&!mbedtls_sha1_finish_ret(&sha,h)&&!mbedtls_sha256_finish_ret(&sha2,h2);
  mbedtls_sha1_free(&sha);mbedtls_sha256_free(&sha2);char a[41]{},b[65]{};if(ok){digestHex(h,20,a);digestHex(h2,32,b);ok=!strcmp(a,j.sha1Hex)&&!strcmp(b,j.digest);}return ok;
}
// Legacy state 4 cannot prove whether failure was exhaustion or policy.
// Read-only positive confirmation only; never POST/PUT for it.
__attribute__((noinline)) bool legacyInAlbum(Job& j,const char* asset){
  if(!immichconfig::validAlbumId(asset)||!immichconfig::validAlbumId(j.photos.albumId))return false;
  auto connection=mediaConnect(j);if(!connection)return false;auto& tls=*connection;
  char path[96];snprintf(path,sizeof(path),"/api/albums/%s?withoutAssets=false",j.photos.albumId);
  if(!requestHead(j,tls,"GET",path,nullptr,0))return false;
  Body b{j,tls,8192,&tls};if(responseStatus(b)!=200)return false;b.remaining=512*1024;
  StaticJsonDocument<192> filter;filter["id"]=true;filter["assetCount"]=true;filter["assets"][0]["id"]=true;
  DynamicJsonDocument reply(JSON_OBJECT_SIZE(3)+JSON_ARRAY_SIZE(immichsync::kMaxAssets)+immichsync::kMaxAssets*(JSON_OBJECT_SIZE(1)+37)+128);
  if(deserializeJson(reply,b,DeserializationOption::Filter(filter))||reply.overflowed()||j.interrupted()||strcmp(reply["id"]|"",j.photos.albumId)||!reply["assetCount"].is<unsigned>()||!reply["assets"].is<JsonArray>())return false;
  const auto rows=reply["assets"].as<JsonArray>();const unsigned count=reply["assetCount"].as<unsigned>();
  if(count!=rows.size()||count>immichsync::kMaxAssets)return false;
  unsigned matches=0;for(unsigned i=0;i<count;++i){const char* id=rows[i]["id"]|"";if(!immichconfig::validAlbumId(id))return false;for(unsigned prior=0;prior<i;++prior)if(!strcmp(rows[prior]["id"]|"",id))return false;if(!strcmp(id,asset))++matches;}
  return matches==1;
}
bool photoUpload(Job& j){
  j.phase=MediaPhase::Album;
  j.mediaResult="Album ni dostopen, je poln ali ni enoličen. Fotografija ni bila naložena.";
  const auto albumResult=selectUploadAlbumResult(j,j.localSync&&localmem::legacyBlocked(j.syncMeta));if(albumResult!=AlbumResult::Success){if(albumResult==AlbumResult::Denied)j.foregroundHardFailure=true;return false;}
  if(j.localSync&&!localmem::recordRemoteAlbum(unsigned(j.slot),j.syncMeta.destination,j.photos.albumId)){j.foregroundHardFailure=true;return false;}
  char id[37]{};
  bool upload=true;
  if(j.queueRun||j.localSync){
    const auto check=checksumCheck(j,id);
    if(check==ChecksumResult::Unknown||check==ChecksumResult::Denied){if(check==ChecksumResult::Denied)j.foregroundHardFailure=true;j.mediaResult="Immich ni potrdil preverjanja dvojnikov. Spomin ostaja v vrsti.";return false;}
    if(check==ChecksumResult::Blocked){j.foregroundHardFailure=true;managedUpdate(j,photoqueue::State::Blocked);j.mediaResult="Spomin je v košu ali ni mogoče potrditi stanja. Potreben je pregled.";return false;}
    if(j.localSync&&localmem::legacyBlocked(j.syncMeta)){
      if(check==ChecksumResult::Duplicate&&!localmem::deletionHidden(id)&&legacyInAlbum(j,id)&&managedUpdate(j,photoqueue::State::Done,id,false,localmem::RemoteBlock::Hard,true)){j.mediaResult="Spomin je potrjen v albumu.";return true;}
      j.foregroundHardFailure=true;j.mediaResult="Staro blokirano stanje: potreben je pregled.";return false;
    }
    if(check==ChecksumResult::Duplicate){upload=false;if(!managedUpdate(j,photoqueue::State::AssetConfirmed,id)){j.foregroundHardFailure=true;return false;}}
    else if(j.localSync&&(j.syncMeta.state==2||j.syncMeta.asset[0])){j.foregroundHardFailure=true;managedUpdate(j,photoqueue::State::Blocked);return false;}
    else if(attemptsExhausted(j)&&!(j.localSync&&j.retryRenewAllowed&&localmem::explicitBudgetRenewable(j.syncMeta))){j.foregroundHardFailure=true;if(j.localSync)managedUpdate(j,photoqueue::State::Blocked,nullptr,false,localmem::RemoteBlock::RetryExhausted);j.mediaResult="Dosežena je omejitev ponovitev. Spomin ostaja v vrsti.";return false;}
  }
  if(upload&&!uploadAsset(j,id))return false;
  // A separately requested removal must never be undone by an older local
  // upload queue discovering the same immutable remote asset.
  if(localmem::deletionHidden(id)){
    j.foregroundHardFailure=true;if(j.queueRun||j.localSync)managedUpdate(j,photoqueue::State::Blocked);
    j.mediaResult="Ta fotografija je označena za odstranitev iz albuma.";return false;
  }
  j.phase=MediaPhase::Associate;
  j.mediaResult="Izvirnik je v Immichu, dodajanje v album ni potrjeno. Znova izberi isti posnetek; izvirnika ne briši.";
  auto connection=mediaConnect(j);if(!connection)return false;
  auto& tls=*connection;
  const bool associated=associateAsset(j,tls,id);
  connection.reset(); // authenticated reply is complete; free TLS before SD
  if(!associated)return false;
  if(j.queueRun||j.localSync){if(!managedUpdate(j,photoqueue::State::Done,id)){j.foregroundHardFailure=true;return false;}SdArbiter::Guard guard(30);if(guard&&j.queueRun)SD.remove(j.path);}
  j.mediaResult="Spomin je dodan v album. Ura ga bo vključila pri naslednji običajni mesečnici.";
  return true;
}

bool runQueue(Job& j){
  unsigned done=0;
  for(unsigned slot=0;slot<photoqueue::kSlots&&queueValid&&!j.interrupted();++slot){
    const auto item=queueManifest.items[slot];if(!photoqueue::retained(item)||(item.state==photoqueue::State::Blocked||item.state==photoqueue::State::Staging))continue;
    j.slot=slot;j.bytes=item.bytes;j.uploaded=0;j.mayHaveUploaded=false;queuePath(slot,j.path);strcpy(j.extension,item.kind==1?"jpg":"png");strcpy(j.digest,item.sha256);strcpy(j.sha1Hex,item.sha1);
    if(!verifyQueueFile(j)){if(!j.interrupted())queueUpdate(j,photoqueue::State::Blocked);continue;}
    for(unsigned attempt=0;attempt<2&&queueValid&&!j.interrupted();++attempt){
      if(photoUpload(j)){++done;break;}
      {SdArbiter::Guard guard(30);if(guard&&j.file)j.file.close();}j.uploaded=0;
      const auto itemState=queueManifest.items[slot];
      // Retry only resumable uncertain/asset-confirmed state; the next
      // attempt always performs a fresh read-only checksum check first.
      if(attempt||j.interrupted()||(itemState.state!=photoqueue::State::Uncertain&&itemState.state!=photoqueue::State::AssetConfirmed)||itemState.attempts>=photoqueue::kAttempts)break;
      const uint32_t started=millis();while(!j.interrupted()&&millis()-started<2000)delay(20);
    }
  }
  const unsigned left=photoqueue::count(queueManifest);
  j.mediaResult=!queueValid?"Stanje čakalne vrste ni potrjeno. Ponovno odpri nastavitve.":left?(done?"Nekateri spomini so v albumu; ostali čakajo. Preveri vrsto.":"Spomini ostajajo v čakalni vrsti. Preveri stanje in povezavo."):"Vsi spomini so dodani v album.";
  return !left;
}
#if defined(ARDUINO) && !defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
std::atomic<TaskHandle_t> mediaAllocOwner{nullptr};
std::atomic<size_t> mediaAllocSize{0};
std::atomic<uint32_t> mediaAllocCaps{0};
void mediaAllocationFailure(size_t size,uint32_t caps,const char*) {
  if(xTaskGetCurrentTaskHandle()==mediaAllocOwner.load()){
    mediaAllocCaps.store(caps);mediaAllocSize.store(size);
  }
}
#endif
void worker(void* context) {
  Job& job = *static_cast<Job*>(context);
#if defined(ARDUINO) && !defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  if(job.media){mediaAllocSize=0;mediaAllocCaps=0;mediaAllocOwner=xTaskGetCurrentTaskHandle();heap_caps_register_failed_alloc_callback(mediaAllocationFailure);}
#endif
  // Disable STA power-save during the bounded upload only, reducing AP/STA
  // airtime delays. Restore the prior setting before publishing completion.
  wifi_ps_type_t ps=WIFI_PS_NONE;
  const bool restore=job.media&&esp_wifi_get_ps(&ps)==ESP_OK&&ps!=WIFI_PS_NONE&&esp_wifi_set_ps(WIFI_PS_NONE)==ESP_OK;
  if(job.localSync&&job.removeMemory){
    const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;RemovalResult result=RemovalResult::Unknown;
    if(localmem::remoteAdmission(heap_caps_get_free_size(caps),heap_caps_get_largest_free_block(caps),uxTaskGetStackHighWaterMark(nullptr)))result=removeAlbumMember(job);
    auto& d=job.deletion;const uint32_t epoch=job.localEpoch+(millis()-job.networkStart)/1000;
    job.success=result==RemovalResult::Confirmed&&!job.interrupted();
    const uint8_t state=job.success?(d.asset[0]?2:4):result==RemovalResult::Denied?3:1;
    job.localPersisted=localmem::updateDeletion(unsigned(job.slot),d,state,nullptr,epoch,!job.success&&state==1)&&localmem::deletionDurable(unsigned(job.slot),d);
  }else if(job.localSync){
    // Admission on the main loop precedes the 12 KiB task-stack allocation.
    // Re-check inside the worker, before TLS or even hashing, and defer safely.
    constexpr uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    if(!localmem::remoteAdmission(heap_caps_get_free_size(caps),heap_caps_get_largest_free_block(caps),uxTaskGetStackHighWaterMark(nullptr))){
      DIAG_PRINTLN("[LOCAL_SYNC] deferred post-allocation memory");
      job.success=false;job.foregroundHardFailure=true;job.foregroundReason=localupload::Reason::Memory;
      localmem::deferRemote(unsigned(job.slot),job.syncMeta,job.localEpoch);
    }else{
      const bool verified=verifyQueueFile(job);if(!verified&&!job.interrupted()){job.foregroundHardFailure=true;managedUpdate(job,photoqueue::State::Blocked);}
      job.success=verified&&photoUpload(job)&&!job.interrupted();
      if(!job.success&&job.syncMeta.state<3)localmem::deferRemote(unsigned(job.slot),job.syncMeta,job.localEpoch+(millis()-job.networkStart)/1000);
    }
    // Only re-read; do not repair, replay, or clear a mismatching journal.
    job.localVerify=localmem::verifyRemoteStateWithRetry(unsigned(job.slot),job.syncMeta);
    job.localPersisted=job.localVerify==localmem::RemoteVerify::Ok;
    if(!job.localPersisted)DIAG_PRINTF("[LOCAL_SYNC] journal verify=%u\n",unsigned(job.localVerify));
  }else job.success = (job.media ? (job.queueRun?runQueue(job):photoUpload(job)) : validate(job)) && !job.interrupted();
  if(restore)esp_wifi_set_ps(ps);
#if defined(ARDUINO) && !defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  if(job.media){mediaAllocOwner=nullptr;if(!job.success&&!job.foregroundHardFailure&&mediaAllocSize.load()&&job.foregroundReason==localupload::Reason::None)job.foregroundReason=localupload::Reason::Memory;DIAG_PRINTF("[PORTAL_MEDIA] alloc_failed_size=%u caps=0x%08lx\n",unsigned(mediaAllocSize.load()),(unsigned long)mediaAllocCaps.load());}
#endif
  job.done.store(true);
  vTaskDelete(nullptr);
}

immichconfig::Config storedPhotos() {
  char buf[immichconfig::kMaxConfigBytes];
  auto n = storage::service(storage::Immich, buf, sizeof(buf));
  auto config = immichconfig::Parse(buf, n);
  mbedtls_platform_zeroize(buf, sizeof(buf));
  return config;
}

bool encodeNotifications(const ntfyconfig::Config& c, bool commit) {
  StaticJsonDocument<384> doc;
  doc["base_url"] = c.baseUrl;
  doc["inbox_topic"] = c.inboxTopic;
  doc["ack_topic"] = c.ackTopic;
  doc["access_token"] = c.accessToken;
  doc["ca_cert"] = c.caCert;
  if (*c.channel) doc["channel"] = c.channel;
  const size_t size = measureJson(doc);
  if (doc.overflowed() || size > ntfyconfig::kMaxConfigBytes) return false;
  std::unique_ptr<char[]> buf(new (std::nothrow) char[size+1]);
  if (!buf || serializeJson(doc, buf.get(), size+1) != size) return false;
  bool ok = commit ? storage::upload(ntfyconfig::kConfigPath, buf.get(), size)
                   : ntfyconfig::Parse(buf.get(), size).valid;
  mbedtls_platform_zeroize(buf.get(), size+1);
  return ok;
}

bool prepareNotifications(Job& job, const setupportal::Form& form) {
  if (!notificationsConfig || !notificationsClient->parked()) return false;
  const auto& prior = *notificationsConfig;
  job.ntfy.reset(new (std::nothrow) ntfyconfig::Config);
  if (!job.ntfy) return false;
  auto& c = *job.ntfy;
  const char* auth = form.get("auth");
  const char* ca = form.get("ca");
  if (!auth || !ca || !copyField(c.baseUrl,form.get("url")) ||
      !copyField(c.inboxTopic, form.get("inbox")) ||
      !copyField(c.ackTopic, form.get("ack"))) return false;
  if (!*c.inboxTopic) {
    if (*c.ackTopic || !prior.valid || strcmp(c.baseUrl,prior.baseUrl)) return false;
    strcpy(c.inboxTopic,prior.inboxTopic);
    strcpy(c.ackTopic,prior.ackTopic);
  }
  if (!*c.ackTopic) strcpy(c.ackTopic,c.inboxTopic);
  constexpr char topicChars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
  for (const char* topic : {c.inboxTopic,c.ackTopic})
    if (strspn(topic,topicChars) != strlen(topic)) return false;
  if (!strcmp(ca,"keep")) strcpy(c.caCert,prior.caCert);
  else if (!strcmp(ca,"custom")) {
    if (!copyField(c.caCert,form.get("pem")) || !*c.caCert) return false;
    for (char* p=c.caCert; *p; ++p) if (*p=='|') *p='\n';
    if (strncmp(c.caCert,"-----BEGIN CERTIFICATE-----",27) ||
        !strstr(c.caCert,"-----END CERTIFICATE-----") || strstr(c.caCert,"PRIVATE KEY")) return false;
  } else if (strcmp(ca,"default")) return false;
  if (!strcmp(auth,"keep")) {
    if (*prior.accessToken && (strcmp(c.baseUrl,prior.baseUrl) || strcmp(c.caCert,prior.caCert)))
      return false;
    strcpy(c.accessToken,prior.accessToken);
  } else if (!strcmp(auth,"replace")) {
    if (!copyField(c.accessToken,form.get("token")) || !*c.accessToken) return false;
  } else if (strcmp(auth,"none")) return false;
  if (strcmp(c.baseUrl,prior.baseUrl) || strcmp(c.inboxTopic,prior.inboxTopic) ||
      strcmp(c.ackTopic,prior.ackTopic)) {
    // Namespace both checkpoint and queued ACKs. Start replay at the switch,
    // including the interval spent validating or waiting for the portal to close.
    const time_t stamp = time(nullptr);
    if (stamp < 1700000000 || stamp <= strtoul(prior.channel,nullptr,10)) return false;
    snprintf(c.channel,sizeof(c.channel),"%u",unsigned(stamp));
  } else strcpy(c.channel,prior.channel);
  c.valid = encodeNotifications(c,false);
  return c.valid;
}

bool saveNotifications(const ntfyconfig::Config& c) {
  if (!notificationsClient->parked() || !encodeNotifications(c,true)) return false;
  auto& live = *notificationsConfig;
  live = c;
  NtfyClient::Config next;
  next.baseUrl = live.baseUrl;
  next.inboxTopic = live.inboxTopic;
  next.ackTopic = live.ackTopic;
  next.token = live.accessToken;
  next.caCert = *live.caCert ? live.caCert : kMATEJA_NTFY_CA_CERT;
  next.channel = strtoul(live.channel,nullptr,10);
  notificationsClient->reload(next);
  return true;
}

bool encodePhotos(const immichconfig::Config& c, bool commit) {
  StaticJsonDocument<256> doc;
  doc["version"] = 1;
  doc["base_url"] = c.baseUrl;
  doc["api_key"] = c.apiKey;
  doc["album"] = c.album;
  if (*c.albumId) doc["album_id"] = c.albumId;
  if (c.publicRoots) doc["trust"] = "bundle";
  char buf[immichconfig::kMaxConfigBytes];
  if (doc.overflowed() || measureJson(doc) >= sizeof(buf)) return false;
  size_t n = serializeJson(doc, buf);
  bool ok = commit ? storage::upload(immichconfig::kConfigPath, buf, n)
                   : immichconfig::Parse(buf, n).valid;
  mbedtls_platform_zeroize(buf, sizeof(buf));
  return ok;
}
}  // namespace

void PortalServices::attach(ImmichSyncService* sync) { syncService = sync; }
void PortalServices::updates(OtaService* service) { ota = service; }
void PortalServices::device(RtcLinkService& link, bool mounted) {
  rtc = &link;
  sdMounted = mounted;
  // FAT free-space discovery can scan the allocation table. Do it at mount,
  // never in a browser request while the scheduler is running.
  if (mounted) {
    totalBytes = SD.totalBytes();
    const uint64_t used = SD.usedBytes();
    if (used <= totalBytes) freeBytes = totalBytes - used;
  }
}
void PortalServices::capture() {
  if(!pending||!pending->launched||pending->done){queueValid=sdMounted&&loadQueue();if(queueValid)queueValid=recoverQueue();SdArbiter::Guard guard(30);queueOrphan=guard&&SD.exists(stagePath);}
  const auto state = notificationsClient ? notificationsClient->streamState() :
                                         NtfyClient::StreamState::kIdle;
  priorNtfy = !notificationsConfig || !notificationsConfig->valid ? "Ni nastavljen" :
              state == NtfyClient::StreamState::kConnecting ||
              state == NtfyClient::StreamState::kAwaitHeader ? "Povezovanje" :
              state == NtfyClient::StreamState::kIdle ||
              state == NtfyClient::StreamState::kFinished ? "Ni povezave" : "Povezan";
}
const char* PortalServices::retryReviewedLocal(const char* exactId,bool portal){
  if(background||pending||uploadBatch.active||networkLease().owner()!=(portal?NetworkOwner::Setup:NetworkOwner::None)||!mediaSafe())return "busy";
  auto config=storedPhotos();if(!config.valid){mbedtls_platform_zeroize(&config,sizeof(config));return "album-not-configured";}
  char destination[65];destinationDigest(config,destination);
  const auto result=localmem::retryReviewedLegacy(exactId,destination,config.albumId);
  mbedtls_platform_zeroize(&config,sizeof(config));mbedtls_platform_zeroize(destination,sizeof(destination));
  if(result==localmem::ReviewRetry::Queued){backgroundDeferred=false;backgroundNext=millis();}
  return localmem::reviewRetryReason(result);
}
void PortalServices::requestUploadBatch(bool explicitClose){
  const uint32_t now=millis();
  // Explicit close can recheck present admission immediately, never weaken
  // the guards or clear durable backoff/latch. Natural expiry stays conservative.
  const bool deferred=backgroundDeferred&&int32_t(now-backgroundNext)<0;
  const unsigned count=!background&&(!deferred||explicitClose)&&(explicitClose||!localmem::backgroundPaused())?(explicitClose?localmem::remoteSummary().unconfirmed:localmem::pendingRemoteCount()):0;
  if(uploadBatch.request(now,count,explicitClose)){
    if(localmem::backgroundPaused()){uploadBatch.detail=localupload::Detail::Paused;uploadBatch.end(now,localupload::Reason::Pending);}
    else backgroundNext=now;
  }
}
void PortalServices::cancelUploadBatch(){if(uploadBatch.active){uploadBatch.stop();if(!background){backgroundDeferred=true;backgroundNext=millis()+60000;}}else uploadBatch.stop();if(background&&backgroundBatch)background->cancel=true;}
localupload::Progress PortalServices::uploadBatchProgress(){
  localupload::Progress p;p.active=uploadBatch.active;p.explicitClose=uploadBatch.explicitClose;p.completed=uploadBatch.completed;p.total=uploadBatch.total;p.failures=uploadBatch.failures;p.summary=uploadBatch.summary(millis());p.reason=uploadBatch.reason;p.detail=uploadBatch.detail;if(!p.active)return p;
  p.item=uploadBatch.completed+uploadBatch.skippedCount+1;p.attempt=uploadBatch.attempt?uploadBatch.attempt:1;
  if(background&&backgroundBatch){p.bytes=background->bytes;p.uploaded=background->uploaded.load();
    switch(background->phase.load()){
      case MediaPhase::Upload:p.stage=localupload::Stage::Upload;break;
      case MediaPhase::Associate:p.stage=localupload::Stage::Associate;break;
      case MediaPhase::Album:p.stage=localupload::Stage::Album;break;
      default:p.stage=localupload::Stage::Verify;break;
    }}else if(uploadBatch.attempt){p.stage=localupload::Stage::RetryWait;p.attempt=uploadBatch.attempt+1;}return p;
}
bool PortalServices::backgroundDemand(bool allowed){return background||(!localmem::backgroundPaused()&&allowed&&(localmem::pendingRemote()||localmem::pendingDeletions()||uploadBatch.active)&&(uploadBatch.active||int32_t(millis()-backgroundNext)>=0));}
void PortalServices::backgroundTick(TimeService& clock,bool allowed,bool parked){
  const uint32_t now=millis();
  if(uploadBatch.expired(now)||(uploadBatch.active&&!background&&!uploadBatch.canStart(now))){
    uploadBatch.end(now,localupload::Reason::Timeout);backgroundDeferred=true;backgroundNext=now+60000;
    if(background&&backgroundBatch)background->cancel=true;
    if(!background)return;
  }
  if(background){if(!allowed||(backgroundBatch&&!uploadBatch.active)){
      // A temporary STA loss is not a user/alarm cancellation. Main cancels
      // the volatile batch on genuine safety preemption before this call.
      if(!allowed&&backgroundBatch&&uploadBatch.active&&uploadBatch.explicitClose)backgroundLinkCancelled=true;
      if(!background->done)background->cancel=true;
    }if(!background->done)return;
    if(background->removeMemory)DIAG_PRINTF("[LOCAL_DELETE] finished ok=%u state=%u failures=%u\n",unsigned(background->success),unsigned(background->deletion.state),unsigned(background->deletion.failures));else DIAG_PRINTF("[LOCAL_SYNC] finished ok=%u state=%u attempts=%u bytes=%u\n",unsigned(background->success),unsigned(background->syncMeta.state),unsigned(background->syncMeta.attempts),unsigned(background->uploaded.load()));const bool persisted=background->localPersisted;const bool success=background->success;const bool hard=background->foregroundHardFailure;const bool cancelled=background->cancel.load();const unsigned finishedSlot=unsigned(background->slot);const bool renewed=background->retryRenewed;auto failure=background->foregroundReason;
    if(failure==localupload::Reason::None)failure=hard?localupload::Reason::Rejected:(now-background->networkStart>=150000?localupload::Reason::Timeout:localupload::Reason::Network);
    if(!persisted)failure=localupload::Reason::Pending;
    const auto phase=background->phase.load();const auto sent=background->uploaded.load(),total=background->bytes;
    const auto verify=background->localVerify;
    delete background;background=nullptr;
    const bool terminal=persisted&&localmem::finishRemoteRun();if(!terminal)DIAG_PRINTLN("[LOCAL_SYNC] paused: durable terminal state not confirmed");
    networkLease().release(NetworkOwner::LocalMemory);if(backgroundBatch){
      const auto detail=localupload::workerDetail(persisted,terminal,success,phase==MediaPhase::Associate?localupload::Stage::Associate:phase==MediaPhase::Upload?localupload::Stage::Upload:localupload::Stage::Album,sent,total);
      uploadBatch.detail=detail;
      if(!persisted)switch(verify){
        case localmem::RemoteVerify::Lock:uploadBatch.detail=localupload::Detail::JournalLock;break;
        case localmem::RemoteVerify::Unavailable:uploadBatch.detail=localupload::Detail::JournalUnavailable;break;
        case localmem::RemoteVerify::SyncRead:uploadBatch.detail=localupload::Detail::JournalSyncRead;break;
        case localmem::RemoteVerify::SyncMismatch:uploadBatch.detail=localupload::Detail::JournalSyncMismatch;break;
        case localmem::RemoteVerify::RecordRead:uploadBatch.detail=localupload::Detail::JournalRecordRead;break;
        case localmem::RemoteVerify::RecordState:uploadBatch.detail=localupload::Detail::JournalRecordState;break;
        case localmem::RemoteVerify::RecordAsset:uploadBatch.detail=localupload::Detail::JournalRecordAsset;break;
        default:break;
      }
      if(renewed&&finishedSlot<64)uploadBatch.renewed|=uint64_t(1)<<finishedSlot;
      if(uploadBatch.explicitClose&&terminal&&!success&&!cancelled&&(hard||uploadBatch.attempt>=localupload::kMaxFailures)){if(!hard)++uploadBatch.failures;uploadBatch.skip(now,finishedSlot,failure);}
      else uploadBatch.finish(now,success&&terminal,terminal&&!hard&&(!cancelled||backgroundLinkCancelled),terminal?failure:localupload::Reason::Pending);}backgroundBatch=false;backgroundLinkCancelled=false;
    backgroundDeferred=!success||!terminal;backgroundNext=uploadBatch.active?(success?now:now+localupload::retryDelay(uploadBatch.failures)):now+60000;return;}
  if(localmem::backgroundPaused()){if(uploadBatch.active){uploadBatch.detail=localupload::Detail::Paused;uploadBatch.end(now,localupload::Reason::Pending);}return;}
  if(uploadBatch.active&&!uploadBatch.explicitClose&&!localmem::pendingRemote()){uploadBatch.end(now,uploadBatch.completed>=uploadBatch.total?localupload::Reason::Success:localupload::Reason::Pending);backgroundNext=now+60000;return;}
  if(!allowed||!parked||pending||int32_t(now-backgroundNext)<0||(!uploadBatch.active&&!localmem::pendingRemote()&&!localmem::pendingDeletions()))return;
  if(networkLease().owner()!=NetworkOwner::None)return;
  const auto& time=clock.snapshot();if(!time.valid||time.epochSeconds<1700000000||!clock.wifiConnected()){if(uploadBatch.active)uploadBatch.end(now,localupload::Reason::Network);backgroundDeferred=true;backgroundNext=now+300000;return;}
  const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
  if(heap_caps_get_free_size(caps)<72U*1024U||heap_caps_get_largest_free_block(caps)<34U*1024U){DIAG_PRINTF("[LOCAL_SYNC] deferred memory free=%u largest=%u\n",unsigned(heap_caps_get_free_size(caps)),unsigned(heap_caps_get_largest_free_block(caps)));if(uploadBatch.active)uploadBatch.end(now,localupload::Reason::Memory);backgroundDeferred=true;backgroundNext=now+300000;return;}
  auto photos=storedPhotos();if(!photos.valid){mbedtls_platform_zeroize(&photos,sizeof(photos));if(uploadBatch.active)uploadBatch.end(now,localupload::Reason::Rejected);backgroundDeferred=true;backgroundNext=now+900000;return;}
  char dest[65];destinationDigest(photos,dest);localmem::SyncItem item{};
  unsigned deletionSlot=0;localmem::DeleteMeta deletion{};const bool remove=!uploadBatch.active&&localmem::nextDeletion(uint32_t(time.epochSeconds),dest,deletionSlot,deletion);
  if(!remove&&!localmem::nextRemote(uint32_t(time.epochSeconds),dest,item,uploadBatch.active&&!uploadBatch.explicitClose,uploadBatch.active&&uploadBatch.explicitClose,uploadBatch.skipped)){mbedtls_platform_zeroize(&photos,sizeof(photos));if(uploadBatch.active){uploadBatch.detail=localupload::Detail::NoEligible;uploadBatch.end(now,localupload::Reason::Pending);}backgroundDeferred=false;backgroundNext=now+60000;return;}
  std::unique_ptr<Job> j(new(std::nothrow) Job);if(!j){mbedtls_platform_zeroize(&photos,sizeof(photos));if(uploadBatch.active)uploadBatch.end(now,localupload::Reason::Memory);backgroundDeferred=true;backgroundNext=now+300000;return;}
  j->photos=photos;mbedtls_platform_zeroize(&photos,sizeof(photos));j->media=j->localSync=j->received=true;j->slot=remove?deletionSlot:item.slot;j->removeMemory=remove;j->deletion=deletion;j->syncMeta=item.meta;j->retryRound=uploadBatch.active&&uploadBatch.explicitClose;j->retryRenewAllowed=j->retryRound&&!(uploadBatch.renewed&(uint64_t(1)<<item.slot));j->localEpoch=uint32_t(time.epochSeconds);j->bytes=item.memory.originalBytes;strcpy(j->digest,item.memory.digest);strcpy(j->sha1Hex,item.memory.sha1);strcpy(j->extension,item.memory.kind==1?"jpg":"png");
  if(!remove&&strlen(item.path)>=sizeof(j->path)){if(uploadBatch.active){uploadBatch.detail=localupload::Detail::Path;uploadBatch.end(now,localupload::Reason::Pending);}backgroundDeferred=true;backgroundNext=now+300000;return;}if(!remove)strcpy(j->path,item.path);j->networkStart=now;
  if(!networkLease().acquire(NetworkOwner::LocalMemory)){if(uploadBatch.active){uploadBatch.detail=localupload::Detail::Lease;uploadBatch.end(now,localupload::Reason::Pending);}backgroundDeferred=true;backgroundNext=now+60000;return;}
  if(!localmem::beginRemoteRun(unsigned(j->slot))){networkLease().release(NetworkOwner::LocalMemory);if(uploadBatch.active){uploadBatch.detail=localupload::Detail::RunStart;uploadBatch.end(now,localupload::Reason::Pending);}backgroundDeferred=true;backgroundNext=now+300000;return;}
  // Match the existing NTFY actor: the SDK watches CPU0's idle task. A
  // priority-1 TLS crypto call can starve it for the 5-second WDT window.
  if(xTaskCreatePinnedToCore(worker,"local_memory_sync",12288,j.get(),tskIDLE_PRIORITY,nullptr,0)!=pdPASS){const bool persisted=localmem::finishRemoteRun();networkLease().release(NetworkOwner::LocalMemory);if(uploadBatch.active){if(!persisted)uploadBatch.detail=localupload::Detail::LatchClear;uploadBatch.end(now,persisted?localupload::Reason::Memory:localupload::Reason::Pending);}backgroundDeferred=true;backgroundNext=now+300000;return;}
  j->launched=true;background=j.release();backgroundBatch=uploadBatch.active&&!remove;backgroundLinkCancelled=false;backgroundDeferred=false;if(backgroundBatch)uploadBatch.launched(now);DIAG_PRINTLN(remove?"[LOCAL_DELETE] bounded album removal started":"[LOCAL_SYNC] bounded remote copy started");
}
void PortalServices::prepareLocal(){if(mediaSafe())localmem::recover();}
void PortalServices::anniversaryDate(AnniversaryState* data, TimeService& clock) {
  anniversaryData = data;
  timeService = &clock;
}
void PortalServices::notifications(NtfyClient& client, ntfyconfig::Config* config) {
  notificationsClient = &client;
  notificationsConfig = config;
}
void PortalServices::clockSettings(AlarmService& a,AlarmAudio& o,BrightnessService& b,int (*guard)()){alarmSettingsService=&a;audio=&o;brightness=&b;minutesUntilAlarm=guard;}
bool PortalServices::mediaStart(size_t bytes){
  if(!mediaSafe()||!pending||!pending->media||pending->received||pending->receiving||pending->cancel||bytes!=pending->bytes)return false;
  delete[] response_;response_=nullptr; // previous handshake response is already delivered
  delete[] albums_;albums_=nullptr; // rediscover only on explicit request; preserve TLS heap
  SdArbiter::Guard guard(20);if(!guard){pending->cancelReason="Kartica SD je zasedena.";pending->cancel=true;return false;}
  SD.remove(pending->path);if(!pending->localOriginal&&!pending->localFrame)queueOrphan=false;
  pending->file=SD.open(pending->path,FILE_WRITE);
  if(!pending->file||mbedtls_sha256_starts_ret(&pending->sha,0)||((pending->queueStage||pending->localOriginal)&&mbedtls_sha1_starts_ret(&pending->sha1))){pending->cancelReason="Datoteke na SD ni mogoče pripraviti.";pending->cancel=true;return false;}
  if(!pending->wav&&!pending->localFrame)pending->originalCheck.reset(!strcmp(pending->extension,"jpg")?originalimage::Validator::Kind::Jpeg:originalimage::Validator::Kind::Png);
  pending->receiving=true;pending->phase=MediaPhase::Receiving;mediaResult_="Prejemam datoteko na uro …";return true;
}
bool PortalServices::mediaWrite(const uint8_t* data,size_t n){
  if(!pending||pending->cancel||!pending->receiving||n>pending->bytes-pending->written)return false;
  SdArbiter::Guard guard(20);
  if(!guard||pending->file.write(data,n)!=n||mbedtls_sha256_update_ret(&pending->sha,data,n)||((pending->queueStage||pending->localOriginal)&&mbedtls_sha1_update_ret(&pending->sha1,data,n)))return false;
  if(!pending->wav&&!pending->localFrame)pending->originalCheck.consume(data,n);
  pending->written+=n;return true;
}
void PortalServices::mediaAbort(){
  if(pending&&pending->media&&!pending->launched){pending->cancel=true;pending->cancelReason="Prenos na uro je bil prekinjen (povezava ali kartica SD).";}
}
void PortalServices::mediaFinish(PortalWifi& wifi){
  if(!pending||!pending->receiving||pending->cancel||pending->written!=pending->bytes){mediaAbort();return;}
  Job& j=*pending;SdArbiter::Guard guard(30);if(!guard){mediaAbort();return;}
  j.file.close();j.file=SD.open(j.path,FILE_READ);
  uint8_t first[44]{},last[12]{},digest[32];
  if(!j.file||j.file.size()!=j.bytes||j.file.read(first,44)!=44||mbedtls_sha256_finish_ret(&j.sha,digest)){mediaAbort();return;}
  for(size_t i=0;i<32;i++)snprintf(j.digest+i*2,3,"%02x",digest[i]);
  j.file.seek(j.bytes-12);if(j.file.read(last,12)!=12){mediaAbort();return;}j.file.close();
  bool jpeg=!memcmp(first,"\xff\xd8\xff",3)&&last[10]==255&&last[11]==217;
  bool valid=j.wav?soundlogic::canonicalWav(first,j.bytes):j.localFrame?jpeg:j.originalCheck.valid();
  if(!valid){result_=mediaResult_=j.wav?"Datoteka ni podprta ali je poškodovana.":j.localFrame?"Pomanjšana slika ni veljaven JPEG.":"Izvirnik ni veljavna slika JPG ali PNG.";delete pending;pending=nullptr;return;}
  if(j.localOriginal||j.localFrame){
    bool ok=false;localSlot_=-1;localNeedsFrame_=false;
    if(j.localOriginal){uint8_t h[20];if(!mbedtls_sha1_finish_ret(&j.sha1,h)){digestHex(h,20,j.sha1Hex);const auto& now=timeService->snapshot();unsigned slot=0;bool frame=false;
      ok=localmem::stageOriginal(j.bytes,j.extension,j.digest,j.sha1Hex,localmem::nextDueMonth(now.year,now.month+1,now.day,now.valid),slot,frame);
      if(ok){localSlot_=slot;localNeedsFrame_=frame;}}}
    else{ok=localmem::stageFrame(unsigned(j.slot),j.bytes);if(ok)localSlot_=j.slot;}
    if(!ok)j.preserveStage=true;
    wifi.renew();result_=mediaResult_=ok?(localNeedsFrame_?"Izvirnik je na uri. Čakam pomanjšano sliko.":"Spomin je shranjen na uri. Internet ni potreben."):"Shranjevanje ni potrjeno. Ponovno odpri nastavitve za pregled.";
    delete pending;pending=nullptr;return;
  }
  if(j.queueStage){
    uint8_t h[20];if(mbedtls_sha1_finish_ret(&j.sha1,h)){mediaAbort();return;}digestHex(h,20,j.sha1Hex);
    const int slot=photoqueue::freeSlot(queueManifest);char path[48];if(slot<0){mediaAbort();return;}queuePath(slot,path);
    // Only the known empty/done slot filename may be reclaimed. Never
    // use any returned server identifier as an SD path.
    std::unique_ptr<photoqueue::Manifest> scratch(new(std::nothrow) photoqueue::Manifest(queueManifest));if(!scratch){mediaAbort();return;}
    if(SD.exists(path)&&!SD.remove(path)){mediaAbort();return;}
    auto& next=*scratch;auto& item=next.items[slot];item={};item.state=photoqueue::State::Staging;item.bytes=j.bytes;item.kind=!strcmp(j.extension,"jpg")?1:2;strcpy(item.sha1,j.sha1Hex);strcpy(item.sha256,j.digest);destinationDigest(j.photos,next.destination);
    // Publish a recovery intent before moving the validated original. If
    // power fails anywhere, the next portal can resolve the fixed slot or
    // staging file; no acknowledged item is silently orphaned.
    if(!saveQueue(next)||!SD.rename(stagePath,path)){
      j.preserveStage=true;queueValid=false;result_=mediaResult_="Shranjevanje ni potrjeno. Ponovno odpri nastavitve za pregled vrste.";delete pending;pending=nullptr;return;
    }
    next=queueManifest;next.items[slot].state=photoqueue::State::Queued;
    if(!saveQueue(next)){
      j.preserveStage=true;queueValid=false;result_=mediaResult_="Shranjevanje ni potrjeno. Ponovno odpri nastavitve za pregled vrste.";delete pending;pending=nullptr;return;
    }
    wifi.renew();result_=mediaResult_="Spomin je varno v čakalni vrsti na uri.";delete pending;pending=nullptr;return;
  }
  j.received=true;j.receiving=false;j.stagedAt=millis();j.phase=MediaPhase::Connecting;wifi.renew();
  if(j.wav){
    char id[32],path[96];snprintf(id,sizeof(id),"own_%s_%.8s",j.slug,j.digest);
    bool ok=soundlogic::path(id,"1.0.0",path,sizeof(path));
    // Do not overwrite any previously saved sound, including an unlikely digest collision.
    if(ok&&SD.exists(path))ok=false;
    if(ok){if(audio)audio->pauseSoundIndex();ok=SD.rename(stagePath,path);}
    if(ok&&audio){audio->noteSavedSound(id,"1.0.0");soundPage_=0;}
    result_=mediaResult_=ok?"Melodija je shranjena. Izberi jo na uri ali v nastavitvah.":"Melodija ni bila shranjena (morda že obstaja).";
    delete pending;pending=nullptr;return;
  }
  result_=mediaResult_="Fotografija je na uri. Povezava s telefonom se bo začasno prekinila.";wifi.resetAttempts();
}
bool PortalServices::busy() const { return pending; }
bool PortalServices::mediaActive() const { return pending && pending->media; }
bool PortalServices::mediaNeedsStationOnly(uint32_t now) const {
  return pending&&pending->media&&!pending->wav&&pending->received&&!pending->launched&&!pending->cancel&&now-pending->stagedAt>=1000;
}
bool PortalServices::drained() {
  if (pending && pending->cancel && (!pending->launched || pending->done)) {
    delete pending;
    pending = nullptr;
  }
  return !pending;
}
PortalServices::~PortalServices() {
  if (pending) pending->cancel = true;
  delete[] response_;
  delete[] albums_;
}

void PortalServices::submit(PortalWifi& wifi, char* body) {
  setupportal::Form form;
  if (!form.parse(body, setupportal::kSettingsLimit) || !form.get("op")) return;
  const char* op = form.get("op");
  if (pending) {
    if (!strcmp(op, "cancel")) { wifi.renew(); pending->cancelReason="Prenos si preklical.";pending->cancel = true; }
    return;
  }
  wifi.renew();
  result_ = invalid;
  if(!strcmp(op,"anniversaryPreview")||!strcmp(op,"anniversaryPreviewCancel")){
    const char* confirm=form.get("confirm");
    if(form.count!=2||!confirm||strcmp(confirm,"yes"))return;
    if(!strcmp(op,"anniversaryPreviewCancel")){anniversaryPreviewQueued_=false;result_="Predogled je preklican.";return;}
    if(!anniversaryPreviewAvailable()){result_="Predogled trenutno ni na voljo.";return;}
    anniversaryPreviewQueued_=true;result_="Predogled je pripravljen. Zapri sejo v brskalniku; najprej se končajo redni prenosi.";return;
  }
  if(!strcmp(op,"reviewPhotoRetry")){
    const char* confirm=form.get("confirm"),*id=form.get("id");
    if(form.count!=3||!confirm||strcmp(confirm,"yes")||!id||otaStaged())return;
    const char* reason=retryReviewedLocal(id,true);
    result_=!strcmp(reason,"queued-new-verification")?"Fotografija je pripravljena za nov varen preizkus. Zapri sejo; izvirnik ostane na uri."
      :!strcmp(reason,"destination-or-album-binding")?"Cilj ali prejšnji album ni potrjen. Fotografija ostane na uri."
      :!strcmp(reason,"not-legacy-block")?"To ni staro nejasno blokirano stanje. Fotografijo pustim nespremenjeno."
      :!strcmp(reason,"deletion-intent-present")?"Zabeležen je bil zahtevek za odstranitev. Fotografijo pustim nespremenjeno."
      :!strcmp(reason,"original-or-metadata-integrity")?"Izvirnik ali zapis ni potrjen. Fotografijo pustim nespremenjeno."
      :!strcmp(reason,"durable-write-not-confirmed")?"Shranjevanje ni potrjeno. Osveži in preveri stanje. Zahteve ne ponavljam."
      :"Ponovni preizkus trenutno ni na voljo. Fotografija ostane na uri.";
    return;
  }
  if(!strcmp(op,"localRetry")){
    const char* confirm=form.get("confirm");
    // Owner explicitly resumes only a paused, idle run latch. No metadata or
    // original is changed; fresh checksum/album guards still apply after close.
    if(form.count!=2||background||!confirm||strcmp(confirm,"yes")||!localmem::backgroundPaused()||!soundDeleteAvailable())return;
    if(!localmem::acknowledgeRemotePause()){result_="Varnostnega premora ni mogoče zaključiti. Izvirniki ostanejo na uri.";return;}
    backgroundNext=millis()+60000;result_="Prenos bo po zaprtju seje ponovno varno preveril album.";return;
  }
  if(!strcmp(op,"mediaBegin")){
    unsigned amount;const char* kind=form.get("kind"),*confirm=form.get("confirm"),*ext=form.get("ext");
    mediaKind_=kind&&!strcmp(kind,"wav")?"wav":"photo";localSlot_=-1;localNeedsFrame_=false;
    mediaResult_=result_="Preveri obliko in velikost datoteke.";
    if(!mediaSafe()||!alarmSettingsService||alarmSettingsService->state()!=alarmclock::AlarmState::Armed){mediaResult_=result_="Prenos ni na voljo: bliža se budilka.";return;}
    if(!sdMounted){mediaResult_=result_="Kartica SD ni na voljo.";return;}
    if(otaStaged()){mediaResult_=result_="Najprej prekliči zahtevo za posodobitev.";return;}
    if(!kind||!confirm||strcmp(confirm,"yes")||!ext||!number(form.get("bytes"),46,setupportal::kMediaLimit,amount))return;
    if(freeBytes<uint64_t(amount)+16*1024*1024){mediaResult_=result_="Na kartici SD ni dovolj prostora.";return;}
    std::unique_ptr<Job> j(new(std::nothrow) Job);if(!j){mediaResult_=result_="Premalo pomnilnika za prenos.";return;}
    j->wav=!strcmp(kind,"wav");j->localOriginal=!strcmp(kind,"localOriginal");j->localFrame=!strcmp(kind,"localFrame");
    if(j->wav){if(strcmp(ext,"wav")||amount>soundlogic::kMaxBytes||!copyField(j->slug,form.get("slug"))||!soundlogic::validId(j->slug))return;}
    else if(j->localFrame){unsigned slot;if(strcmp(ext,"jpg")||amount>localmem::kMaxFrame||!number(form.get("slot"),0,localmem::kSlots-1,slot)||!localmem::awaitingFrame(slot))return;j->slot=slot;strcpy(j->path,localmem::kFrameStage);}
    else if(j->localOriginal){if(strcmp(ext,"jpg")&&strcmp(ext,"png"))return;const auto state=localmem::summary();if(!localmem::admit(state,amount,freeBytes)&&!(state.valid&&state.incomplete&&freeBytes>=state.bytes+amount+localmem::kReserve)){mediaResult_=result_="Na uri ni dovolj prostora za spomin.";return;}strcpy(j->path,localmem::kOriginalStage);}
    else if(strcmp(kind,"photo")||(strcmp(ext,"jpg")&&strcmp(ext,"png")))return;
    if(!j->wav&&!j->localOriginal&&!j->localFrame){j->photos=storedPhotos();if(!j->photos.valid||!timeService->snapshot().valid){mediaResult_=result_="Album Immich ali čas ni nastavljen.";return;}}
    if(!copyField(j->extension,ext))return;
    j->queueStage=!j->wav&&!j->localOriginal&&!j->localFrame&&form.get("queue")&&!strcmp(form.get("queue"),"yes");
    if(j->queueStage){char dest[65];destinationDigest(j->photos,dest);if(!queueValid||!photoqueue::admit(queueManifest,amount,freeBytes)||(photoqueue::count(queueManifest)&&strcmp(dest,queueManifest.destination))){mediaResult_=result_="Čakalna vrsta je polna, poškodovana ali ima drug cilj.";return;}}
    j->bytes=amount;j->media=true;pending=j.release();result_=mediaResult_="Pripravljeno za prenos.";return;
  }
  if(!strcmp(op,"queueRun")){
    const char* confirm=form.get("confirm");if(!confirm||strcmp(confirm,"yes")||!queueValid||!mediaSafe()||otaStaged()||!photoqueue::count(queueManifest))return;
    std::unique_ptr<Job> j(new(std::nothrow) Job);if(!j){result_="Premalo pomnilnika.";return;}
    j->photos=storedPhotos();char dest[65];destinationDigest(j->photos,dest);if(!j->photos.valid||strcmp(dest,queueManifest.destination)){result_="Cilj čakalne vrste se je spremenil. Počisti jo samo po pregledu.";return;}
    j->media=j->queueRun=j->received=true;j->stagedAt=millis();j->phase=MediaPhase::Connecting;pending=j.release();wifi.resetAttempts();mediaKind_="photo";result_=mediaResult_="Spomini čakajo na omrežje. Ura bo začasno izključila povezavo s telefonom.";return;
  }
  if(!strcmp(op,"queueDrop")){
    unsigned slot;const char* confirm=form.get("confirm");if(!queueValid||!confirm||strcmp(confirm,"yes")||!number(form.get("slot"),0,photoqueue::kSlots-1,slot))return;
    if(!photoqueue::retained(queueManifest.items[slot]))return;
    std::unique_ptr<photoqueue::Manifest> scratch(new(std::nothrow) photoqueue::Manifest(queueManifest));if(!scratch){result_=storageError;return;}auto& next=*scratch;next.items[slot]={};if(!saveQueue(next)){result_=storageError;return;}char path[48];queuePath(slot,path);SdArbiter::Guard guard(30);if(guard)SD.remove(path);result_="Odstranjena je le kopija na uri.";return;
  }
  if(!strcmp(op,"soundDelete")){
    const char* id=form.get("id"),*version=form.get("version"),*confirm=form.get("confirm");
    if(form.count!=4||!confirm||strcmp(confirm,"yes")||!soundlogic::ownUpload(id,version))return;
    if(!soundDeleteAvailable()){result_="Brisanje trenutno ni na voljo. Ustavi predogled ali počakaj po budilki oziroma prenosu.";return;}
    using R=AlarmAudio::DeleteSoundResult;const auto removed=audio->deleteOwnSound(id,version);
    switch(removed){
      case R::Removed:result_="Melodija je izbrisana.";break;
      case R::RemovedSelected:soundPage_=0;result_="Melodija je izbrisana. Budilka uporablja privzeto melodijo.";break;
      case R::Missing:result_="Melodije ni več na uri.";break;
      case R::SelectionFailed:result_="Privzete melodije ni bilo mogoče shraniti. Melodija ni izbrisana.";break;
      case R::RemoveFailedDefault:soundPage_=0;result_="Izbrisa ni bilo mogoče potrditi. Budilka uporablja privzeto melodijo.";break;
      case R::RemoveFailed:result_="Izbrisa ni bilo mogoče potrditi. Osveži seznam.";break;
      default:result_="Melodije ni mogoče izbrisati.";break;
    }return;
  }
  if(!strcmp(op,"soundsPage")){unsigned index;if(number(form.get("page"),0,12,index)){soundPage_=index;result_="";}return;}
  if(!strcmp(op,"alarm")||!strcmp(op,"soundSelect")||!strcmp(op,"brightness")){
    const char* confirm=form.get("confirm");
    if(!confirm||strcmp(confirm,"yes")||!alarmSettingsService||!audio||alarmSettingsService->state()!=alarmclock::AlarmState::Armed||audio->isPlaying())return;
    if(!strcmp(op,"alarm")){
      unsigned h,m,d,s,e;auto c=alarmSettingsService->config();
      if(!number(form.get("hour"),0,23,h)||!number(form.get("minute"),0,59,m)||
         (m%5&&m!=c.minute)||!number(form.get("days"),1,127,d)||!number(form.get("snooze"),1,60,s)||!number(form.get("enabled"),0,1,e))return;
      c.hour=h;c.minute=m;c.daysMask=d;c.snoozeMinutes=s;c.softwareEnabled=e;
      if(rtc&&rtc->volumeKnown())c.volume=rtc->volumePercent();
      result_=alarmSettingsService->applyConfig(c)?saved:storageError;
    }else if(!strcmp(op,"brightness")){
      unsigned v;if(!brightness||!number(form.get("value"),10,255,v))return;
      if(storage::saveBrightness(v)){brightness->set(v);result_=saved;}else result_=storageError;
    }else{
      const char* id=form.get("id"),*version=form.get("version");
      if(id&&version)result_=audio->selectSound(id,version)?saved:storageError;
    }return;
  }
  if (!strcmp(op,"otaCancel")) {
    if (form.count != 1) return;
    otaAction_ = portalota::Action::None;
    result_ = "Zahteva za posodobitev je preklicana.";
    return;
  }
  if (otaStaged()) {
    result_ = "Najprej zapri sejo v brskalniku ali prekliči zahtevo OTA.";
    return;
  }
  if(!strcmp(op,"otaAuto")){
    const char* enable=form.get("enabled"),*confirm=form.get("confirm");
    if(form.count!=3||!confirm||strcmp(confirm,"yes")||!enable||(strcmp(enable,"0")&&strcmp(enable,"1"))||!ota||!ota->canQueuePortalRequest())return;
    result_=storage::setAutoOtaEnabled(!strcmp(enable,"1"))?saved:storageError;return;
  }
  if (!strcmp(op,"otaCheck") || !strcmp(op,"otaInstall")) {
    const char* confirm = form.get("confirm");
    const char* repo = form.get("repo");
    if (form.count != 3 || !confirm || strcmp(confirm,"yes") || !repo ||
        !ota || !ota->canQueuePortalRequest() || strcmp(repo,ota->repository())) {
      result_ = "Preveri shranjeni repozitorij in stanje posodobitev.";
      return;
    }
    otaAction_ = !strcmp(op,"otaInstall") ? portalota::Action::Install :
                                           portalota::Action::Check;
    result_ = "Zahteva je pripravljena. Za začetek pritisni Zapri sejo v brskalniku.";
    return;
  }
  if (!strcmp(op,"ota")) {
    if (ota && form.get("confirm") && !strcmp(form.get("confirm"),"yes") &&
        ota->setRepository(form.get("repo"))) result_ = saved;
    else result_ = "Preveri repozitorij. Shranjevanje ni uspelo.";
    return;
  }

  std::unique_ptr<Job> job(new (std::nothrow) Job);
  if (!job) return;
  if (!strcmp(op,"ntfy") || !strcmp(op,"ntfyTest")) {
    job->save = !strcmp(op,"ntfy");
    if (!prepareNotifications(*job,form)) return;
    result_ = "Povezujem se …";
    wifi.resetAttempts();
    pending = job.release();
    return;
  }
  job->list = !strcmp(op, "albums");
  job->save = !strcmp(op, "photos");
  if (!job->list && !job->save && strcmp(op, "probe")) return;
  const char* key = form.get("key");
  const char* page = form.get("page");
  if (!key || !page || !*page || strlen(page)>2 || strspn(page,"0123456789")!=strlen(page) ||
      !copyField(job->photos.baseUrl, form.get("url"))) return;
  job->page = atoi(page);
  auto old = storedPhotos();
  job->photos.publicRoots = !old.valid || strcmp(old.baseUrl,job->photos.baseUrl) || old.publicRoots;
  if (!*key) {
    if (!old.valid || strcmp(old.baseUrl, job->photos.baseUrl)) {
      result_ = "Za nov strežnik vnesi nov ključ.";
      return;
    }
    strcpy(job->photos.apiKey, old.apiKey);
  } else if (!copyField(job->photos.apiKey, key)) return;
  mbedtls_platform_zeroize(&old, sizeof(old));
  strcpy(job->photos.album, immichconfig::kAlbum);
  if (!job->list && (!copyField(job->photos.albumId, form.get("album")) ||
                     !immichconfig::validAlbumId(job->photos.albumId))) return;
  if (!encodePhotos(job->photos, false)) return;
  delete[] albums_;
  albums_ = nullptr;
  result_ = "Povezujem se …";
  wifi.resetAttempts();
  pending = job.release();
}

void PortalServices::commitOtaOnClose() {
  // Called only after the explicit browser close response was sent in full.
  // Timeout, physical cancel, alarm preemption, restart and socket failure
  // destroy this session-local intent without dispatching it.
  if (!otaStaged()) return;
  if (ota && ota->queuePortalRequest(otaAction_)) {
    DIAG_PRINTLN("[SETUP] OTA intent transferred after browser close");
  } else DIAG_PRINTLN("[SETUP] OTA intent rejected at close");
  otaAction_ = portalota::Action::None;
}

void PortalServices::tick(PortalWifi& wifi, TimeService& clock, uint32_t now) {
  if (!pending) return;
  Job& job = *pending;
  if(job.media&&!mediaSafe()){job.cancel=true;job.cancelReason="Prenos je prekinjen zaradi budilke."; }
  if (now-job.started >= (job.media?300000:150000) || (job.launched && now-job.networkStart >= (job.media?150000:25000))){
    if(!job.cancelReason)job.cancelReason="Prenos ni končan v dovoljenem času.";job.cancel = true;
  }
  if (job.launched && !job.done) return;
  if(job.media&&!job.received&&!job.cancel){if(!job.receiving&&now-job.started>=15000){job.cancel=true;job.cancelReason="Datoteka ni prispela na uro."; }else return;}
  // Return the SD staging acknowledgement before starting STA in AP+STA
  // mode. Channel migration may interrupt the phone; reconciling is read-only.
  if(job.media&&!job.cancel&&!job.launched&&now-job.stagedAt<1000)return;
  if (job.cancel) result_ = job.mayHaveUploaded ? "Prekinjeno. Preveri Immich; izvirnika ne briši." : job.media ? (job.cancelReason?job.cancelReason:"Prenos je preklican ali je potekel.") : "Preizkus je preklican.";
  else if (!job.launched) {
    if (wifi.exhausted(clock, now)) result_ = "Ni povezave. Preveri shranjena omrežja.";
    else if (!wifi.online()) return;
    else {
      job.networkStart = now;
      if (xTaskCreatePinnedToCore(worker, "setup_check", job.media?12288:10240, &job, 1, nullptr, 0) == pdPASS) {
        job.launched = true;
        result_ = job.media ? "Nalagam spomin …" : "Preverjam dostop …";
        if(job.media)mediaResult_=result_;
        return;
      }
      result_ = "Premalo pomnilnika.";
    }
  } else if(job.media)result_=job.mediaResult?job.mediaResult:failed;
  else if (!job.success) result_ = failed;
  else if (job.ntfy) {
    result_ = !job.save ? "Dostop do prejete pošte je potrjen." :
              saveNotifications(*job.ntfy) ? saved : storageError;
  } else if (job.list) {
    delete[] albums_;albums_=job.albums.release();
    result_ = albums_ ? "Izberi album." : failed;
  } else if (!job.save) result_ = "Album je dostopen.";
  else if (!syncService || syncService->active() || !encodePhotos(job.photos, true))
    result_ = storageError;
  else {
    syncService->reloadSettings(job.photos);
    result_ = saved;
  }
  if(job.media){
    mediaResult_=result_;
#ifdef ARDUINO
    DIAG_PRINTF("[PORTAL_MEDIA] finished ok=%u cancelled=%u uploaded=%u bytes=%u heap=%u largest=%u\n",unsigned(job.success),unsigned(job.cancel.load()),unsigned(job.uploaded.load()),unsigned(job.bytes),ESP.getFreeHeap(),ESP.getMaxAllocHeap());
#endif
  }
  const bool wasMedia=job.media;
  delete pending;
  pending = nullptr;
  if(wasMedia)wifi.releaseMediaStation();
}

namespace {
bool safeRemoteFrame(const char* name){if(!name||strlen(name)!=14||memcmp(name,"photo_",6)||strcmp(name+10,".jpg"))return false;for(unsigned i=6;i<10;i++)if(name[i]<'0'||name[i]>'9')return false;return true;}
// Current generation may be pinned to previous during journal recovery.
bool remoteFrame(const char* filename,char* path,size_t size){if(!safeRemoteFrame(filename))return false;const bool previous=!strcmp(PhotoService::committedStatePath(),"/clock/immich_sync.prev");const int n=snprintf(path,size,previous?"/clock/photos_prev/%s":"/clock/photos/%s",filename);return n>0&&size_t(n)<size;}
bool mapped(const char* id,const char ids[][37],unsigned count){for(unsigned i=0;i<count;i++)if(!strcmp(id,ids[i]))return true;return false;}
}
const char* PortalServices::gallery(char* body){
  setupportal::Form form;unsigned page;if(busy()||!mediaSafe()||!sdMounted||!form.parse(body,setupportal::kBodyLimit)||!number(form.get("page"),0,64,page))return "{}";
  const char* section=form.get("section");const bool legacy=!section,prepared=section&&!strcmp(section,"prepared");if(!legacy&&!prepared&&strcmp(section,"active"))return "{}";
  SdArbiter::Guard guard(30);if(!guard)return "{}";
  StaticJsonDocument<1024> doc;doc["page"]=page;doc["section"]=legacy?"all":prepared?"prepared":"active";auto rows=doc.createNestedArray("rows");constexpr unsigned per=6;const unsigned start=page*per;unsigned seen=0;bool more=false;
  const unsigned locals=legacy?localmem::summary().ready:localmem::galleryCount(prepared);for(unsigned i=0;i<locals;i++){if(seen>=start&&rows.size()<per){char id[40];const char* status;const bool ok=legacy?localmem::galleryItem(i,id,status):localmem::galleryItem(i,prepared,id,status);if(ok){auto row=rows.createNestedArray();row.add(String(id));row.add("local");row.add(status);}}else if(seen>=start+per){more=true;break;}++seen;}
  if(!more&&!prepared){char mappings[localmem::kSlots][37];const unsigned mappedCount=localmem::remoteMappings(mappings,localmem::kSlots);File state=SD.open(PhotoService::committedStatePath(),FILE_READ);StaticJsonDocument<256> entry;
    if(state&&!deserializeJson(entry,state)){for(unsigned scanned=0;scanned<immichsync::kMaxAssets&&state.available();++scanned){entry.clear();if(deserializeJson(entry,state))break;const char* id=entry["id"]|"";char path[64];if(!immichconfig::validAlbumId(id)||localmem::deletionHidden(id)||mapped(id,mappings,mappedCount)||!remoteFrame(entry["filename"]|"",path,sizeof(path))||!SD.exists(path))continue;
      if(seen++<start)continue;if(rows.size()>=per){more=true;break;}auto row=rows.createNestedArray();row.add(String(id));row.add("immich");row.add("V albumu");}}if(state)state.close();}
  doc["more"]=more;if(doc.overflowed()||measureJson(doc)>=sizeof(gallery_))return "{}";serializeJson(doc,gallery_,sizeof(gallery_));return gallery_;
}
bool PortalServices::thumbnail(char* body,char* path,size_t capacity){
  setupportal::Form form;if(busy()||!mediaSafe()||!sdMounted||!form.parse(body,setupportal::kBodyLimit))return false;const char* id=form.get("id");if(!id||localmem::deletionHidden(id))return false;
  if(localmem::isLocalId(id))return localmem::pathForId(id,path,capacity);
  if(!immichconfig::validAlbumId(id))return false;SdArbiter::Guard guard(30);if(!guard)return false;
  File state=SD.open(PhotoService::committedStatePath(),FILE_READ);StaticJsonDocument<256> entry;if(!state||deserializeJson(entry,state))return false;
  for(unsigned scanned=0;scanned<immichsync::kMaxAssets&&state.available();++scanned){entry.clear();if(deserializeJson(entry,state))break;if(!strcmp(entry["id"]|"",id)){const bool ok=remoteFrame(entry["filename"]|"",path,capacity)&&SD.exists(path);state.close();return ok;}}state.close();return false;
}
const char* PortalServices::deletePhoto(char* body){
  setupportal::Form form;if(busy()||background||otaStaged()||!mediaSafe()||!sdMounted||!form.parse(body,setupportal::kBodyLimit)||form.count!=2||strcmp(form.get("confirm")?form.get("confirm"):"","yes"))return "{\"ok\":false}";
  const char* id=form.get("id");if(!id||localmem::deletionHidden(id))return "{\"ok\":false}";
  auto photos=storedPhotos();char dest[65]{};if(photos.valid)destinationDigest(photos,dest);bool queued=false,ok=false;
  if(localmem::isLocalId(id))ok=localmem::requestLocalDeletion(id,dest,photos.albumId,queued);
  else if(photos.valid&&(!photos.albumId[0]||immichconfig::validAlbumId(photos.albumId))&&immichconfig::validAlbumId(id)&&!localmem::remoteMapped(id)){
    // The UUID must exist in the exact displayed cache, not arbitrary input.
    SdArbiter::Guard guard(30);File state;if(guard)state=SD.open(PhotoService::committedStatePath(),FILE_READ);StaticJsonDocument<256> entry;
    if(state&&!deserializeJson(entry,state)){const uint16_t expected=entry["records"]|0;bool present=false;
      if(!ImmichSyncService::completeCachedMembership(PhotoService::committedStatePath(),expected,id,present)||!present){state.close();mbedtls_platform_zeroize(&photos,sizeof(photos));return "{\"ok\":false}";}
      for(unsigned n=0;n<immichsync::kMaxAssets&&state.available();++n){entry.clear();if(deserializeJson(entry,state))break;if(!strcmp(entry["id"]|"",id)){char path[64];if(remoteFrame(entry["filename"]|"",path,sizeof(path))&&SD.exists(path))ok=queued=localmem::requestRemoteDeletion(id,dest,photos.albumId);break;}}}
  }
  mbedtls_platform_zeroize(&photos,sizeof(photos));if(!ok&&!localmem::deletionSpaceAvailable(localmem::isLocalId(id)))return "{\"ok\":false,\"full\":true}";return ok?(queued?"{\"ok\":true,\"pending\":true}":"{\"ok\":true,\"pending\":false}"):"{\"ok\":false}";
}
bool PortalServices::anniversaryPreviewAvailable() const {
  return anniversaryData&&sdMounted&&!anniversaryData->pending()&&!anniversaryData->invitationReady()&&soundDeleteAvailable();
}
bool PortalServices::soundDeleteAvailable() const {
  return soundPreviewAvailable()&&!background&&networkLease().owner()==NetworkOwner::Setup;
}
bool PortalServices::soundPreviewAvailable() const {
  return !busy() && !otaStaged() && sdMounted && mediaSafe() && alarmSettingsService &&
      alarmSettingsService->state()==alarmclock::AlarmState::Armed && audio && !audio->isPlaying();
}
bool PortalServices::soundPreviewPath(char* body,char* path,size_t capacity){
  setupportal::Form form;if(!soundPreviewAvailable()||!form.parse(body,setupportal::kBodyLimit)||form.count!=2)return false;
  const char* id=form.get("id"),*version=form.get("version");soundlogic::Choice choice{};
  if(!id||!version||strlen(id)>=sizeof(choice.id)||strlen(version)>=sizeof(choice.version))return false;
  if(!strcmp(id,"default")){if(*version)return false;constexpr char original[]="/clock/audio/alarm.wav";if(sizeof(original)>capacity)return false;strcpy(path,original);}
  else if(!soundlogic::path(id,version,path,capacity))return false;
  strcpy(choice.id,id);strcpy(choice.version,version);return audio->soundInstalled(choice);
}
const char* PortalServices::describeProgress(const PortalWifi& wifi,unsigned seconds,bool extend,bool finishing){
  StaticJsonDocument<512> doc;
  describeBattery(doc);
  doc["token"]=wifi.token;doc["remaining"]=seconds;doc["canExtend"]=extend;doc["finishing"]=finishing;
  doc["busy"]=mediaActive();doc["kind"]=mediaKind_;doc["result"]=mediaResult_;doc["online"]=wifi.online();if(localSlot_>=0){doc["localSlot"]=localSlot_;doc["localNeedsFrame"]=localNeedsFrame_;}
  if(mediaActive()){
    auto& j=*pending;
    const auto phase=j.phase.load();
    doc["stage"]=phase==MediaPhase::Ready?"ready":phase==MediaPhase::Receiving?"receiving":phase==MediaPhase::Connecting?"wifi":phase==MediaPhase::Album?"album":phase==MediaPhase::Upload?"upload":"associate";
    doc["bytes"]=j.bytes;
    doc["received"]=j.written;
    doc["sent"]=j.uploaded.load();
  }
  if(doc.overflowed()||measureJson(doc)>=sizeof(progress_))return "{}";
  serializeJson(doc,progress_,sizeof(progress_));return progress_;
}

const char* PortalServices::describe(const PortalWifi& wifi) {
  auto photos = storedPhotos();
  DynamicJsonDocument doc(4096);
  describeBattery(doc);
  doc["token"] = wifi.token;
  doc["busy"] = busy();
  doc["mediaReady"] = pending&&pending->media&&!pending->receiving&&!pending->received&&!pending->cancel;
  const bool safe=mediaSafe()&&alarmSettingsService&&alarmSettingsService->state()==alarmclock::AlarmState::Armed;
  const bool ready=safe&&sdMounted&&!otaStaged()&&freeBytes>16*1024*1024;
  const auto local=localmem::summary();doc["deletePending"]=localmem::pendingDeletions();doc["deleteBlocked"]=localmem::blockedDeletions();doc["localBackground"]=!localmem::backgroundPaused();doc["localRetryAllowed"]=localmem::backgroundPaused()&&soundDeleteAvailable();doc["localLastDetail"]=localupload::detailLabel(uploadBatch.detail);doc["localUpload"]=ready&&local.valid;doc["localReady"]=local.ready;doc["localBlocked"]=localmem::remoteSummary().blocked;doc["localPrepared"]=localmem::galleryCount(true);doc["localIncomplete"]=local.incomplete;doc["localDamaged"]=local.damaged;doc["localBytes"]=unsigned(local.bytes>>20);
  doc["photoUpload"] = ready&&photos.valid&&timeService->snapshot().valid;
  doc["queueValid"]=queueValid;doc["queueOrphan"]=queueOrphan;doc["queueCount"]=photoqueue::count(queueManifest);doc["queueBytes"]=photoqueue::bytes(queueManifest);
  auto queued=doc.createNestedArray("queue");for(unsigned i=0;i<photoqueue::kSlots;i++){const auto& item=queueManifest.items[i];if(item.state==photoqueue::State::Empty)continue;auto row=queued.createNestedArray();row.add(i);row.add(photoqueue::label(item.state));row.add(item.bytes);row.add(item.attempts);row.add(photoqueue::retained(item));}
  doc["wavUpload"] = ready;
  doc["soundDelete"] = soundDeleteAvailable();
  doc["anniversaryPreview"] = anniversaryPreviewAvailable();doc["anniversaryPreviewQueued"] = anniversaryPreviewQueued_;
  doc["mediaBlock"] = !safe ? "Prenos ni na voljo 15 minut pred budilko ali med zvonjenjem." : !sdMounted ? "Kartica SD ni na voljo." : otaStaged() ? "Najprej prekliči posodobitev." : freeBytes<=16*1024*1024 ? "Na kartici ni dovolj prostora." : "";
  doc["photoBlock"] = !photos.valid ? "Album Immich ni nastavljen." : !timeService->snapshot().valid ? "Ura še nima veljavnega časa." : "";
  if(alarmSettingsService){
    const auto c=alarmSettingsService->config();JsonObject a=doc.createNestedObject("alarm");
    a["hour"]=c.hour;a["minute"]=c.minute;a["days"]=c.daysMask;a["snooze"]=c.snoozeMinutes;a["enabled"]=c.softwareEnabled;
    a["volume"]=rtc&&rtc->volumeKnown()?rtc->volumePercent():c.volume;
  }
  if(brightness)doc["brightness"]=brightness->value();
  if(audio&&!pending){
    auto selected=audio->selectedSoundChoice();doc["selectedId"]=String(selected.id);doc["selectedVersion"]=String(selected.version);
    soundlogic::Choice choices[12];bool truncated=false;size_t total=0;
    auto n=audio->listSoundsPage(choices,12,soundPage_*12,total,truncated);
    if(!n&&soundPage_&&total){soundPage_=(total-1)/12;n=audio->listSoundsPage(choices,12,soundPage_*12,total,truncated);}
    auto rows=doc.createNestedArray("sounds");
    for(size_t i=0;i<n;++i){auto row=rows.createNestedArray();row.add(String(choices[i].id));row.add(String(choices[i].version));
      const char* name=AlarmAudio::soundDisplayName(choices[i].id);char own[32];if(!name&&soundlogic::ownDisplayName(choices[i].id,own,sizeof(own)))name=own;row.add(String(name?name:choices[i].id));}
    doc["soundsPage"]=soundPage_;doc["soundsMore"]=total>(soundPage_+1)*12;doc["soundsLimited"]=truncated;doc["soundsScanning"]=audio->soundIndexScanning();
  }
  doc["result"] = result_;
  doc["url"] = photos.baseUrl;
  doc["album"] = photos.albumId;
  doc["name"] = photos.album;
  doc["version"] = MATEJA_CLOCK_VERSION;
  doc["resetReason"] = unsigned(esp_reset_reason());
#ifdef MATEJA_BETA_REVISION
  doc["revision"] = MATEJA_BETA_REVISION;
#endif
  if (ota) {
    doc["repo"] = ota->repository();
    doc["ota"] = ota->status();
    doc["available"] = ota->available();
    doc["otaError"] = ota->error();
    doc["otaAllowed"] = ota->canQueuePortalRequest();
    doc["otaAuto"] = storage::autoOtaEnabled();
    doc["otaStaged"] = otaAction_ == portalota::Action::Install ? "install" :
                       otaAction_ == portalota::Action::Check ? "check" : "";
  }
  if (notificationsConfig) {
    doc["server"] = notificationsConfig->baseUrl;
    doc["topics"] = notificationsConfig->valid;
    doc["bearer"] = bool(*notificationsConfig->accessToken);
    doc["custom"] = bool(*notificationsConfig->caCert);
  }
  doc["sync"] = !syncService ? "Ni na voljo" : syncService->active() ? "Aktivno" :
                syncService->pending() ? "Čaka" : "Miruje";
  doc["time"] = !timeService->snapshot().valid ? "Neveljaven" :
                timeService->source() == timesource::Source::kRtc ? "Veljaven · RTC" :
                timeService->source() == timesource::Source::kNtp ? "Veljaven · sistem (NTP)" : "Neznan";
  doc["rtc"] = !rtc || !rtc->connected() ? "Ni povezave" :
               !rtc->protocolCompatible() ? "Nezdružljiv protokol" :
               rtc->rtcValid() ? "Veljaven" :
               strcmp(rtc->syncStatus(), "retry") == 0 ? "Neveljaven · ponovni poskus" :
               (strcmp(rtc->syncStatus(), "pending") == 0 ||
                strcmp(rtc->syncStatus(), "verifying") == 0) ? "Neveljaven · usklajevanje" :
               "Neveljaven · čaka na čas";
  doc["sd"] = sdMounted;
  doc["capacity"] = unsigned(totalBytes >> 20);
  doc["free"] = unsigned(freeBytes >> 20);
  doc["ram"] = ESP.getFreeHeap()/1024;
  doc["online"] = wifi.online();
  doc["previous"] = priorNtfy;
  doc["notifyError"] = notificationsClient && notificationsClient->lastSyncFailed();
  if (syncService) {
    doc["syncError"] = syncService->syncError();
    if (syncService->lastSuccessMs())
      doc["ago"] = (millis()-syncService->lastSuccessMs())/1000;
  }
  if (albums_) doc["albums"] = serialized(static_cast<const char*>(albums_));
  delete[] response_;
  response_ = nullptr;
  size_t n = measureJson(doc);
  if (!doc.overflowed() && n <= 6144) response_ = new (std::nothrow) char[n+1];
  if (response_) serializeJson(doc, response_, n+1);
  mbedtls_platform_zeroize(&photos, sizeof(photos));
  return response_ ? response_ : "{}";
}

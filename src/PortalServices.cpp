#include "PortalServices.h"
#include "AnniversaryState.h"
#include "OtaService.h"
#include "RtcLinkService.h"
#include <SD.h>
#include "DeviceStore.h"
#include "ImmichSyncService.h"
#include "OwnedSecureClient.h"
#include "PortalWifi.h"
#include "NtfyClient.h"
#include "NtfyConfig.h"
#include "ntfy_ca_cert.h"
#include <ArduinoJson.h>
#include <atomic>
#include <memory>
#include "RingtoneStore.h"
#include "OwnedHttpClient.h"
#include <mbedtls/sha256.h>

namespace {
extern const uint8_t roots[] asm("_binary_certs_x509_crt_bundle_bin_start");
ImmichSyncService* syncService;
NtfyClient* notificationsClient;
ntfyconfig::Config* notificationsConfig;
AnniversaryState* anniversaryData;
TimeService* timeService;
OtaService* ota;
RtcLinkService* rtc;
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
struct Job {
  std::atomic<bool> cancel{false}, done{false};
  bool launched = false, success = false, list = false, save = false;
  uint32_t started = millis(), networkStart = 0;
  unsigned page = 0;
  immichconfig::Config photos;
  std::unique_ptr<ntfyconfig::Config> ntfy;
  char albums[pageBytes]{};
  enum class ToneOp { None, Catalog, Download } toneOp = ToneOp::None;
  ringtone::Catalog tones;
  ringtone::Entry tone;
  unsigned slot = 0;
  bool interrupted() const { return cancel || millis() - networkStart >= 25000; }
  ~Job() {
    if (ntfy) mbedtls_platform_zeroize(ntfy.get(), sizeof(*ntfy));
    mbedtls_platform_zeroize(&photos, sizeof(photos));
  }
};
Job* pending;

// Immich's album collection is an array, not a paginated endpoint. Decode
// one filtered object at a time and return only the selected window.
struct Body {
  Job& job;
  WiFiClient& input;
  size_t remaining;
  int read() {
    uint32_t start = millis();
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
      if (page.overflowed() || measureJson(page) >= sizeof(job.albums)) return false;
      serializeJson(page, job.albums);
      return true;
    }
  }
  return false;
}

// Fixed HTTPS origin, certificate validation, no user-controlled URL or redirect.
// HTTP/1.0 avoids chunked framing on the raw byte stream.
bool toneRead(Job& job, WiFiClient& stream,uint8_t* dst,size_t count) {
  size_t got=0;
  uint32_t idle=millis();
  while(got<count && !job.interrupted()) {
    int n=stream.available();
    if(n>0) {
      size_t want=count-got;
      if(size_t(n)<want) want=n;
      int r=stream.read(dst+got,want);
      if(r<=0) return false;
      got+=r;idle=millis();
    } else {
      if(!stream.connected() || millis()-idle>=3000) return false;
      delay(2);
    }
  }
  return got==count && !job.interrupted();
}
bool parseTones(Job& job,const char* data,size_t n) {
  DynamicJsonDocument doc(5120);
  if(deserializeJson(doc,data,n) || doc["version"]!=1 || !doc["tones"].is<JsonArray>()) return false;
  JsonArray rows=doc["tones"].as<JsonArray>();
  if(!rows.size() || rows.size()>ringtone::kSlots) return false;
  unsigned i=0;
  for(JsonVariant row:rows) {
    ringtone::Entry entry;
    if(!row["size"].is<uint32_t>() || !copyField(entry.hash,row["sha256"].as<const char*>()) ||
        !copyField(entry.name,row["name"].as<const char*>())) return false;
    entry.size=row["size"].as<uint32_t>();
    if(!entry.valid() || job.tones.find(entry.hash)>=0) return false;
    job.tones.slots[i++]=entry;
  }
  return true;
}
bool downloadTone(Job& job,WiFiClient& input) {
  constexpr size_t chunk=2048;
  std::unique_ptr<uint8_t[]> buffer(new(std::nothrow) uint8_t[chunk]);
  if(!buffer || job.interrupted() || !ringtone::prepare(job.slot)) return false;
  // Stream to an unpublished slot. The original and all installed tones are
  // untouched; cancel/timeout cannot publish or select an incomplete file.
  for(uint32_t pos=0;pos<job.tone.size;) {
    size_t n=job.tone.size-pos; if(n>chunk)n=chunk;
    if(!toneRead(job,input,buffer.get(),n) ||
       (pos==0 && !ringtone::canonicalWav(buffer.get(),n,job.tone.size)) ||
       job.interrupted() || !ringtone::append(job.slot,pos,buffer.get(),n)) return false;
    pos+=n;delay(1);
  }
  // Hash the actual SD readback, not just the network bytes.
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  bool ok=mbedtls_sha256_starts_ret(&sha,0)==0;
  for(uint32_t pos=0;ok && pos<job.tone.size;) {
    size_t n=job.tone.size-pos;if(n>chunk)n=chunk;
    ok=!job.interrupted() && ringtone::readStage(job.slot,pos,buffer.get(),n) &&
        mbedtls_sha256_update_ret(&sha,buffer.get(),n)==0;
    pos+=n;delay(1);
  }
  unsigned char digest[32]{};
  ok=ok && mbedtls_sha256_finish_ret(&sha,digest)==0;
  mbedtls_sha256_free(&sha);
  char hex[65]{};
  for(unsigned i=0;i<32;++i)snprintf(hex+i*2,3,"%02x",digest[i]);
  return ok && !strcmp(hex,job.tone.hash) && !job.interrupted() &&
      ringtone::finish(job.slot,job.tone.size);
}
bool validateTone(Job& job) {
  OwnedSecureClient tls;
  tls.setCACertBundle(roots);
  tls.setHandshakeTimeout(8);
  OwnedHttpClient http;
  http.useHTTP10(true);
  http.setConnectTimeout(5000);
  http.setTimeout(3000);
  char url[256]{};
  if(job.toneOp==Job::ToneOp::Catalog) strcpy(url,ringtone::kCatalogUrl);
  else {
    if(!job.tone.valid())return false;
    int n=snprintf(url,sizeof(url),"%s%s.wav",ringtone::kAssetRoot,job.tone.hash);
    if(n<=0 || size_t(n)>=sizeof(url))return false;
  }
  if(job.interrupted() || !http.begin(tls,url)) return false;
  bool ok=false;
  if(http.GET()==200 && !job.interrupted()) {
    const int size=http.getSize();
    auto* stream=http.getStreamPtr();
    if(stream && job.toneOp==Job::ToneOp::Catalog && size>0 && size<=2048) {
      std::unique_ptr<char[]> data(new(std::nothrow) char[size+1]);
      if(data && toneRead(job,*stream,reinterpret_cast<uint8_t*>(data.get()),size)) {
        data[size]=0;ok=parseTones(job,data.get(),size);
      }
    } else if(stream && job.toneOp==Job::ToneOp::Download && size==int(job.tone.size)) {
      ok=downloadTone(job,*stream);
    }
  }
  http.end();
  return ok;
}

bool validate(Job& job) {
  if(job.toneOp!=Job::ToneOp::None) return validateTone(job);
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

void worker(void* context) {
  Job& job = *static_cast<Job*>(context);
  job.success = validate(job) && !job.interrupted();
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
  const auto state = notificationsClient ? notificationsClient->streamState() :
                                         NtfyClient::StreamState::kIdle;
  priorNtfy = !notificationsConfig || !notificationsConfig->valid ? "Ni nastavljen" :
              state == NtfyClient::StreamState::kConnecting ||
              state == NtfyClient::StreamState::kAwaitHeader ? "Povezovanje" :
              state == NtfyClient::StreamState::kIdle ||
              state == NtfyClient::StreamState::kFinished ? "Ni povezave" : "Povezan";
}
void PortalServices::anniversaryDate(AnniversaryState* data, TimeService& clock) {
  anniversaryData = data;
  timeService = &clock;
}
void PortalServices::notifications(NtfyClient& client, ntfyconfig::Config* config) {
  notificationsClient = &client;
  notificationsConfig = config;
}
bool PortalServices::busy() const { return pending; }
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
    if (!strcmp(op, "cancel")) { wifi.renew(); pending->cancel = true; }
    return;
  }
  wifi.renew();
  result_ = invalid;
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
  if (!strcmp(op,"date")) {
    const char* text = form.get("date");
    const char* confirm = form.get("confirm");
    if (!anniversaryData || !text || strlen(text)!=10 || text[4]!='-' || text[7]!='-' ||
        strspn(text,"0123456789")!=4 || strspn(text+5,"0123456789")!=2 ||
        strspn(text+8,"0123456789")!=2 || !confirm || strcmp(confirm,"yes")) return;
    anniversary::RelationshipDate date(atoi(text),atoi(text+5),atoi(text+8));
    const auto& now = timeService->snapshot();
    const auto today = anniversary::fromLocalSnapshot(now.valid,now.year,now.month,now.day);
    if (anniversary::completedCalendarMonths(date,today)<0) return;
    result_ = anniversaryData->setStart(date) ? saved : storageError;
    return;
  }
  std::unique_ptr<Job> job(new (std::nothrow) Job);
  if (!job) return;
  if (!strcmp(op,"toneSelect")) {
    const char* hash=form.get("hash");
    if(form.count!=2 || !hash) return;
    result_=ringtone::select(!strcmp(hash,"default")?"":hash)?saved:storageError;
    return;
  }
  if (!strcmp(op,"toneCatalog") || !strcmp(op,"toneDownload")) {
    if(!ringtone::available()) { result_="Kartica SD ni na voljo."; return; }
    if(!strcmp(op,"toneCatalog")) {
      if(form.count!=1)return;
      job->toneOp=Job::ToneOp::Catalog;
    } else {
      const char* hash=form.get("hash");
      if(form.count!=2 || !ringtone::validHash(hash)) return;
      const int i=remoteTones_.find(hash);
      if(i<0) { result_="Najprej pridobi katalog.";return; }
      if(ringtone::local().find(hash)>=0) {
        result_=ringtone::select(hash)?saved:storageError;return;
      }
      const int slot=ringtone::local().freeSlot();
      if(slot<0) { result_="Na uri je že šest dodatnih melodij.";return; }
      job->toneOp=Job::ToneOp::Download;
      job->tone=remoteTones_.slots[i];
      job->slot=unsigned(slot);
    }
    result_="Povezujem se z GitHubom …";
    wifi.resetAttempts();
    pending=job.release();
    return;
  }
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
    Serial.println("[SETUP] OTA intent transferred after browser close");
  } else Serial.println("[SETUP] OTA intent rejected at close");
  otaAction_ = portalota::Action::None;
}

void PortalServices::tick(PortalWifi& wifi, TimeService& clock, uint32_t now) {
  if (!pending) return;
  Job& job = *pending;
  if (now-job.started >= 150000 || (job.launched && now-job.networkStart >= 25000))
    job.cancel = true;
  if (job.launched && !job.done) return;
  if (job.cancel) result_ = "Preizkus je preklican.";
  else if (!job.launched) {
    if (wifi.exhausted(clock, now)) result_ = "Ni povezave. Preveri shranjena omrežja.";
    else if (!wifi.online()) return;
    else {
      job.networkStart = now;
      if (xTaskCreatePinnedToCore(worker, "setup_check", 10240, &job, 1, nullptr, 0) == pdPASS) {
        job.launched = true;
        result_ = "Preverjam dostop …";
        return;
      }
      result_ = "Premalo pomnilnika.";
    }
  } else if (!job.success) result_ = failed;
  else if(job.toneOp==Job::ToneOp::Catalog) {
    remoteTones_=job.tones;
    result_="Katalog je pripravljen.";
  } else if(job.toneOp==Job::ToneOp::Download) {
    result_=ringtone::publish(job.slot,job.tone) && ringtone::select(job.tone.hash)
        ? "Melodija je prenesena in izbrana." : storageError;
  } else if (job.ntfy) {
    result_ = !job.save ? "Dostop do prejete pošte je potrjen." :
              saveNotifications(*job.ntfy) ? saved : storageError;
  } else if (job.list) {
    albums_ = new (std::nothrow) char[strlen(job.albums)+1];
    if (albums_) strcpy(albums_, job.albums);
    result_ = albums_ ? "Izberi album." : failed;
  } else if (!job.save) result_ = "Album je dostopen.";
  else if (!syncService || syncService->active() || !encodePhotos(job.photos, true))
    result_ = storageError;
  else {
    syncService->reloadSettings(job.photos);
    result_ = saved;
  }
  delete pending;
  pending = nullptr;
}

const char* PortalServices::describe(const PortalWifi& wifi) {
  auto photos = storedPhotos();
  DynamicJsonDocument doc(3072);
  doc["token"] = wifi.token;
  doc["busy"] = busy();
  doc["result"] = result_;
  doc["toneCurrent"] = ringtone::selectedHash();
  doc["toneName"] = ringtone::selectedName();
  doc["toneSd"] = ringtone::available();
  JsonArray local=doc.createNestedArray("toneLocal");
  JsonArray remote=doc.createNestedArray("toneRemote");
  for(const auto& entry:ringtone::local().slots) if(entry.valid()) {
    JsonArray row=local.createNestedArray();row.add(entry.hash);row.add(entry.name);
  }
  for(const auto& entry:remoteTones_.slots) if(entry.valid()) {
    JsonArray row=remote.createNestedArray();row.add(entry.hash);row.add(entry.name);
    row.add(ringtone::local().find(entry.hash)>=0);
  }
  doc["url"] = photos.baseUrl;
  doc["album"] = photos.albumId;
  doc["name"] = photos.album;
  doc["version"] = MATEJA_CLOCK_VERSION;
#ifdef MATEJA_BETA_REVISION
  doc["revision"] = MATEJA_BETA_REVISION;
#endif
  if (ota) {
    doc["repo"] = ota->repository();
    doc["ota"] = ota->status();
    doc["available"] = ota->available();
    doc["otaError"] = ota->error();
    doc["otaAllowed"] = ota->canQueuePortalRequest();
    doc["otaStaged"] = otaAction_ == portalota::Action::Install ? "install" :
                       otaAction_ == portalota::Action::Check ? "check" : "";
  }
  if (anniversaryData) {
    const auto& d = anniversaryData->relationshipDate();
    char date[16];
    snprintf(date, sizeof(date), "%04d-%02d-%02d", d.year, d.month, d.day);
    doc["date"] = date;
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
               rtc->rtcValid() ? "Veljaven" : "Neveljaven";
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

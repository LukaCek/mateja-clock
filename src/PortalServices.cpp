#include "PortalServices.h"
#include "AnniversaryState.h"
#include "OtaService.h"
#include "DeviceStore.h"
#include "ImmichSyncService.h"
#include "OwnedHttpClient.h"
#include "OwnedSecureClient.h"
#include "PortalWifi.h"
#include "NtfyClient.h"
#include "NtfyConfig.h"
#include "ntfy_ca_cert.h"
#include <ArduinoJson.h>
#include <atomic>
#include <memory>

namespace {
extern const uint8_t roots[] asm("_binary_certs_x509_crt_bundle_bin_start");
ImmichSyncService* syncService;
NtfyClient* notificationsClient;
ntfyconfig::Config* notificationsConfig;
AnniversaryState* anniversaryData;
TimeService* timeService;
OtaService* ota;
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

bool validate(Job& job) {
  OwnedSecureClient tls;
  OwnedHttpClient http;
  if (job.ntfy) tls.setCACert(*job.ntfy->caCert ? job.ntfy->caCert : kMATEJA_NTFY_CA_CERT);
  else tls.setCACertBundle(roots);
  tls.setHandshakeTimeout(8);
  http.setConnectTimeout(5000);
  http.setTimeout(4000);
  http.setReuse(false);
  http.useHTTP10(true);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  char url[256];
  if (job.ntfy) snprintf(url, sizeof(url), "%s/%s/auth", job.ntfy->baseUrl, job.ntfy->inboxTopic);
  else if (job.list) snprintf(url, sizeof(url), "%s/api/albums", job.photos.baseUrl);
  else snprintf(url, sizeof(url), "%s/api/albums/%s?withoutAssets=true",
                job.photos.baseUrl, job.photos.albumId);
  if (!http.begin(tls, url)) return false;
  if (!job.ntfy) http.addHeader("x-api-key", job.photos.apiKey);
  else if (*job.ntfy->accessToken)
    http.addHeader("Authorization", String("Bearer ") + job.ntfy->accessToken);
  if (job.interrupted() || http.GET() != 200 || job.interrupted()) return false;
  auto* stream = http.getStreamPtr();
  if (!stream) return false;
  Body body{job, *stream, 512*1024};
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
  return c.valid = encodeNotifications(c,false);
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
  if (!*key) {
    auto old = storedPhotos();
    if (!old.valid || strcmp(old.baseUrl, job->photos.baseUrl)) {
      result_ = "Za nov strežnik vnesi nov ključ.";
      return;
    }
    strcpy(job->photos.apiKey, old.apiKey);
    mbedtls_platform_zeroize(&old, sizeof(old));
  } else if (!copyField(job->photos.apiKey, key)) return;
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

void PortalServices::tick(PortalWifi& wifi, TimeService& clock, uint32_t now) {
  if (!pending) return;
  Job& job = *pending;
  if (now-job.started >= 150000) job.cancel = true;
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
  else if (job.ntfy) {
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
    syncService->reloadSettings();
    result_ = saved;
  }
  delete pending;
  pending = nullptr;
}

const char* PortalServices::describe(const PortalWifi& wifi) {
  auto photos = storedPhotos();
  DynamicJsonDocument doc(2048);
  doc["token"] = wifi.token;
  doc["busy"] = busy();
  doc["result"] = result_;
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
  }
  if (anniversaryData) {
    const auto& d = anniversaryData->relationshipDate();
    char date[16];
    snprintf(date, sizeof(date), "%04d-%02d-%02d", d.year, d.month, d.day);
    doc["date"] = date;
  }
  if (notificationsConfig) {
    doc["server"] = notificationsConfig->baseUrl;
    doc["inbox"] = notificationsConfig->inboxTopic;
    doc["ack"] = notificationsConfig->ackTopic;
    doc["bearer"] = bool(*notificationsConfig->accessToken);
    doc["custom"] = bool(*notificationsConfig->caCert);
  }
  doc["sync"] = !syncService ? "Ni na voljo" : syncService->active() ? "Aktivno" :
                syncService->pending() ? "Čaka" : "Miruje";
  if (albums_) doc["albums"] = serialized(albums_);
  delete[] response_;
  response_ = nullptr;
  size_t n = measureJson(doc);
  if (!doc.overflowed() && n <= 6144) response_ = new (std::nothrow) char[n+1];
  if (response_) serializeJson(doc, response_, n+1);
  mbedtls_platform_zeroize(&photos, sizeof(photos));
  return response_ ? response_ : "{}";
}

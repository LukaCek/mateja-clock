#include "PortalServices.h"
#include "DeviceStore.h"
#include "ImmichSyncService.h"
#include "OwnedHttpClient.h"
#include "OwnedSecureClient.h"
#include "PortalWifi.h"
#include <ArduinoJson.h>
#include <atomic>
#include <memory>

namespace {
extern const uint8_t roots[] asm("_binary_certs_x509_crt_bundle_bin_start");
ImmichSyncService* syncService;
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
  char albums[pageBytes]{};
  bool interrupted() const { return cancel || millis() - networkStart >= 25000; }
  ~Job() { mbedtls_platform_zeroize(&photos, sizeof(photos)); }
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
  tls.setCACertBundle(roots);
  tls.setHandshakeTimeout(8);
  http.setConnectTimeout(5000);
  http.setTimeout(4000);
  http.setReuse(false);
  http.useHTTP10(true);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  char url[256];
  if (job.list) snprintf(url, sizeof(url), "%s/api/albums", job.photos.baseUrl);
  else snprintf(url, sizeof(url), "%s/api/albums/%s?withoutAssets=true",
                job.photos.baseUrl, job.photos.albumId);
  if (!http.begin(tls, url)) return false;
  http.addHeader("x-api-key", job.photos.apiKey);
  if (job.interrupted() || http.GET() != 200 || job.interrupted()) return false;
  auto* stream = http.getStreamPtr();
  if (!stream) return false;
  Body body{job, *stream, 512*1024};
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
  std::unique_ptr<Job> job(new (std::nothrow) Job);
  if (!job) return;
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
  else if (job.list) {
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

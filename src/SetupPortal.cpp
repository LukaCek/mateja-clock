#include "SetupPortal.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_netif.h>
#include <lwip/sockets.h>
#include <mbedtls/platform_util.h>
#include <new>
#include <qrcode.h>

#include "NetworkLease.h"
#include "TimeService.h"
#include "PortalWifi.h"
#include "PortalPage.h"
#include "PortalServices.h"
#include "ClockUi.h"

namespace {
using setupportal::Step;
using setupportal::Route;
constexpr char ssid[] = "MatejaClock-Setup";
constexpr uint16_t bg = 0x1082, warm = 0xFF7B, coral = 0xEBAC;
constexpr uint32_t apAddress = 0xc0a80401;
constexpr char headers[] =
    "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
    "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
    "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; "
    "script-src 'self'; connect-src 'self'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'\r\n\r\n";
constexpr char jsHeaders[] = "HTTP/1.1 200 OK\r\nContent-Type: text/javascript; charset=utf-8\r\n"
    "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n";
constexpr char jsonHeaders[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
    "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n";
constexpr char page[] = R"HTML(<!doctype html><html lang="sl"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Mateja Clock · Nastavitve</title>
<style>
*{box-sizing:border-box}body{margin:0 auto;padding:32px 20px;max-width:520px;
background:#191615;color:#fff4e6;font:16px/1.5 system-ui,sans-serif}
h1,h2,p{margin:0 0 12px}h1{font-size:30px}h2{font-size:18px}
small{color:#ffa48c;letter-spacing:2px}section{border:1px solid #493932;
border-radius:18px;padding:18px;background:#28211f;margin:18px 0}
div{display:flex;justify-content:space-between;padding:9px 0;border-top:1px solid #493932}
p,span{color:#dcc6b9}button{width:100%;padding:14px;border:0;border-radius:14px;
background:#ffa48c;color:#271a16;font:inherit;font-weight:bold}
input:not([type=checkbox]),select,textarea{display:block;width:100%;margin:6px 0 14px;padding:12px;
background:#191615;border:1px solid #816357;color:inherit;font:inherit;border-radius:10px}
button{margin:6px 0}button:disabled{opacity:.5}#networks button,#cancel{background:#473632;color:inherit}
#networks,#networks div{display:block;overflow-wrap:anywhere}#networks button{padding:7px;width:auto;margin-right:8px}
fieldset{border:0;margin:0;padding:0}output{color:#ffa48c;display:block;margin:10px 0}
summary{cursor:pointer;font-size:18px;font-weight:bold}details[open] summary{margin-bottom:14px}
section{overflow-wrap:anywhere}button.secondary{color:inherit;background:#473632}
aside{position:sticky;bottom:0;background:#191615;display:flow-root}
</style><main><small>MATEJA CLOCK</small><h1>Nastavitve</h1>
<p>Začasna povezava z uro. Sejo lahko zapreš tukaj ali na uri.</p>
<section><details><summary>Stanje naprave</summary><div>Različica<b>)HTML" MATEJA_CLOCK_VERSION
    "</b></div><div>Fotografije na uri<b>";
constexpr char footer[] = R"HTML(</b></div><div id="metrics"></div>
<button id="refresh" class="secondary">Osveži stanje</button></details></section>
<section><details open><summary>Wi-Fi <span id="total"></span></summary><p id="connection">Povezujem se z uro …</p>
<p>Preizkus preveri le povezavo in naslov IP. Internet ni potreben. NTFY, Immich in posodobitve med sejo mirujejo.</p>
<div id="networks"></div><button id="add" disabled>Dodaj Wi-Fi omrežje</button>
<form id="edit" hidden autocomplete="off" method="post"><fieldset>
<label>Ime omrežja (SSID)<input id="ssid" required maxlength="32" autocapitalize="off" spellcheck="false"></label>
<label><input id="hidden" type="checkbox"> Skrito omrežje</label>
<label>Geslo<select id="mode"><option value="replace">Novo geslo</option>
<option value="keep">Ohrani obstoječe geslo</option><option value="open">Odprto omrežje brez gesla</option></select></label>
<label id="entry"><input id="password" type="password" autocomplete="new-password" maxlength="64">
<input id="visible" type="checkbox"> Pokaži geslo</label>
<button>Preizkusi in shrani</button><button type="button" id="cancel">Zavrzi spremembe</button>
</fieldset></form><output id="result" aria-live="polite"></output>
<p>Če telefon izgubi povezavo, se ponovno poveži z omrežjem ure in odpri to stran.</p></details></section>
<section><details><summary>Fotografije · Immich</summary>
<p id="photoState"></p>
<label>Strežnik HTTPS<input id="photoUrl" type="url" maxlength="127"></label>
<label>Ključ API<input id="photoKey" type="password" maxlength="255" autocomplete="new-password" placeholder="Prazno: obdrži obstoječi ključ"></label>
<button id="albums" class="secondary">Pridobi albume</button>
<select id="choices" aria-label="Album" hidden></select>
<button id="prev" class="secondary" hidden>Prejšnji albumi</button>
<button id="next" class="secondary" hidden>Naslednji albumi</button>
<label>ID albuma (tudi za ročni vnos)<input id="album" maxlength="36" autocapitalize="off"></label>
<p>Izberi album z 2–128 fotografijami. Shranjevanje ne zamenja fotografij na uri. Sinhronizacija se nadaljuje po koncu seje.</p>
<button id="probe" class="secondary">Preizkusi dostop</button>
<button id="photos">Preveri in shrani album</button></details></section>
<section><details><summary>Sporočila · NTFY</summary>
<label>Strežnik HTTPS<input id="server" maxlength="127" type="url"></label>
<p>Za ohranitev obeh tem na istem strežniku pusti obe polji prazni.</p>
<label>Tema za sporočila<input id="inbox" type="password" autocomplete="new-password" maxlength="64" autocapitalize="off"></label>
<label>Tema za potrdila (prazno = ista tema)<input id="ack" type="password" autocomplete="new-password" maxlength="64" autocapitalize="off"></label>
<p id="security"></p>
<label>Prijava<select id="auth"><option value="keep">Ohrani</option><option value="replace">Nov žeton</option><option value="none">Brez prijave</option></select></label>
<label id="tokenLabel" hidden>Žeton<input id="bearer" type="password" maxlength="128" autocomplete="new-password"></label>
<label>Potrdilo CA<select id="ca"><option value="keep">Ohrani</option><option value="default">Privzeto potrdilo ure</option><option value="custom">Novo potrdilo PEM</option></select></label>
<label id="pemLabel" hidden>Javno potrdilo CA<textarea id="pem" maxlength="2048"></textarea></label>
<p>Ob menjavi strežnika ali potrdila znova vnesi žeton. Nova pot za sporočila začne veljati od spremembe. Stara sporočila ostanejo brez preusmerjanja potrdil.</p>
<p>Preizkus preveri branje. Ne pošlje sporočila in ne preveri pravic za pošiljanje.</p>
<button id="ntfyTest" class="secondary">Preizkusi branje</button>
<button id="ntfy">Preveri in shrani NTFY</button></details></section>
<section><details><summary>Obletnica</summary>
<label>Začetek zveze<input id="date" type="date" min="2000-01-01"></label>
<p>Trajanje zveze se šteje v dopolnjenih mesecih od tega datuma. Osvežitev ostane 11. v mesecu. Pretekli spomini in oznake ogleda se ohranijo.</p>
<button id="saveDate">Shrani datum</button></details></section>
<section><details><summary>Posodobitve · OTA</summary>
<p id="build"></p><p id="update"></p>
<label>Repozitorij GitHub<input id="repo" placeholder="lastnik/projekt" maxlength="95" autocapitalize="off"></label>
<p>Uporabi le zaupanja vreden vir. Shranjevanje preveri obliko naslova, ne prenese ali namesti posodobitve.</p>
<button id="saveRepo">Shrani repozitorij</button>
<p>Preverjanje ali namestitev se začne šele, ko zapreš sejo v brskalniku in se ura znova poveže z Wi-Fi. Med budilko se ne začne.</p>
<button id="otaCheck" class="secondary" disabled>Preveri posodobitve</button>
<button id="otaInstall" disabled>Namesti najnovejšo posodobitev</button>
<p id="otaIntent" aria-live="polite"></p>
<button id="otaCancel" class="secondary" hidden>Prekliči zahtevo OTA</button></details></section>
<aside><output id="feedback" aria-live="polite"></output><button id="abort" hidden>Prekliči preizkus</button></aside>
<script src="/app.js" defer></script>
<form action="/close" method="post"><button>Zapri sejo</button></form></main></html>)HTML";
constexpr char redirect[] = "HTTP/1.1 302 Found\r\nLocation: http://192.168.4.1/\r\n"
                            "Cache-Control: no-store\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
constexpr char closed[] = "<meta charset=utf-8><title>Mateja Clock</title>Seja je zaprta.";
constexpr char closedOta[] = "<meta charset=utf-8><title>Mateja Clock</title>Seja je zaprta. Ura bo po ponovni povezavi z Wi-Fi poskusila izvesti zahtevo OTA. Za rezultat ponovno odpri nastavitve.";
constexpr char reject[] = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";

void memory(const char* stage) {
  Serial.printf("[SETUP] %s heap=%u largest=%u loop=%u\n", stage,
                ESP.getFreeHeap(), ESP.getMaxAllocHeap(),
                unsigned(uxTaskGetStackHighWaterMark(nullptr)));
}

void label(U8G2_FOR_ADAFRUIT_GFX& text, const char* value, int x, int y,
           const uint8_t* font = u8g2_font_helvB12_te, uint16_t color = warm) {
  text.setFont(font);
  text.setFontMode(1);
  text.setForegroundColor(color);
  text.setBackgroundColor(bg);
  text.drawUTF8(x - text.getUTF8Width(value) / 2, y, value);
}

// Explicitly pair the dark glyphs with the actual light button background.
void controlLabel(U8G2_FOR_ADAFRUIT_GFX& t, const char* s, int cx, int cy) {
  clockui::font(t, u8g2_font_helvB14_te, clockui::background, clockui::rose);
  clockui::center(t, cx, cy+6, s);
}
void cancelButton(Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t) {
  d.fillRoundRect(181, 190, 130, 42, 9, clockui::rose);
  controlLabel(t, "Zapri", 246, 211);
}

// The SDK callback runs synchronously on the caller's stack. Never use
// the default console callback: the QR encodes the one-session password.
Adafruit_GFX* qrDisplay = nullptr;
void paintQr(esp_qrcode_handle_t qr) {
  const int n = esp_qrcode_get_size(qr);
  const int scale = 164 / (n + 8);
  const int side = (n + 8) * scale;
  const int x = 89 - side / 2, y = 135 - side / 2;
  qrDisplay->fillRect(x, y, side, side, 0xffff);
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i)
      if (esp_qrcode_get_module(qr, i, j))
        qrDisplay->fillRect(x + (4+i)*scale, y + (4+j)*scale, scale, scale, 0);
}

bool startAp(Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t) {
  // Initialize the Arduino network interfaces and RF entropy source in
  // STA mode. Configure WPA2 *before* starting the AP, even on first boot.
  if (!WiFi.mode(WIFI_STA)) return false;
  wifi_config_t config{};
  auto& ap = config.ap;
  std::memcpy(ap.ssid, ssid, sizeof(ssid));
  ap.ssid_len = sizeof(ssid)-1;
  ap.channel = 6;
  ap.max_connection = 1;
  ap.authmode = WIFI_AUTH_WPA2_PSK;
  ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
  ap.beacon_interval = 100;
  constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  esp_fill_random(ap.password, 16);
  for (int i = 0; i < 16; ++i) ap.password[i] = alphabet[ap.password[i] & 31];
  const bool started = esp_wifi_stop() == ESP_OK &&
      esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK &&
      esp_wifi_set_mode(WIFI_MODE_AP) == ESP_OK &&
      esp_wifi_set_config(WIFI_IF_AP, &config) == ESP_OK &&
      esp_wifi_start() == ESP_OK;
  bool ok = false;
  if (started) {
    memory("ap");
    d.fillScreen(bg);
    label(t, "Poveži telefon", 160, 30, u8g2_font_helvB14_te);
    label(t, "Omrežje Wi-Fi", 246, 62, u8g2_font_6x12_te, coral);
    label(t, ssid, 246, 79, u8g2_font_6x12_te);
    label(t, "Geslo", 246, 102, u8g2_font_6x12_te, coral);
    const char* password = reinterpret_cast<const char*>(ap.password);
    label(t, password, 246, 119, u8g2_font_7x13B_tf);
    label(t, "http://192.168.4.1", 246, 145, u8g2_font_6x12_te);
    cancelButton(d, t);
    char wifi[80];
    snprintf(wifi, sizeof(wifi), "WIFI:T:WPA;S:%s;P:%.16s;;", ssid, password);
    esp_qrcode_config_t options{paintQr, 4, ESP_QRCODE_ECC_MED};
    qrDisplay = &d;
    ok = esp_qrcode_generate(&options, wifi) == ESP_OK;
    qrDisplay = nullptr;
    mbedtls_platform_zeroize(wifi, sizeof(wifi));
  }
  mbedtls_platform_zeroize(&config, sizeof(config));
  return ok;
}

void drop(int& fd) {
  if (fd >= 0) ::close(fd);
  fd = -1;
}

bool bindAp(int& fd, int type, uint16_t port) {
  fd = socket(AF_INET, type, 0);
  if (fd < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0) return false;
  // Binding the local address alone is insufficient on a dual-interface host.
  struct ifreq iface{};
  auto* ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!ap || esp_netif_get_netif_impl_name(ap, iface.ifr_name) != ESP_OK ||
      setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, &iface, sizeof(iface))) return false;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(apAddress);
  int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  return bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
}
}  // namespace

struct SetupPortal::Server {
  PortalWifi wifi;
  PortalServices services;
  int listener = -1, dns = -1, client = -1;
  uint32_t accepted = 0;
  size_t used = 0, offset = 0;
  char request[2049 + setupportal::kSettingsLimit]{}, count[8]{};
  const char* chunks[5]{};
  unsigned chunk = 0;
  bool closing = false, awaitingClose = false, closeDelivered = false;

  ~Server() {
    drop(client);
    drop(listener);
    drop(dns);
    mbedtls_platform_zeroize(request, sizeof(request));
  }
  bool begin(uint16_t photos, int previous) {
    wifi.begin(previous);
    snprintf(count, sizeof(count), "%u", unsigned(photos));
    // One Wi-Fi station can open several browser/probe sockets at once.
    // Queue the burst, but keep just one request buffer and response pump.
    if (!bindAp(listener, SOCK_STREAM, 80) || listen(listener, 4)) return false;
    if (!bindAp(dns, SOCK_DGRAM, 53)) drop(dns); // Manual URL always works.
    memory(dns >= 0 ? "http_dns" : "http");
    return true;
  }
  void discovery() {
    if (dns < 0) return;
    uint8_t data[320];
    sockaddr_in peer{};
    socklen_t len = sizeof(peer);
    const int n = recvfrom(dns, data, 300, 0, reinterpret_cast<sockaddr*>(&peer), &len);
    if (n < 17 || (data[2] & 0xf8) || data[4] || data[5] != 1) return;
    int i = 12;
    while (i < n && data[i] && data[i] <= 63) i += data[i] + 1;
    if (i + 5 > n || data[i] || data[i+3] || data[i+4] != 1) return;
    const bool ipv4 = !data[i+1] && data[i+2] == 1;
    data[2] = 0x81;
    data[3] = 0x80;
    memset(data+6, 0, 6);
    i += 5;
    if (ipv4) {
      constexpr uint8_t answer[] = {192,12,0,1,0,1,0,0,0,0,0,4,192,168,4,1};
      data[7] = 1;
      memcpy(data+i, answer, sizeof(answer));
      i += sizeof(answer);
    }
    sendto(dns, data, i, 0, reinterpret_cast<sockaddr*>(&peer), len);
  }
  // At most one DNS datagram and one nonblocking HTTP operation per turn.
  bool serve(uint32_t now, TimeService& clock) {
    if (!closing) {
      wifi.tick(clock, now);
      services.tick(wifi, clock, now);
    }
    discovery();
    if (client < 0) {
      if (closing) return false;
      client = accept(listener, nullptr, nullptr);
      if (client < 0) return errno == EAGAIN || errno == EWOULDBLOCK;
      if (fcntl(client, F_SETFL, O_NONBLOCK) < 0) { drop(client); return true; }
      accepted = now;
      used = chunk = offset = 0;
      chunks[0] = nullptr;
      return true;
    }
    if (now - accepted >= 3000) {
      mbedtls_platform_zeroize(request, sizeof(request));
      drop(client);
      return !closing;
    }
    if (awaitingClose) {
      // send() only queued the response. Keep the AP alive while the
      // browser receives our FIN. A reset, extra data or timeout discards
      // the intent; only an orderly peer close permits the handoff.
      char byte;
      const int n = recv(client, &byte, 1, 0);
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
      closeDelivered = n == 0;
      drop(client);
      return false;
    }
    if (!chunks[chunk]) {
      const int n = recv(client, request + used, sizeof(request)-1-used, 0);
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        // A speculative connection must not block real requests for 3 s.
        // Check recv first: buffered data and fragmented requests retain
        // the full original deadline, as do all responses.
        if (!used && now - accepted >= 500) drop(client);
        return true;
      }
      if (n <= 0 || memchr(request + used, 0, n)) {
        mbedtls_platform_zeroize(request, sizeof(request));
        drop(client);
        return true;
      }
      used += n;
      request[used] = 0;
      char* boundary = strstr(request, "\r\n\r\n");
      if (!boundary && used < 2048) return true;
      const auto route = setupportal::route(request, wifi.token);
      if (route == Route::More) return true;
      if (route == Route::Edit && !services.busy()) wifi.submit(clock, boundary + 4);
      if (route == Route::Configure && !wifi.testing()) services.submit(wifi, boundary + 4);
      mbedtls_platform_zeroize(request, sizeof(request));
      closing = route == Route::Close;
      chunks[0] = route == Route::Redirect ? redirect : route == Route::Reject ? reject : headers;
      chunks[1] = closing ? (services.otaStaged() ? closedOta : closed) :
                            route == Route::Status ? page : nullptr;
      chunks[2] = route == Route::Status ? count : nullptr;
      chunks[3] = footer;
      if (route == Route::Wifi || route == Route::Edit) {
        wifi.describe(clock);
        chunks[0] = jsonHeaders;
        chunks[1] = wifi.json;
      } else if (route == Route::Settings || route == Route::Configure) {
        chunks[0] = jsonHeaders;
        chunks[1] = services.describe(wifi);
      } else if (route == Route::Script) {
        chunks[0] = jsHeaders;
        chunks[1] = portalScript;
      }
      if (route == Route::Status) memory("serving");
      return true;
    }
    const char* data = chunks[chunk] + offset;
    const size_t size = strlen(data);
    const int n = send(client, data, std::min<size_t>(size, 1024), 0);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
    if (n <= 0) drop(client);
    else if (size_t(n) == size) {
      offset = 0;
      if (!chunks[++chunk]) {
        if (closing && shutdown(client, SHUT_WR) == 0) awaitingClose = true;
        else drop(client);
      }
    } else offset += n;
    return true;
  }
};

void SetupPortal::menu(Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t, bool busy, int batteryPercent) {
  d.fillScreen(bg);
  clockui::button(d,8,7,34,30);
  clockui::arrow(d,25,22,false);
  label(t, "Nastavitve", 160, 31, u8g2_font_helvB14_te);
  d.fillRoundRect(16, 54, 288, 54, 10, clockui::rose);
  controlLabel(t, "Nastavi prek telefona", 160, 81);
  clockui::button(d,16,115,92,55);clockui::button(d,114,115,92,55);clockui::button(d,212,115,92,55);
  label(t, u8"Obletnica", 62, 148, u8g2_font_helvR12_te);
  label(t, u8"Posodobitve", 160, 148, u8g2_font_6x12_te);
  label(t, u8"Melodije", 258, 148, u8g2_font_helvR12_te);
  drawnBatteryPercent_ = -2;
  drawnClockState_ = -1;
  updateBattery(d, t, batteryPercent);
  if (busy) label(t, "Trenutno ni na voljo", 160, 222, u8g2_font_6x12_te, coral);
}

void SetupPortal::updateBattery(Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t, int percent) {
  percent = percent >= 0 && percent <= 100 ? percent : -1;
  if (percent == drawnBatteryPercent_) return;
  drawnBatteryPercent_ = percent;
  // Only a small read-only settings card; the photo screen is untouched.
  d.fillRoundRect(16, 179, 288, 33, 8, clockui::panel);
  d.drawRoundRect(16, 179, 288, 33, 8, clockui::border);
  const uint16_t accent = percent < 0 ? clockui::muted : (percent < 15 ? clockui::rose : clockui::sage);
  d.drawRoundRect(29, 190, 18, 11, 2, accent);
  d.fillRect(47, 193, 2, 5, accent);
  if (percent > 0) {
    const int fill = (percent * 14 + 50) / 100;
    if (fill) d.fillRect(31, 192, fill, 7, accent);
  }
  // Match existing menu theme and keep glyph backgrounds correct.
  clockui::font(t, u8g2_font_helvR12_te, clockui::ink, clockui::panel);
  t.drawUTF8(59, 200, "Baterija");
  char value[16] = "Ni podatka";
  if (percent >= 0) snprintf(value, sizeof(value), "~%d%%", percent);
  clockui::font(t, u8g2_font_helvB14_te,
                percent >= 0 && percent < 15 ? clockui::rose : clockui::ink,
                clockui::panel);
  t.drawUTF8(288 - t.getUTF8Width(value), 201, value);
}

void SetupPortal::updateClockStatus(Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t, bool timeValid, bool rtcValid) {
  const int state = !timeValid ? 0 : (rtcValid ? 2 : 1);
  if (state == drawnClockState_) return;
  drawnClockState_ = state;
  d.fillRect(10, 214, 300, 24, bg);
  const char* text = state == 0 ? u8"Čas ni potrjen" : state == 1 ? u8"RTC: ni potrjen · brez Wi-Fi ni zagotovila" : u8"RTC: veljaven čas";
  label(t, text, 160, 230, u8g2_font_6x12_te, state == 2 ? clockui::sage : coral);
}

bool SetupPortal::request(bool ota, bool alarm, bool restart) {
  if (ota || alarm || (resume_ && !restart)) return false;
  if (restart && active()) stop();
  if (!session_.request(millis(), ota, alarm)) return false;
  memory("requested");
  return true;
}

void SetupPortal::printStatus() const {
  const auto left = active() ? session_.seconds(millis()) : 0;
  const bool closing = active() && (cancel_ || !left || (server_ && server_->closing));
  const bool ap = server_ && (WiFi.getMode() & WIFI_AP);
  const char* state = closing ? "closing" : ap ? "serving" : active() ? "waiting" :
                      resume_ ? "cleanup" : "idle";
  Serial.printf("[SETUP_STATUS] state=%s remaining=%u ap=%s clients=%u http=%s\n",
                state, unsigned(left), ap ? WiFi.softAPIP().toString().c_str() : "-",
                ap ? unsigned(WiFi.softAPgetStationNum()) : 0U,
                ap && !closing && server_->listener >= 0 ? "listening" : "off");
}

void SetupPortal::printCredentials() const {
  // Read only the live RAM AP configuration. Never inspect STA profiles.
  wifi_config_t config{};
  if (server_ && !server_->closing && !cancel_ && session_.seconds(millis()) &&
      networkLease().owner() == NetworkOwner::Setup && (WiFi.getMode() & WIFI_AP) &&
      esp_wifi_get_config(WIFI_IF_AP, &config) == ESP_OK &&
      !memcmp(config.ap.ssid, ssid, sizeof(ssid))) {
    Serial.printf("[SETUP_CREDENTIALS] ssid=%s password=%.16s\n", ssid,
                  reinterpret_cast<const char*>(config.ap.password));
  } else Serial.println("[SETUP_CREDENTIALS] unavailable");
  mbedtls_platform_zeroize(&config, sizeof(config));
}

void SetupPortal::stop() {
  delete server_;
  server_ = nullptr;
  if (networkLease().owner() == NetworkOwner::Setup) {
    // Drop AP immediately. Never deinitialize a driver that still has
    // association events queued: Arduino retries its first disconnect even
    // when auto-reconnect is disabled. Driver config is RAM-only.
    if (WiFi.getMode() & WIFI_STA) {
      WiFi.disconnect();
      if (!WiFi.mode(WIFI_STA)) esp_wifi_stop();
      WiFi.disconnect(false, true);
    } else if (!WiFi.mode(WIFI_OFF)) esp_wifi_stop();
    stoppedAt_ = millis();
    if (PortalServices::drained()) networkLease().release(NetworkOwner::Setup);
    resume_ = true;
  }
  Serial.printf("[SETUP] closed elapsed_ms=%u\n", unsigned(millis()-session_.started));
  session_.finish();
  cancel_ = false;
  lastSeconds_ = 0;
  memory("cleanup");
}

void SetupPortal::preempt() {
  if (active()) stop();
}

bool SetupPortal::update(bool ready, bool alarm, TimeService& clock, uint16_t photos,
                         Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t) {
  // Return the TLS lease as soon as the worker exits, including while
  // ringing. Only station restart has to wait for quiet and driver drain.
  if (resume_ && PortalServices::drained()) {
    if (networkLease().owner() == NetworkOwner::Setup)
      networkLease().release(NetworkOwner::Setup);
    if (!alarm && millis() - stoppedAt_ >= 500) {
      if (WiFi.getMode() != WIFI_OFF) WiFi.mode(WIFI_OFF);
      clock.resumeStation();
      resume_ = false;
      memory("station");
    }
  }
  const uint32_t now = millis();
  // A local restart must also drain the previous driver's queued events.
  switch (session_.next(now, ready && !resume_, alarm, cancel_)) {
    case Step::Idle: return false;
    case Step::Wait:
      if (!lastSeconds_) {
        d.fillScreen(bg);
        label(t, "Pripravljam povezavo...", 160, 100);
        cancelButton(d, t);
      }
      break;
    case Step::Start: {
      if (!networkLease().acquire(NetworkOwner::Setup)) break;
      const int previous = clock.wifiConnected() ? clock.profiles().preferred : -1;
      clock.suspendStation();
      if (!startAp(d, t) || !(server_ = new (std::nothrow) Server) ||
          !server_->begin(photos, previous)) {
        stop();
        return true;
      }
      session_.state = Step::Serve;
      lastSeconds_ = 0;
      break;
    }
    case Step::Serve:
      if (!(WiFi.getMode() & WIFI_AP)) {
        stop();
        return true;
      }
      if (!server_->serve(now, clock)) {
        if (server_->closeDelivered) server_->services.commitOtaOnClose();
        stop();
        return true;
      }
      break;
    case Step::Close:
      stop();
      return true;
  }
  const uint32_t seconds = session_.seconds(millis());
  if (seconds != lastSeconds_) {
    lastSeconds_ = seconds;
    char value[12];
    snprintf(value, sizeof(value), "%02u:%02u", unsigned(seconds/60), unsigned(seconds%60));
    d.fillRect(188, 151, 118, 34, bg);
    label(t, value, 246, 176);
  }
  return false;
}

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
:root{color-scheme:light;--paper:#f5f2ee;--surface:#fffdfb;--ink:#302a28;
--muted:#6d625d;--line:#ded7d1;--accent:#8d494e;--accent-hover:#74383d;
--wash:#f3e5e3;--green:#48664d;--radius:9px}
*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;background:var(--paper);color:var(--ink);font:16px/1.5 system-ui,-apple-system,BlinkMacSystemFont,"Segoe UI",sans-serif}
main{max-width:640px;margin:auto;padding:28px 20px 36px}
header{margin-bottom:26px}
.brandline{display:flex;align-items:center;justify-content:space-between;gap:12px;padding-bottom:17px;border-bottom:1px solid var(--line)}
.brand{font:600 24px/1.1 Georgia,serif;letter-spacing:-.7px;color:var(--ink)}
.brand i{font-style:normal;color:var(--accent)}
.brandline a{font-size:13px;font-weight:600;color:var(--muted);text-decoration:none;padding:8px 0}
h1{font-size:28px;line-height:1.2;letter-spacing:-.7px;font-weight:650;margin:25px 0 7px}
h2{font-size:13px;font-weight:650;margin:0 0 10px;color:var(--muted)}
p{margin:0 0 12px;color:var(--muted);overflow-wrap:anywhere}
.intro{max-width:40ch;font-size:15px;margin-bottom:12px}
.session{display:flex;align-items:center;gap:8px;font-size:13px;color:var(--muted);margin:0}
.session:before{content:"";width:8px;height:8px;border-radius:50%;background:#a89484;flex:none}
.session[data-ready="yes"]{color:var(--green)}
.session[data-ready="yes"]:before{background:var(--green)}
.group{background:var(--surface);border:1px solid var(--line);border-radius:var(--radius);overflow:hidden;margin-bottom:23px}
section+section{border-top:1px solid var(--line)}
summary{display:flex;align-items:center;gap:12px;min-height:76px;padding:14px 16px;cursor:pointer;list-style:none}
summary::-webkit-details-marker{display:none}
summary:after{content:"";border-right:1.6px solid var(--muted);border-top:1.6px solid var(--muted);
width:8px;height:8px;transform:rotate(45deg);margin:0 4px 0 auto;flex:none}
details[open]>summary:after{transform:rotate(135deg)}
details[open]>summary{border-bottom:1px solid var(--line)}
.summary-label{display:block;min-width:0;flex:1}
.summary-label strong{display:block;font-size:16px;font-weight:650}
.summary-label small{display:block;font-size:13px;color:var(--muted);margin-top:3px;line-height:1.35}
.symbol{width:24px;height:24px;flex:none;color:var(--accent)}
.symbol svg{width:24px;height:24px;display:block;fill:none;stroke:currentColor;stroke-width:1.6;stroke-linecap:round;stroke-linejoin:round}
.count{font-size:12px;color:var(--muted);white-space:nowrap;font-variant-numeric:tabular-nums}
.content{padding:18px 16px 20px;overflow-wrap:anywhere}
.content>p:last-child{margin-bottom:0}
label{display:block;font-size:14px;font-weight:550;margin:0 0 12px}
input:not([type=checkbox]),select,textarea{display:block;width:100%;min-height:44px;margin:6px 0 0;
padding:10px 11px;background:var(--surface);border:1px solid #bfb3aa;color:var(--ink);
font:400 16px/1.4 system-ui,sans-serif;border-radius:6px}
textarea{min-height:90px;resize:vertical}
input::placeholder{color:#82766e;opacity:1}
input[type=checkbox]{accent-color:var(--accent);width:18px;height:18px;vertical-align:middle;margin:0 7px 0 0}
button{display:block;width:100%;min-height:44px;margin:9px 0 0;padding:10px 13px;border:1px solid transparent;
border-radius:6px;background:var(--accent);color:white;font:600 14px/1.35 system-ui,sans-serif;cursor:pointer}
button:hover:not(:disabled){background:var(--accent-hover)}
button.secondary,#cancel,#networks button{background:transparent;color:var(--ink);border-color:#cfc4bc}
button.secondary:hover:not(:disabled),#cancel:hover:not(:disabled),#networks button:hover:not(:disabled){background:var(--wash)}
button:disabled{opacity:.48;cursor:default}
a:focus-visible,summary:focus-visible,button:focus-visible,input:focus-visible,select:focus-visible,textarea:focus-visible{outline:2px solid var(--accent);outline-offset:3px}
fieldset{border:0;margin:0;padding:0;min-width:0}
#edit{border-top:1px solid var(--line);margin-top:17px;padding-top:16px}
#entry input[type=password],#entry input[type=text]{margin-bottom:10px}
#choices{margin-top:10px}
#networks{margin:12px 0}
.network-row{border-top:1px solid var(--line);padding:11px 0;display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}
.network-name{flex:1;min-width:110px;font-weight:550;overflow-wrap:anywhere}
.network-actions{display:flex;gap:6px;flex-wrap:wrap}
#networks button{width:auto;margin:0;min-height:38px;font-size:13px;padding:7px 10px}
#networks button:last-child{color:var(--accent)}
.metric{display:flex;align-items:baseline;justify-content:space-between;gap:12px;border-bottom:1px solid var(--line);padding:10px 0;margin:0;font-size:14px}
.metric span{color:var(--muted);flex:1}
.metric b{font-weight:550;text-align:right;max-width:58%;overflow-wrap:anywhere}
#metrics .metric:last-child{border-bottom:0}
.note{font-size:13px;color:var(--muted);line-height:1.5;margin:12px 0}
.status{background:var(--paper);border-radius:6px;padding:10px 12px;font-size:14px;color:var(--ink);margin:0 0 14px}
.status:empty,#otaIntent:empty,output:empty{display:none}
output{display:block;color:var(--accent);font-size:14px;font-weight:550;overflow-wrap:anywhere}
#result:not(:empty){margin:12px 0}
#otaIntent:not(:empty){background:var(--wash);padding:10px 12px;border-radius:6px;color:var(--accent);margin-top:12px}
.footer{border-top:1px solid var(--line);padding-top:16px;scroll-margin-top:12px}
.footer p{font-size:13px}
.feedback{position:sticky;bottom:0;background:var(--paper);z-index:2;display:flow-root}
#feedback:not(:empty){border:1px solid var(--line);background:var(--surface);padding:11px 12px;border-radius:6px;margin:8px 0}
#abort{margin:0 0 8px}
@media(min-width:520px){main{padding:40px 32px}.content{padding:22px 24px}summary{padding:16px 24px}}
@media(max-width:350px){main{padding:18px 12px}summary{padding:12px;gap:9px}.content{padding:14px 12px}.metric{display:block}.metric b{display:block;text-align:left;max-width:none}}
</style>
<main>
<header><div class="brandline"><span class="brand">mateja<i>.</i></span><a href="#session-end">Zapri sejo</a></div>
<h1>Nastavitve ure</h1><p class="intro">Uredi nastavitve neposredno na uri. Internet na telefonu ni potreben.</p>
<p class="session" id="sessionState" role="status">Vzpostavljam lokalno povezavo …</p></header>
<h2>Sistem</h2><div class="group">
<section><details><summary><span class="symbol" aria-hidden="true"><svg viewBox="0 0 24 24"><rect x="3" y="5" width="18" height="12" rx="2"/><path d="M8 21h8M12 17v4M7 11h3l2-3 2 6 2-3h1"/></svg></span><span class="summary-label"><strong>Stanje naprave</strong><small>Različica, pomnilnik in povezave</small></span></summary><div class="content"><div class="metric"><span>Različica</span><b>)HTML" MATEJA_CLOCK_VERSION
    "</b></div><div class=\"metric\"><span>Fotografije na uri</span><b>";
constexpr char footer[] = R"HTML(</b></div><div id="metrics"></div>
<button id="refresh" class="secondary">Osveži stanje</button></div></details></section></div>
<h2>Povezava in vsebina</h2><div class="group">
<section><details><summary><span class="symbol" aria-hidden="true"><svg viewBox="0 0 24 24"><path d="M3 9a15 15 0 0 1 18 0M6 13a10 10 0 0 1 12 0M9 17a5 5 0 0 1 6 0"/><circle cx="12" cy="21" r=".7"/></svg></span><span class="summary-label"><strong>Wi-Fi</strong><small>Shranjena omrežja</small></span><span id="total" class="count"></span></summary><div class="content"><p class="status" id="connection">Povezujem se z uro …</p>
<p class="note">Preizkus preveri le povezavo in naslov IP. Internet ni potreben. NTFY, Immich in posodobitve med sejo mirujejo.</p>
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
<p class="note">Če telefon izgubi povezavo, se ponovno poveži z omrežjem ure in odpri to stran.</p></div></details></section>
<section><details><summary><span class="symbol" aria-hidden="true"><svg viewBox="0 0 24 24"><rect x="3" y="4" width="18" height="16" rx="2"/><circle cx="9" cy="9" r="2"/><path d="m3 17 5-5 4 4 4-5 5 6"/></svg></span><span class="summary-label"><strong>Fotografije</strong><small>Album Immich</small></span></summary><div class="content">
<p id="photoState" class="status"></p>
<label>Strežnik HTTPS<input id="photoUrl" type="url" maxlength="127"></label>
<label>Ključ API<input id="photoKey" type="password" maxlength="255" autocomplete="new-password" placeholder="Prazno: obdrži obstoječi ključ"></label>
<button id="albums" class="secondary">Pridobi albume</button>
<select id="choices" aria-label="Album" hidden></select>
<button id="prev" class="secondary" hidden>Prejšnji albumi</button>
<button id="next" class="secondary" hidden>Naslednji albumi</button>
<label>ID albuma (tudi za ročni vnos)<input id="album" maxlength="36" autocapitalize="off"></label>
<p class="note">Izberi album z 2–128 fotografijami. Shranjevanje ne zamenja fotografij na uri. Sinhronizacija se nadaljuje po koncu seje.</p>
<button id="probe" class="secondary">Preizkusi dostop</button>
<button id="photos">Preveri in shrani album</button></div></details></section>
<section><details><summary><span class="symbol" aria-hidden="true"><svg viewBox="0 0 24 24"><path d="M9 18V5l12-2v13M9 18a3 2 0 1 1-3-2c2 0 3 1 3 2ZM21 16a3 2 0 1 1-3-2c2 0 3 1 3 2Z"/></svg></span><span class="summary-label"><strong>Zvok budilke</strong><small>Melodije na uri in GitHub</small></span></summary><div class="content">
<p class="status" id="toneCurrent"></p>
<label>Melodija na uri<select id="toneLocal"></select></label>
<button id="toneSelect" disabled>Izberi melodijo</button>
<p class="note">Shranjene melodije delujejo brez interneta. Prvotna melodija ostane na kartici.</p>
<button id="toneCatalog" class="secondary" disabled>Pridobi zvonjenja</button>
<label id="toneRemoteLabel" hidden>GitHub katalog<select id="toneRemote"></select></label>
<button id="toneDownload" hidden disabled>Prenesi in izberi</button>
<p class="note">Prenos potrebuje povezavo ure z internetom. Na voljo je šest mest za dodatne melodije.</p>
</div></details></section>
<section><details><summary><span class="symbol" aria-hidden="true"><svg viewBox="0 0 24 24"><path d="M4 5h16v12H9l-5 4V5Z"/><path d="M8 9h8M8 13h5"/></svg></span><span class="summary-label"><strong>Sporočila</strong><small>Povezava z NTFY</small></span></summary><div class="content">
<label>Strežnik HTTPS<input id="server" maxlength="127" type="url"></label>
<p class="note">Za ohranitev obeh tem na istem strežniku pusti obe polji prazni.</p>
<label>Tema za sporočila<input id="inbox" type="password" autocomplete="new-password" maxlength="64" autocapitalize="off"></label>
<label>Tema za potrdila (prazno = ista tema)<input id="ack" type="password" autocomplete="new-password" maxlength="64" autocapitalize="off"></label>
<p id="security" class="status"></p>
<label>Prijava<select id="auth"><option value="keep">Ohrani</option><option value="replace">Nov žeton</option><option value="none">Brez prijave</option></select></label>
<label id="tokenLabel" hidden>Žeton<input id="bearer" type="password" maxlength="128" autocomplete="new-password"></label>
<label>Potrdilo CA<select id="ca"><option value="keep">Ohrani</option><option value="default">Privzeto potrdilo ure</option><option value="custom">Novo potrdilo PEM</option></select></label>
<label id="pemLabel" hidden>Javno potrdilo CA<textarea id="pem" maxlength="2048"></textarea></label>
<p class="note">Ob menjavi strežnika ali potrdila znova vnesi žeton. Nova pot za sporočila začne veljati od spremembe. Stara sporočila ostanejo brez preusmerjanja potrdil.</p>
<p class="note">Preizkus preveri branje. Ne pošlje sporočila in ne preveri pravic za pošiljanje.</p>
<button id="ntfyTest" class="secondary">Preizkusi branje</button>
<button id="ntfy">Preveri in shrani NTFY</button></div></details></section>
<section><details><summary><span class="symbol" aria-hidden="true"><svg viewBox="0 0 24 24"><path d="M20.5 9c0 4.5-8.5 10-8.5 10S3.5 13.5 3.5 9a4.5 4.5 0 0 1 8.5-2 4.5 4.5 0 0 1 8.5 2Z"/></svg></span><span class="summary-label"><strong>Najini spomini</strong><small>Začetek zveze in mesečnica</small></span></summary><div class="content">
<label>Začetek zveze<input id="date" type="date" min="2000-01-01"></label>
<p class="note">Trajanje zveze se šteje v dopolnjenih mesecih od tega datuma. Osvežitev ostane 11. v mesecu. Pretekli spomini in oznake ogleda se ohranijo.</p>
<button id="saveDate">Shrani datum</button></div></details></section></div>
<h2>Vzdrževanje</h2><div class="group">
<section><details><summary><span class="symbol" aria-hidden="true"><svg viewBox="0 0 24 24"><path d="M20 11a8 8 0 1 0-2 6M20 5v6h-6M12 8v8m-3-3 3 3 3-3"/></svg></span><span class="summary-label"><strong>Posodobitve</strong><small>Firmware in vir OTA</small></span></summary><div class="content">
<p id="build" class="note"></p><p id="update" class="status"></p>
<label>Repozitorij GitHub<input id="repo" placeholder="lastnik/projekt" maxlength="95" autocapitalize="off"></label>
<p class="note">Uporabi le zaupanja vreden vir. Shranjevanje preveri obliko naslova, ne prenese ali namesti posodobitve.</p>
<button id="saveRepo">Shrani repozitorij</button>
<p class="note">Preverjanje ali namestitev se začne šele, ko zapreš sejo v brskalniku in se ura znova poveže z Wi-Fi. Med budilko se ne začne.</p>
<button id="otaCheck" class="secondary" disabled>Preveri posodobitve</button>
<button id="otaInstall" disabled>Namesti najnovejšo posodobitev</button>
<p id="otaIntent" aria-live="polite"></p>
<button id="otaCancel" class="secondary" hidden>Prekliči zahtevo OTA</button></div></details></section></div>
<footer class="footer" id="session-end"><p>Ko končaš, zapri sejo. Ura se vrne v običajno delovanje.</p>
<form action="/close" method="post"><button>Zapri sejo</button></form></footer>
<aside class="feedback"><output id="feedback" aria-live="polite"></output><button id="abort" hidden>Prekliči preizkus</button></aside>
<script src="/app.js" defer></script></main></html>)HTML";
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

void SetupPortal::menu(Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t, bool busy) {
  d.fillScreen(bg);
  clockui::button(d,8,7,34,30);
  clockui::arrow(d,25,22,false);
  label(t, "Nastavitve", 160, 31, u8g2_font_helvB14_te);
  d.fillRoundRect(16, 54, 288, 54, 10, clockui::rose);
  controlLabel(t, "Nastavi prek telefona", 160, 81);
  clockui::button(d,16,118,288,52);
  label(t,"Zvok budilke",160,150,u8g2_font_helvB14_te,clockui::ink);
  label(t, u8"Melodije, Wi-Fi in posodobitve",160,194,u8g2_font_6x12_te,clockui::muted);
  if (busy) label(t, "Trenutno ni na voljo", 160, 222, u8g2_font_6x12_te, coral);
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

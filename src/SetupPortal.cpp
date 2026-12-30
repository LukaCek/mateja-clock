#include "SetupPortal.h"
#include "DiagnosticLog.h"
#include <SD.h>
#include "SdArbiter.h"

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
constexpr uint16_t bg = clockui::background, warm = clockui::ink, coral = clockui::rose;
constexpr uint32_t apAddress = 0xc0a80401;
constexpr char headers[] =
    "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
    "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
    "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; "
    "script-src 'self' 'wasm-unsafe-eval'; connect-src 'self'; media-src blob:; img-src blob:; form-action 'self'; frame-ancestors 'none'; base-uri 'none'\r\n\r\n";
constexpr char jsHeaders[] = "HTTP/1.1 200 OK\r\nContent-Type: text/javascript; charset=utf-8\r\n"
    "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n";
extern const uint8_t amrCodecStart[] asm("_binary_assets_amr_codec_js_gz_start");
extern const uint8_t amrCodecEnd[] asm("_binary_assets_amr_codec_js_gz_end");
constexpr char jsonHeaders[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
    "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n";
constexpr char page[] = R"HTML(<!doctype html><html lang="sl"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Mateja Clock · Nastavitve</title>
<style>
*{box-sizing:border-box}[hidden]{display:none!important}body{margin:0 auto;padding:30px 20px;max-width:560px;
background:#f8f5f0;color:#2d2424;font:16px/1.5 system-ui,sans-serif}
h1,h2,p{margin:0 0 12px}h1{font-size:30px;font-weight:650;letter-spacing:-.7px}h2{font-size:19px}
small{color:#8e5260;letter-spacing:2px;font-weight:700}section{border-top:1px solid #dcd4cb;
padding:20px 0;margin:6px 0}main>p{margin-bottom:26px}
div{display:flex;justify-content:space-between;padding:9px 0;border-top:1px solid #e6ddd3}
p,span{color:#735f5c}button{width:100%;padding:13px;border:0;border-radius:8px;
background:#874e5b;color:white;font:inherit;font-weight:600;min-height:44px}
input:not([type=checkbox]),select,textarea{display:block;width:100%;margin:6px 0 14px;padding:11px;
background:#fffdfa;border:1px solid #cabdb2;color:inherit;font:inherit;border-radius:7px;min-height:44px}
label{font-weight:550;display:block;margin:10px 0 2px}input[type=checkbox]{accent-color:#874e5b;width:17px;height:17px;vertical-align:middle;margin-right:6px}input[type=file]::file-selector-button{border:0;border-radius:5px;background:#e8dfd6;color:#493737;padding:8px;font:inherit;margin-right:8px}button{margin:6px 0}button:disabled{opacity:.5}#networks button,#cancel{background:#e8dfd6;color:#493737}
#networks,#networks div{display:block;overflow-wrap:anywhere}#networks button{padding:7px;width:auto;margin-right:8px}
fieldset{border:0;margin:0;padding:0}output{color:#874e5b;display:block;margin:10px 0}#memoryBatchResult{white-space:pre-line;overflow-wrap:anywhere}
summary{cursor:pointer;font-size:18px;font-weight:650;min-height:44px;display:list-item;padding:8px 0}
details[open] summary{margin-bottom:10px}section{overflow-wrap:anywhere}button.secondary{color:#493737;background:#e8dfd6}
aside{background:#f8f5f0;display:flow-root}.session{display:flex;align-items:center;justify-content:space-between;gap:8px;margin:12px 0}.session button{width:auto;white-space:nowrap;min-height:36px;font-size:13px;padding:8px 11px}.session span{font-size:13px;color:#625550;font-variant-numeric:tabular-nums}.sessionNotice{display:block;position:fixed;z-index:5;bottom:12px;left:12px;right:12px;max-width:390px;margin:auto;background:#fffdfa;border:1px solid #c6ada6;padding:14px;border-radius:12px;box-shadow:0 6px 24px #48312c33}.sessionNotice p{margin:4px 0;font-size:13px}.sessionNotice button{margin-bottom:0}.browserHelp,.hint{font-size:13px;color:#6b5b54;margin:8px 0 12px}.linkButton{width:auto;background:transparent;color:#874e5b;text-decoration:underline;padding:0;min-height:28px;font-size:13px}.hint:empty,#copyResult:empty,output:empty{display:none}
.memory{border:1px solid #dcd4cb;border-radius:12px;padding:18px;background:#fffdfa;margin-bottom:20px}
.memory small{font-size:11px}.galleryTabs{display:grid;grid-template-columns:1fr 1fr;gap:6px;margin:6px 0}.galleryTabs button{font-size:12px;padding:8px 4px;line-height:1.3}.galleryTabs button[aria-pressed=true]{background:#874e5b;color:#fff}#galleryRows{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:10px}#galleryRows figure{margin:0;min-width:0}#galleryRows img{display:block;width:100%;height:auto;aspect-ratio:4/3;object-fit:contain;background:#d9cfc5;border-radius:8px;cursor:zoom-in}#galleryRows img:focus-visible{outline:2px solid #874e5b;outline-offset:3px}#photoViewer{color:#493737;background:#fffdfa;border:0;border-radius:16px;width:min(92vw,640px);max-width:92vw;padding:12px;box-sizing:border-box}#photoViewer::backdrop{background:#251d1ce6}#viewerPhoto{display:block;background:#e8dfd6;width:100%;max-height:62vh;object-fit:contain;border-radius:10px;touch-action:pan-y}#viewerPhoto[hidden]{display:none}.viewerActions{display:flex;gap:8px;align-items:center}.viewerActions button{flex:1;margin:8px 0}.viewerTop{display:flex;justify-content:space-between;align-items:center}.viewerTop button{width:auto;margin:0 0 8px}.viewerTopActions{display:flex;gap:6px}.viewerTopActions button{min-width:44px}.viewerTopActions #viewerDelete{background:#f0d9d7;color:#853d43}#viewerStatus{font-size:13px;text-align:center;margin:8px 0;min-height:1em}#galleryRows figcaption{font-size:12px;color:#625550;margin:4px 0}audio{width:100%;margin:7px 0}.days{display:grid;grid-template-columns:repeat(7,1fr);gap:3px;border:0}
#ownSounds{display:block;border:0;padding:0}.ownSound{align-items:center;gap:12px;padding:8px 0}.ownSoundText{min-width:0;flex:1}.ownSound strong{display:block;font-size:15px;color:#2d2424;overflow-wrap:anywhere;min-width:0}.ownSound span{display:block;font-size:12px}.ownSound button{width:auto;flex-shrink:0;min-width:44px;background:#f0d9d7;color:#853d43;padding:9px 12px}.ownSoundPages{display:flex;gap:8px;border:0;padding:0}.ownSoundPages button{flex:1;font-size:14px}.days label{font-size:13px;min-height:44px;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:4px;margin:0}.days input{margin:0}@media(max-width:350px){.days{grid-template-columns:repeat(4,1fr)}}
/* TEMPORARY INBOX MAINTENANCE */
#inboxRows{display:block;border:0;padding:0}#inboxRows>div{display:block;padding:12px 0;overflow-wrap:anywhere}#inboxRows strong{display:block;font-size:15px}#inboxRows small{display:block;letter-spacing:0;font-size:12px;font-weight:400;color:#735f5c;margin:3px 0 8px}#inboxRows p{white-space:pre-wrap;margin:0 0 8px}#inboxRows button{width:auto;background:#f0d9d7;color:#853d43;padding:9px 13px;font-size:14px}
</style><main><small>MATEJA CLOCK</small><h1>Nastavitve</h1>
<div class="session"><span id="sessionTime">Povezujem se …</span><button id="extend" class="secondary" disabled>+10 min</button></div>
<p id="extendHint" class="hint" hidden>Podaljšaj, ko ostane manj kot 30 minut.</p>
<p class="browserHelp">Za fotografije uporabi običajni brskalnik. <strong>http://192.168.4.1</strong> <button id="copyAddress" class="linkButton" type="button">Kopiraj naslov</button></p><output id="copyResult" aria-live="polite"></output>
<div id="sessionNotice" class="sessionNotice" role="alert" hidden><strong>Seja se približuje koncu.</strong><p id="sessionNoticeText"></p><button id="extendNotice">+10 min</button></div>
<section class="memory"><small>SKUPNI SPOMINI</small><h2>Dodaj spomin za ta mesec</h2>
<p>Nov spomin se prikaže ob naslednji mesečnici.</p>
<input type="file" id="memoryFile" accept="image/jpeg,image/png,.jpg,.jpeg,.png" multiple hidden>
<button id="memoryUpload" disabled>Naloži fotografije</button><p class="hint" id="memoryHint"></p><output id="memoryResult" aria-live="polite"></output><output id="memoryBatchResult" aria-live="polite"></output><p id="localStatus" class="hint"></p>
<button id="anniversaryPreview" class="secondary" disabled>Predogled mesečnice</button><output id="anniversaryPreviewResult" aria-live="polite"></output><details id="galleryPanel" open><summary>Spomini</summary><div class="galleryTabs"><button id="galleryPrepared" class="secondary" aria-pressed="true">Za naslednjo mesečnico</button><button id="galleryActive" class="secondary" aria-pressed="false">Fotografije na uri</button></div><div id="galleryRows"></div><button id="galleryPrev" class="secondary" disabled>Prejšnje</button><button id="galleryNext" class="secondary" disabled>Naslednje</button><p class="hint" id="galleryInfo"></p><p class="hint" id="deleteStatus" aria-live="polite"></p></details><dialog id="photoViewer" aria-label="Predogled spomina"><div class="viewerTop"><strong>Spomini</strong><div class="viewerTopActions"><button id="viewerDelete" class="secondary" aria-label="Odstrani fotografijo" title="Odstrani fotografijo"><svg width="19" height="19" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M4 7h16M9 7V4h6v3M6 7l1 14h10l1-14M10 10v7m4-7v7"/></svg></button><button id="viewerClose" class="secondary" aria-label="Zapri predogled">✕</button></div></div><img id="viewerPhoto" alt="Spomin"><p id="viewerStatus" aria-live="polite"></p><button id="viewerRetry" class="secondary" hidden>Ponovno preveri prenos</button><div class="viewerActions"><button id="viewerPrev" class="secondary" aria-label="Prejšnja fotografija">❮</button><button id="viewerNext" class="secondary" aria-label="Naslednja fotografija">❯</button></div></dialog>
</section>
<section><details open><summary>Budilka in zaslon</summary>
<label><input type="checkbox" id="alarmEnabled"> Vključi budilko</label>
<label>Ura budilke<input type="time" id="alarmTime" step="300"></label>
<label>Dnevi</label><div class="days" id="days">
<label><input type="checkbox" id="d0">Pon</label><label><input type="checkbox" id="d1">Tor</label><label><input type="checkbox" id="d2">Sre</label>
<label><input type="checkbox" id="d3">Čet</label><label><input type="checkbox" id="d4">Pet</label><label><input type="checkbox" id="d5">Sob</label><label><input type="checkbox" id="d6">Ned</label></div>
<label>Dremež (min)<input type="number" id="snooze" min="1" max="60"></label>
<button id="alarmSave">Shrani budilko</button>
<label>Melodija<select id="alarmSound"></select></label><p id="soundHint"></p><audio id="savedPreview" controls preload="none" hidden></audio><p id="savedPreviewStatus" class="hint" aria-live="polite"></p><button id="soundPrev" class="secondary" hidden>Prejšnje melodije</button><button id="soundNext" class="secondary" hidden>Naslednje melodije</button>
<button id="soundSave" class="secondary">Izberi melodijo</button>
<label>Svetlost (10–255)<input type="range" id="brightness" min="10" max="255"></label><button id="brightnessSave" class="secondary">Shrani svetlost</button>
<p id="physicalVolume"></p></details></section>
<section><details><summary>Lastne melodije</summary>
<p>Izberi zvočno datoteko do 8 MiB in 47 sekund (WAV, MP3, M4A, AAC, OGG, OPUS, FLAC, WebM, AMR ali 3GP). Telefon pripravi predogled in jo pretvori brez interneta.</p>
<label>Ime melodije<input id="melodyName" maxlength="16" placeholder="npr. jutranja"></label>
<label>Izberi zvok<input id="melodyFile" type="file" accept="audio/*,.wav,.mp3,.m4a,.aac,.ogg,.opus,.flac,.webm,.amr,.awb,.3gp,.3gpp"></label>
<audio id="melodyPreview" controls hidden></audio>
<button id="melodyUpload" disabled>Shrani melodijo na uro</button><p class="hint" id="melodyHint"></p><output id="melodyResult" aria-live="polite"></output>
<h2>Moje melodije na uri</h2><p class="hint" id="ownSoundHint">Berem melodije …</p><div id="ownSounds"></div><div class="ownSoundPages"><button id="ownSoundPrev" class="secondary" hidden>Prejšnje</button><button id="ownSoundNext" class="secondary" hidden>Naslednje</button></div><output id="ownDeleteResult" aria-live="polite"></output>
</details></section><section><details><summary>Napredno · stanje naprave</summary><div>Različica<b>)HTML" MATEJA_CLOCK_VERSION
    "</b></div><div>Fotografije na uri<b>";
constexpr char footer[] = R"HTML(</b></div><div id="metrics"></div>
<button id="refresh" class="secondary">Osveži stanje</button></details></section>
<section><details><summary>Wi-Fi <span id="total"></span></summary><p id="connection">Povezujem se z uro …</p>
<p>Dodaj ali uredi domača omrežja.</p>
<div id="networks"></div><button id="add" disabled>Dodaj Wi-Fi omrežje</button>
<form id="edit" hidden autocomplete="off" method="post"><fieldset>
<label>Ime omrežja (SSID)<input id="ssid" required maxlength="32" autocapitalize="off" spellcheck="false"></label>
<label><input id="hidden" type="checkbox"> Skrito omrežje</label>
<label>Geslo<select id="mode"><option value="replace">Novo geslo</option>
<option value="keep">Ohrani obstoječe geslo</option><option value="open">Odprto omrežje brez gesla</option></select></label>
<label id="entry"><input id="password" type="password" autocomplete="new-password" maxlength="64">
<input id="visible" type="checkbox"> Pokaži geslo</label>
<button id="saveWifi">Preizkusi in shrani</button><button type="button" id="cancel">Zavrzi spremembe</button>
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
<p>Izberi album z 2–128 fotografijami.</p>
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
<!-- TEMPORARY INBOX MAINTENANCE -->
<section><details id="inboxMaintenancePanel"><summary>Začasno: pregled sporočil</summary>
<p>Odstrani samo izbrano sporočilo z ure. Strežnik ostane nedotaknjen.</p>
<div id="inboxRows"></div><button id="inboxRefresh" class="secondary">Osveži seznam</button><button id="inboxPrev" class="secondary" disabled>Prejšnja</button><button id="inboxNext" class="secondary" disabled>Naslednja</button><p id="inboxResult" class="hint" aria-live="polite"></p></details></section>
<form id="closeForm" action="/close" method="post"><button id="closeSession">Zapri sejo</button></form></main></html>)HTML";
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

bool startAp(Adafruit_GFX& d, U8G2_FOR_ADAFRUIT_GFX& t, int channel) {
  // Initialize the Arduino network interfaces and RF entropy source in
  // STA mode. Configure WPA2 *before* starting the AP, even on first boot.
  if (!WiFi.mode(WIFI_STA)) return false;
  wifi_config_t config{};
  auto& ap = config.ap;
  std::memcpy(ap.ssid, ssid, sizeof(ssid));
  ap.ssid_len = sizeof(ssid)-1;
  ap.channel = channel >= 1 && channel <= 13 ? channel : 6;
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
    DIAG_PRINTF("[SETUP] AP channel=%u\n",unsigned(ap.channel));
    d.fillScreen(bg);
    label(t, "Poveži telefon", 160, 30, u8g2_font_helvB14_te);
    label(t, "Omrežje Wi-Fi", 246, 62, u8g2_font_6x12_te, coral);
    label(t, ssid, 246, 79, u8g2_font_6x12_te);
    label(t, "Geslo", 246, 102, u8g2_font_6x12_te, coral);
    const char* password = reinterpret_cast<const char*>(ap.password);
    label(t, password, 246, 119, u8g2_font_7x13B_tf);
    label(t, "V brskalniku", 246, 136, u8g2_font_6x12_te, coral);
    label(t, "http://192.168.4.1", 246, 149, u8g2_font_6x12_te);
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
  uint32_t accepted = 0, reopenStarted=0, reopenAt=0;
  bool reopening=false;
  size_t used = 0, offset = 0;
  char request[2049 + setupportal::kSettingsLimit]{}, count[8]{};
  const char* chunks[5]{};
  unsigned chunk = 0;
  size_t mediaLeft=0;
  uint32_t mediaLast=0;
  bool mediaReceiving=false;
  bool closing = false, awaitingClose = false, closeDelivered = false;
  File thumbnailFile;size_t thumbnailLeft=0,thumbnailUsed=0,thumbnailOffset=0;bool thumbnailBody=false,thumbnailWav=false;uint32_t thumbnailStarted=0;
  char thumbnailHeader[160]{};
  size_t codecLeft=0;uint32_t codecStarted=0;bool codecBody=false;
  char codecHeader[192]{};
  void closeThumbnail(){if(thumbnailFile){SdArbiter::Guard guard(25);if(guard)thumbnailFile.close();}thumbnailBody=thumbnailWav=false;thumbnailLeft=thumbnailUsed=thumbnailOffset=0;}
  bool openThumbnail(const char* path,bool wav=false){SdArbiter::Guard guard(25);if(!guard)return false;if(thumbnailFile)thumbnailFile.close();thumbnailFile=SD.open(path,FILE_READ);if(!thumbnailFile)return false;thumbnailLeft=thumbnailFile.size();if(thumbnailLeft<46||thumbnailLeft>(wav?2U*1024U*1024U:256U*1024U)){thumbnailFile.close();return false;}
    if(wav){uint8_t header[12]{};if(thumbnailFile.read(header,sizeof(header))!=sizeof(header)||memcmp(header,"RIFF",4)||memcmp(header+8,"WAVE",4)||!thumbnailFile.seek(0)){thumbnailFile.close();return false;}}
    thumbnailUsed=thumbnailOffset=0;thumbnailBody=false;thumbnailWav=wav;thumbnailStarted=millis();snprintf(thumbnailHeader,sizeof(thumbnailHeader),"HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",wav?"audio/wav":"image/jpeg",unsigned(thumbnailLeft));return true;}


  ~Server() {
    closeThumbnail();
    if(mediaReceiving) services.mediaAbort();
    drop(client);
    drop(listener);
    drop(dns);
    mbedtls_platform_zeroize(request, sizeof(request));
  }
  bool begin(uint16_t photos, int previous) {
    wifi.begin(previous);
    PortalServices::prepareLocal();
    snprintf(count, sizeof(count), "%u", unsigned(photos));
    return openSockets();
  }
  bool openSockets() {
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
  bool serve(uint32_t now, TimeService& clock, setupportal::Session* session = nullptr) {
    if (!closing) {
      wifi.tick(clock, now);
      const bool wantsPause=services.mediaNeedsStationOnly(now)&&!wifi.mediaApPaused();
      if(wantsPause&&client<0){
        drop(listener);drop(dns);
        if(!wifi.pauseMediaAp()){services.mediaAbort();return false;}
      }
      if(!wantsPause||wifi.mediaApPaused()){
        const bool paused=wifi.mediaApPaused();
        services.tick(wifi, clock, now);
        if(paused){
          if(wifi.mediaApPaused())return services.mediaActive();
          reopening=true;reopenStarted=now;reopenAt=now;

        }
      }
    }
    if(reopening){
      if(now-reopenStarted>=5000)return false;
      if(int32_t(now-reopenAt)<0)return true;
      if(openSockets()){
        reopening=false;
#ifdef ARDUINO
        DIAG_PRINTLN("[SETUP] media AP restored, session retained");
#endif
        return true;
      }
      drop(listener);drop(dns);reopenAt=now+100;return true;
    }
    discovery();
    if (client < 0) {
      if (closing) return false;
      client = accept(listener, nullptr, nullptr);
      if (client < 0) return errno == EAGAIN || errno == EWOULDBLOCK;
      if (fcntl(client, F_SETFL, O_NONBLOCK) < 0) { drop(client); return true; }
      accepted = now;
      used = chunk = offset = 0;codecLeft=0;codecBody=false;
      chunks[0] = nullptr;
      return true;
    }
    if (mediaReceiving ? (now-mediaLast>=10000 || now-accepted>=120000) :
        (codecLeft && now-codecStarted>=30000) || (thumbnailWav&&(!services.soundPreviewAvailable()||(session&&!session->seconds(now))||now-thumbnailStarted>=60000)) || now - accepted >= ((thumbnailFile||codecLeft)?10000:3000)) {
      codecLeft=0;codecBody=false;
      closeThumbnail();
      if(mediaReceiving) { services.mediaAbort(); mediaReceiving=false; }
      mbedtls_platform_zeroize(request, sizeof(request));
      drop(client);
      return !closing;
    }
    if(codecBody){
      const size_t total=size_t(reinterpret_cast<uintptr_t>(amrCodecEnd)-reinterpret_cast<uintptr_t>(amrCodecStart));
      const int n=send(client,amrCodecStart+(total-codecLeft),std::min<size_t>(1024,codecLeft),0);
      if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return true;
      if(n<=0){codecLeft=0;codecBody=false;drop(client);return true;}
      codecLeft-=size_t(n);accepted=millis();
      if(!codecLeft){codecBody=false;drop(client);}
      return true;
    }
    if(thumbnailBody){
      if(thumbnailOffset==thumbnailUsed){thumbnailOffset=thumbnailUsed=0;if(!thumbnailLeft){closeThumbnail();drop(client);return true;}SdArbiter::Guard guard(25);if(!guard)return true;thumbnailUsed=thumbnailFile.read(reinterpret_cast<uint8_t*>(request),std::min<size_t>(1024,thumbnailLeft));if(!thumbnailUsed){closeThumbnail();drop(client);return true;}thumbnailLeft-=thumbnailUsed;}
      const int n=send(client,request+thumbnailOffset,thumbnailUsed-thumbnailOffset,0);if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return true;if(n<=0){closeThumbnail();drop(client);return true;}thumbnailOffset+=size_t(n);accepted=millis();return true;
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
    if(mediaReceiving) {
      const int n=recv(client,request,std::min<size_t>(mediaLeft,sizeof(request)),0);
      if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return true;
      if(n<=0||!services.mediaWrite(reinterpret_cast<uint8_t*>(request),size_t(n))) {
        services.mediaAbort();mediaReceiving=false;drop(client);return true;
      }
      if(session)session->noteMediaProgress(now);mediaLeft-=size_t(n);mediaLast=now;
      if(!mediaLeft){services.mediaFinish(wifi);mediaReceiving=false;accepted=millis();
        chunks[0]=jsonHeaders;chunks[1]=services.describeProgress(wifi,session?session->seconds(now):0,session&&session->canExtend(now)&&!services.busy()&&!wifi.testing(),session&&session->finishingMedia(now,services.mediaActive()));chunks[2]=nullptr;}
      return true;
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
      if (n <= 0) {
        mbedtls_platform_zeroize(request, sizeof(request));
        drop(client);
        return true;
      }
      used += n;
      request[used] = 0;
      char* boundary = strstr(request, "\r\n\r\n");
      if (!boundary && used < 2048 && !memchr(request,0,used)) return true;
      size_t mediaBytes=0;
      const bool raw=boundary && !strncmp(request,"POST /media HTTP/1.1\r\n",22);
      if(raw){
        const size_t head=boundary+4-request,received=used-head;
        const char saved=request[head];request[head]=0;
        const auto mediaRoute=setupportal::route(request,wifi.token,&mediaBytes);
        request[head]=saved;
        if(mediaRoute==Route::Media && !wifi.testing() && received<=mediaBytes &&
           services.mediaStart(mediaBytes)){
          if(received&&!services.mediaWrite(reinterpret_cast<uint8_t*>(request+head),received)){
            services.mediaAbort();drop(client);return true;
          }
          if(received&&session)session->noteMediaProgress(now);mediaLeft=mediaBytes-received;mediaReceiving=true;mediaLast=now;
          if(!mediaLeft){services.mediaFinish(wifi);mediaReceiving=false;accepted=millis();
            chunks[0]=jsonHeaders;chunks[1]=services.describeProgress(wifi,session?session->seconds(now):0,session&&session->canExtend(now)&&!services.busy()&&!wifi.testing(),session&&session->finishingMedia(now,services.mediaActive()));chunks[2]=nullptr;}
          return true;
        }
        chunks[0]=reject;chunks[1]=nullptr;return true;
      }
      if(memchr(request,0,used)){drop(client);return true;}
      const auto route = setupportal::route(request, wifi.token);
      if (route == Route::More) return true;
      const bool live = !session || session->seconds(now);
      if (live && route == Route::Edit && !services.busy()) wifi.submit(clock, boundary + 4);
      if (live && route == Route::Configure && !wifi.testing()) services.submit(wifi, boundary + 4);
      if (live && route == Route::Extend && session && !services.busy() && !wifi.testing()) session->extend(now);
      const char* galleryResult=nullptr;const char* deleteResult=nullptr;const char* inboxResult=nullptr;bool thumbOk=false;
      if(live&&route==Route::Gallery&&!wifi.testing())galleryResult=services.gallery(boundary+4);
      if(live&&route==Route::DeletePhoto&&!wifi.testing())deleteResult=services.deletePhoto(boundary+4);
      if(live&&route==Route::InboxMaintenance&&!wifi.testing())inboxResult=services.inboxMaintenance(boundary+4);
      if(live&&route==Route::Thumb&&!wifi.testing()){char path[64];thumbOk=services.thumbnail(boundary+4,path,sizeof(path))&&openThumbnail(path);}
      if(live&&route==Route::SoundPreview&&!wifi.testing()){char path[96];thumbOk=services.soundPreviewPath(boundary+4,path,sizeof(path))&&openThumbnail(path,true);}
      mbedtls_platform_zeroize(request, sizeof(request));
      closing = route == Route::Close && !services.mediaActive();
      chunks[0] = route == Route::Redirect ? redirect : route == Route::Reject ? reject : headers;
      chunks[1] = closing ? (services.otaStaged() ? closedOta : closed) :
                            route == Route::Status ? page : (route == Route::Close && !closing) ? "<meta charset=utf-8>Prenos je aktiven. Vrni se na nastavitve in počakaj." : nullptr;
      chunks[2] = route == Route::Status ? count : nullptr;
      chunks[3] = footer;
      if (route == Route::Wifi || route == Route::Edit) {
        wifi.describe(clock);
        chunks[0] = jsonHeaders;
        chunks[1] = wifi.json;
      } else if (route == Route::Settings || route == Route::Configure) {
        chunks[0] = jsonHeaders;
        chunks[1] = services.describe(wifi);
      } else if (route == Route::Progress || route == Route::Extend) {
        chunks[0] = jsonHeaders;
        chunks[1] = services.describeProgress(wifi,session?session->seconds(now):0,session&&session->canExtend(now)&&!services.busy()&&!wifi.testing(),session&&session->finishingMedia(now,services.mediaActive()));
      } else if (route == Route::Gallery) {
        chunks[0]=jsonHeaders;chunks[1]=galleryResult?galleryResult:"{}";
      } else if (route == Route::InboxMaintenance) {
        chunks[0]=jsonHeaders;chunks[1]=inboxResult?inboxResult:"{\"ok\":false}";
      } else if (route == Route::DeletePhoto) {
        chunks[0]=jsonHeaders;chunks[1]=deleteResult?deleteResult:"{\"ok\":false}";
      } else if (route == Route::Thumb || route == Route::SoundPreview) {
        chunks[0]=thumbOk?thumbnailHeader:reject;chunks[1]=nullptr;accepted=millis();
      } else if (route == Route::AudioCodec) {
        // The fixed, pinned gzip asset resides in read-only flash. Only the
        // browser decodes it; ESP neither decompresses nor allocates a copy.
        if(live){codecLeft=size_t(reinterpret_cast<uintptr_t>(amrCodecEnd)-reinterpret_cast<uintptr_t>(amrCodecStart));codecStarted=accepted=millis();
          snprintf(codecHeader,sizeof(codecHeader),"HTTP/1.1 200 OK\r\nContent-Type: text/javascript; charset=utf-8\r\nContent-Encoding: gzip\r\nContent-Length: %u\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",unsigned(codecLeft));
          chunks[0]=codecHeader;chunks[1]=nullptr;
        }else{chunks[0]=reject;chunks[1]=nullptr;}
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
    if (n <= 0) {closeThumbnail();drop(client);}
    else if (size_t(n) == size) {
      offset = 0;
      if (!chunks[++chunk]) {
        if(thumbnailFile){thumbnailBody=true;accepted=millis();}
        else if(codecLeft){codecBody=true;accepted=millis();}
        else if (closing && shutdown(client, SHUT_WR) == 0) awaitingClose = true;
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
  d.fillRoundRect(16, 54, 288, 54, 12, clockui::rose);
  d.drawRoundRect(40, 65, 17, 29, 3, clockui::background);
  d.fillCircle(48, 89, 1, clockui::background);
  controlLabel(t, "Nastavi prek telefona", 171, 81);
  clockui::button(d,16,115,92,55);clockui::button(d,114,115,92,55);clockui::button(d,212,115,92,55);
  // Three simple icon-led actions, mechanically matched to the touch regions.
  clockui::heart(d,62,132,5,clockui::rose);
  d.drawRoundRect(150,122,20,19,3,clockui::sage);
  d.drawLine(160,125,160,137,clockui::sage);d.drawLine(155,132,160,137,clockui::sage);d.drawLine(165,132,160,137,clockui::sage);
  d.drawLine(262,123,262,139,clockui::rose);d.drawLine(262,123,270,126,clockui::rose);d.fillCircle(258,139,4,clockui::rose);
  label(t, "Spomini", 62, 158, u8g2_font_helvR12_te);
  label(t, "Posodobi", 160, 158, u8g2_font_helvR12_te);
  label(t, "Melodije", 258, 158, u8g2_font_helvR12_te);
  drawnBatteryPercent_ = -2;
  drawnClockState_ = -1;
  updateBattery(d, t, batteryPercent);
  if (busy) label(t, "Trenutno ni na voljo", 160, 230, u8g2_font_6x12_te, coral);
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

void SetupPortal::updateClockStatus(Adafruit_GFX&, U8G2_FOR_ADAFRUIT_GFX&, bool, bool) {
  // Technical time/RTC details are available on USB and in advanced web
  // diagnostics, not on the everyday settings screen.
}

bool SetupPortal::request(bool ota, bool alarm, bool restart) {
  if (ota || alarm || (resume_ && !restart)) return false;
  if (restart && active()) stop();
  if (!session_.request(millis(), ota, alarm)) return false;
  anniversaryPreviewReady_=false;
  memory("requested");
  return true;
}

void SetupPortal::printStatus() const {
  const auto left = active() ? session_.seconds(millis()) : 0;
  const bool finishing = server_&&session_.finishingMedia(millis(),server_->services.mediaActive());
  const bool closing = active() && (cancel_ || (!left&&!finishing) || (server_ && server_->closing));
  const bool ap = server_ && (WiFi.getMode() & WIFI_AP);
  const char* state = closing ? "closing" : ap ? "serving" : server_&&server_->wifi.mediaApPaused()?"uploading":active() ? "waiting" :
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
  DIAG_PRINTF("[SETUP] closed elapsed_ms=%u\n", unsigned(millis()-session_.started));
  session_.finish();
  cancel_ = userClose_ = false;
  lastSeconds_ = 0;
  memory("cleanup");
}

void SetupPortal::preempt() {
  anniversaryPreviewReady_=false;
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
  // Only a live, idle portal may intentionally hand off to foreground uploads.
  // Generic cancellation (alarm, USB stop, error/restart or active transfer)
  // keeps its previous teardown behavior without starting network work.
  const bool safeClose=session_.state==setupportal::Step::Serve&&server_&&!alarm&&
      (WiFi.getMode()&WIFI_AP)&&!server_->services.otaStaged()&&!server_->services.busy()&&
      !server_->services.mediaActive()&&!server_->wifi.testing();
  const bool physicalEnd=safeClose&&cancel_&&userClose_&&session_.seconds(now)&&!server_->closing;
  const bool naturalEnd=safeClose&&!session_.seconds(now)&&!cancel_;
  // A local restart must also drain the previous driver's queued events.
  switch (session_.next(now, ready && !resume_, alarm, cancel_,server_&&server_->services.mediaActive())) {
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
      // ESP32 uses one radio. Keep the setup AP on the existing STA
      // channel whenever possible so reconnecting to Immich does not move it.
      const int channel = previous >= 0 ? WiFi.channel() : 6;
      clock.suspendStation();
      if (!startAp(d, t, channel) || !(server_ = new (std::nothrow) Server) ||
          !server_->begin(photos, previous)) {
        stop();
        return true;
      }
      session_.state = Step::Serve;
      lastSeconds_ = 0;
      break;
    }
    case Step::Serve:
      if (!(WiFi.getMode() & WIFI_AP) && !server_->wifi.mediaApPaused()) {
        stop();
        return true;
      }
      if (!server_->serve(now, clock, &session_)) {
        if (server_->closeDelivered) {if(safeClose){anniversaryPreviewReady_=server_->services.anniversaryPreviewQueued()&&server_->services.anniversaryPreviewAvailable();PortalServices::requestUploadBatch(true);}server_->services.commitOtaOnClose();}
        stop();
        return true;
      }
      break;
    case Step::Close:
      if(physicalEnd)PortalServices::requestUploadBatch(true);
      else if(naturalEnd)PortalServices::requestUploadBatch(false);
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

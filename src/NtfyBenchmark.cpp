#if defined(MATEJA_NTFY_ARCH_BENCHMARK)
#include "NtfyBenchmark.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <mbedtls/ssl.h>
#include <lwip/sockets.h>
#include <algorithm>
#include <mbedtls/sha256.h>
#include <time.h>
#include "AlarmLogic.h"

namespace ntfybench {
bool polling = false;
bool halted = false;
uint32_t dnsMs = 0;
volatile uint32_t injectAtMs = 0;
volatile uint32_t injectedCaptureMs = 0;
static volatile bool active = false;
static TaskHandle_t owner = nullptr;
static uint32_t startMs, sentMs, tlsStartUs, tlsEndUs, tcpStartUs, tcpEndUs;
static uint32_t number = 0;
static int tlsResult, tcpFd = -1;
static uint32_t verifyFlags;
static unsigned char trustHash[32], peerHash[3][32];
static unsigned peerCount, authmode;
static bool hostnameMatched;
static void printHash(const unsigned char* hash) {
  char text[65];
  for (unsigned i=0;i<32;++i) snprintf(text+i*2,3,"%02x",hash[i]);
  Serial.print(text);
}
static volatile uint32_t minFree, minLargest, min8;
static uint32_t lastEvaluationMs;
static uint32_t simulatedDueMs;
constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT;

void sample() {
  if (!active) return;
  const uint32_t f = heap_caps_get_free_size(caps);
  const uint32_t l = heap_caps_get_largest_free_block(caps);
  const uint32_t b = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  if (f < minFree) minFree = f;
  if (l < minLargest) minLargest = l;
  if (b < min8) min8 = b;
}
void beginConnection() {
  ++number; owner = xTaskGetCurrentTaskHandle(); startMs = millis();
  sentMs = tlsStartUs = tlsEndUs = tcpStartUs = tcpEndUs = 0;
  tlsResult = 0; verifyFlags = 0; tcpFd = -1; dnsMs = 0;
  peerCount = authmode = 0; hostnameMatched = false;
  memset(trustHash,0,sizeof(trustHash));
  minFree = heap_caps_get_free_size(caps);
  minLargest = heap_caps_get_largest_free_block(caps);
  min8 = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  simulatedDueMs = startMs + 100;
  injectAtMs = startMs + 50; // Synthetic event via the existing sampler queue.
  Serial.printf("{\"bench\":\"start\",\"id\":%lu,\"mode\":\"%s\",\"ms\":%lu,\"rssi\":%d,\"free\":%lu,\"largest\":%lu}\n",
    (unsigned long)number, polling ? "B" : "A", (unsigned long)startMs,
    WiFi.RSSI(), (unsigned long)minFree, (unsigned long)minLargest);
  active = true;
}
void endConnection(bool ok, WiFiClientSecure& client) {
  sample(); active = false;
  Serial.printf("{\"bench\":\"verification\",\"epoch\":%lu,\"authmode\":%u,\"hostname_matched\":%s,\"trust_der_sha256\":\"",
    (unsigned long)time(nullptr), authmode, hostnameMatched ? "true":"false");
  printHash(trustHash); Serial.print("\",\"peer_der_sha256\":[");
  for (unsigned i=0;i<peerCount;++i) {
    if (i) Serial.print(','); Serial.print('"'); printHash(peerHash[i]); Serial.print('"');
  }
  Serial.println("]}");
  char error[128]; const int code = client.lastError(error, sizeof(error));
  Serial.printf("{\"bench\":\"connect\",\"id\":%lu,\"mode\":\"%s\",\"ms\":%lu,\"ok\":%s,\"dns_ms\":%lu,\"tcp_us\":%lu,\"tls_us\":%lu,\"block_ms\":%lu,\"error\":%d,\"tls_result\":%d,\"verify_flags\":%lu,\"min_internal_default\":%lu,\"min_largest_internal_default\":%lu,\"min_largest_8bit\":%lu,\"stack_free\":%lu,\"sample_period_ms\":5}\n",
    (unsigned long)number, polling ? "B" : "A", (unsigned long)millis(), ok ? "true":"false",
    (unsigned long)dnsMs, (unsigned long)(tcpEndUs-tcpStartUs),
    (unsigned long)(tlsEndUs-tlsStartUs), (unsigned long)(millis()-startMs), code,
    tlsResult, (unsigned long)verifyFlags, (unsigned long)minFree,
    (unsigned long)minLargest, (unsigned long)min8,
    (unsigned long)uxTaskGetStackHighWaterMark(nullptr));
  if (!ok) halted = true; // One failure ends this variant, not hours of retries.
}
void requestSent() { sentMs = millis(); }
void headers(unsigned status) {
  Serial.printf("{\"bench\":\"headers\",\"id\":%lu,\"mode\":\"%s\",\"status\":%u,\"http_ms\":%lu,\"total_ms\":%lu}\n",
    (unsigned long)number, polling ? "B":"A", status,
    (unsigned long)(millis()-sentMs), (unsigned long)(millis()-startMs));
}
void complete(bool ok) {
  Serial.printf("{\"bench\":\"complete\",\"id\":%lu,\"mode\":\"%s\",\"ok\":%s,\"total_ms\":%lu,\"free\":%lu,\"largest\":%lu}\n",
    (unsigned long)number, polling ? "B":"A", ok ? "true":"false",
    (unsigned long)(millis()-startMs), (unsigned long)heap_caps_get_free_size(caps),
    (unsigned long)heap_caps_get_largest_free_block(caps));
  if (!ok) halted = true;
}
bool expired() { return sentMs && millis()-startMs > 15000; }
void evaluate() {
  const uint32_t now = millis();
  if (lastEvaluationMs && now-lastEvaluationMs > 500)
    Serial.printf("{\"bench\":\"evaluation_gap\",\"ms\":%lu,\"gap_ms\":%lu}\n",
      (unsigned long)now, (unsigned long)(now-lastEvaluationMs));
  lastEvaluationMs = now;
  if (simulatedDueMs && int32_t(now-simulatedDueMs)>=0) {
    const uint32_t delayMs = now-simulatedDueMs;
    // Separate pure-core engine, RAM-only configuration and synthetic time.
    // Never touches AlarmService, settings, RTC or any audio callback.
    alarmclock::AlarmEngine simulated(alarmclock::AlarmConfig(true,6,55,127,10,0));
    simulated.setHardwareAllowed(true);
    alarmclock::ClockSample due(true,1794290100+delayMs/1000,2026,313,2,11,10,
      6+(55+delayMs/60000)/60,(55+delayMs/60000)%60);
    const bool recognized = simulated.update(due);
    Serial.printf("{\"bench\":\"simulated_due\",\"id\":%lu,\"delay_ms\":%lu,\"recognized\":%s,\"audio\":false}\n",
      (unsigned long)number, (unsigned long)delayMs, recognized ? "true":"false");
    simulatedDueMs = 0;
  }
}
} // namespace ntfybench

extern "C" int __real_mbedtls_ssl_handshake(mbedtls_ssl_context*);
extern "C" int __wrap_mbedtls_ssl_handshake(mbedtls_ssl_context* ctx) {
  using namespace ntfybench;
  if (!active || xTaskGetCurrentTaskHandle()!=owner) return __real_mbedtls_ssl_handshake(ctx);
  if (!tlsStartUs) tlsStartUs = micros();
  const int result = __real_mbedtls_ssl_handshake(ctx);
  tlsEndUs = micros(); tlsResult = result;
  verifyFlags = mbedtls_ssl_get_verify_result(ctx);
  if (result == 0 || (result != MBEDTLS_ERR_SSL_WANT_READ && result != MBEDTLS_ERR_SSL_WANT_WRITE)) {
    authmode = ctx->conf->authmode;
    hostnameMatched = ctx->hostname && strcmp(ctx->hostname,"ntfy.cekluka.com")==0;
    if (ctx->conf->ca_chain)
      mbedtls_sha256_ret(ctx->conf->ca_chain->raw.p,ctx->conf->ca_chain->raw.len,trustHash,0);
    peerCount=0;
    for (const mbedtls_x509_crt* cert=mbedtls_ssl_get_peer_cert(ctx);cert && peerCount<3;cert=cert->next)
      mbedtls_sha256_ret(cert->raw.p,cert->raw.len,peerHash[peerCount++],0);
  }
  return result;
}
extern "C" int __real_lwip_connect(int, const sockaddr*, socklen_t);
extern "C" int __wrap_lwip_connect(int fd, const sockaddr* addr, socklen_t len) {
  using namespace ntfybench;
  const bool track = active && xTaskGetCurrentTaskHandle()==owner;
  if (track) { tcpFd = fd; tcpStartUs = micros(); }
  const int result = __real_lwip_connect(fd, addr, len);
  if (track) tcpEndUs = micros();
  return result;
}
extern "C" int __real_lwip_select(int, fd_set*, fd_set*, fd_set*, timeval*);
extern "C" int __wrap_lwip_select(int n, fd_set* r, fd_set* w, fd_set* e, timeval* t) {
  using namespace ntfybench;
  const bool track = active && xTaskGetCurrentTaskHandle()==owner && tcpFd>=0 &&
                     w && FD_ISSET(tcpFd,w) && !tlsStartUs;
  const int result = __real_lwip_select(n,r,w,e,t);
  if (track) tcpEndUs = micros();
  return result;
}
#endif

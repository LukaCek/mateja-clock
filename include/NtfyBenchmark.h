#pragma once
#if defined(MATEJA_NTFY_ARCH_BENCHMARK)
#include <Arduino.h>
#include <WiFiClientSecure.h>
namespace ntfybench {
extern bool polling;
extern bool halted;
extern uint32_t dnsMs;
extern volatile uint32_t injectAtMs;
extern volatile uint32_t injectedCaptureMs;
void beginConnection();
void endConnection(bool ok, WiFiClientSecure& client);
void requestSent();
void headers(unsigned status);
void complete(bool ok);
void sample();
void evaluate();
bool expired();
}
#else
namespace ntfybench {
inline void requestSent() {}
inline void headers(unsigned) {}
}
#endif

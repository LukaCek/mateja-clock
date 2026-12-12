#pragma once
#include <WiFiClientSecure.h>
#include "PinnedTlsCleanup.h"

// Arduino-ESP32 2.0.17 stop_ssl_socket() zeroes the context, leaving fd=0.
// HTTPClient::end() may already have stopped it before this destructor. Never
// close fd=0 on that second teardown, and never mask a live socket before stop.
// socket() in this pinned framework deliberately restores socket=-1.
class OwnedSecureClient final : public WiFiClientSecure {
 public:
  ~OwnedSecureClient() {
    finishPinnedTlsContext(*this);
    // Base destructor frees the context, without closing fd=0.
  }
};

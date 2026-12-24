#pragma once
#include <cstdint>

// Arduino-ESP32 2.0.17: secure setters take SECONDS; connect(..., timeout)
// takes MILLISECONDS. Stream::setTimeout is a different, millisecond API.
namespace ntfytimeouts {
constexpr uint32_t kHandshakeSeconds = 3;
// Stock 3 s expired in WANT_READ; Tiny WAV qualification reached verified
// HTTP around 7–8 s while leaving enough heap to ring during owner cleanup.
// The production Wi-Fi audio candidate repeatedly hit the 10 s TLS deadline;
// a 15 s bound completed a measured 11.145 s handshake. Six physical scheduled
// alarm tests during TLS handshake confirmed sound, memory, and reconnect.
constexpr uint32_t kTinyWavHandshakeSeconds = 15;
constexpr int32_t kTcpConnectMs = 3000;
constexpr uint32_t kStreamSocketSeconds = 2;
constexpr uint32_t kAckSocketSeconds = 5;
constexpr uint32_t kAckResponseMs = 5000;
constexpr uint32_t kHttpHeaderMs = 5000;
template <class Client> void configureConnect(
    Client& client, uint32_t handshakeSeconds = kHandshakeSeconds) {
  client.setHandshakeTimeout(handshakeSeconds);
  client.setTimeout(static_cast<uint32_t>(kTcpConnectMs / 1000));
}
template <class Client> void configureRead(Client& client, bool ack) {
  client.setTimeout(ack ? kAckSocketSeconds : kStreamSocketSeconds);
}
}  // namespace ntfytimeouts

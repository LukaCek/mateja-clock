#pragma once
#include <cstdint>

// Pinned start_ssl_client can return zero on a post-handshake verification
// failure. A media transport must have a live matching fd and zero flags.
inline bool portalPeerVerified(int result,int fd,uint32_t flags) {
  return result>0 && fd==result && flags==0;
}
// Specific to Arduino-ESP32 2.0.17's zeroed fd after stop_ssl_socket().
template <class Client> void finishPinnedTlsContext(Client& client) {
  if (client.fd()==0) client.socket();
  client.stop();
  client.socket();
}

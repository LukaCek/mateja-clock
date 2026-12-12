#pragma once
// Specific to Arduino-ESP32 2.0.17's zeroed fd after stop_ssl_socket().
template <class Client> void finishPinnedTlsContext(Client& client) {
  if (client.fd()==0) client.socket();
  client.stop();
  client.socket();
}

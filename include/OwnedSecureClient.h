#pragma once
#include <WiFiClientSecure.h>
#include <lwip/sockets.h>
#include "PinnedTlsCleanup.h"

// Arduino-ESP32 2.0.17 stop_ssl_socket() zeroes the context, leaving fd=0.
// HTTPClient::end() may already have stopped it before this destructor. Never
// close fd=0 on that second teardown, and never mask a live socket before stop.
// socket() in this pinned framework deliberately restores socket=-1.
class OwnedSecureClient final : public WiFiClientSecure {
 public:
  // Media-only equivalent of pinned 2.0.17 hostname connect. Do not call
  // WiFiClientSecure::connect here: its negative path frees the TLS context
  // before the verification flags can be inspected. This fresh client is
  // used solely through raw portalRead/WriteStep, not the base _connected.
  bool portalConnect(const char* hostname,uint16_t port,int timeout,int& rc,uint32_t& flags) {
    rc=MBEDTLS_ERR_NET_UNKNOWN_HOST; flags=UINT32_MAX;
    if(_use_insecure||(!_CA_cert&&!_use_ca_bundle))return false;
    IPAddress address;
    if(!WiFi.hostByName(hostname,address))return false;
    rc=start_ssl_client(sslclient,address,port,hostname,timeout,_CA_cert,_use_ca_bundle,
                        _cert,_private_key,nullptr,nullptr,false,_alpn_protos);
    // On other failures the session may not have been created at all.
    if(rc>=0||rc==MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
      flags=mbedtls_ssl_get_verify_result(&sslclient->ssl_ctx);
    return portalPeerVerified(rc,fd(),flags);
  }
  // Portal media owns this context until teardown. Arduino 2.0.17 write()
  // hides negative mbedTLS errors and stops immediately; expose one bounded
  // nonblocking TLS step so the caller can honor its cancellation deadline.
  int portalWriteStep(const uint8_t* data, size_t n) {
    if (fd() <= 0) return MBEDTLS_ERR_SSL_CONN_EOF;
    return mbedtls_ssl_write(&sslclient->ssl_ctx, data, n);
  }
  int portalReadStep(uint8_t* data, size_t n) {
    if(fd() <= 0) return MBEDTLS_ERR_SSL_CONN_EOF;
    return mbedtls_ssl_read(&sslclient->ssl_ctx, data, n);
  }
  // The socket is nonblocking. Wait in short bounded slices rather than
  // spinning on WANT_WRITE, without calling mbedtls_ssl_read while a write
  // is outstanding (the TLS library requires the same write arguments).
  void portalWait(int want) {
    const int sock=fd();if(sock<=0)return;
    fd_set readers,writers;FD_ZERO(&readers);FD_ZERO(&writers);
    if(want==MBEDTLS_ERR_SSL_WANT_READ)FD_SET(sock,&readers);else FD_SET(sock,&writers);
    timeval timeout{0,100000};
    select(sock+1,&readers,&writers,nullptr,&timeout);
  }
  void portalSocketState(int& readable,int& writable,int& incoming,int& socketError,bool terminal) {
    readable=writable=incoming=socketError=-1;
    const int sock=fd();if(sock<=0)return;
    fd_set readers,writers;FD_ZERO(&readers);FD_ZERO(&writers);FD_SET(sock,&readers);FD_SET(sock,&writers);
    timeval timeout{0,0};
    if(select(sock+1,&readers,&writers,nullptr,&timeout)>=0){readable=FD_ISSET(sock,&readers);writable=FD_ISSET(sock,&writers);}
    int waiting=0;if(lwip_ioctl(sock,FIONREAD,&waiting)==0)incoming=waiting;
    // SO_ERROR reads/clears the pending socket error. Only read at terminal.
    if(terminal){int error=0;socklen_t size=sizeof(error);if(getsockopt(sock,SOL_SOCKET,SO_ERROR,&error,&size)==0)socketError=error;}
  }
  ~OwnedSecureClient() {
    finishPinnedTlsContext(*this);
    // Base destructor frees the context, without closing fd=0.
  }
};

#pragma once
// The pinned HTTPClient::end() leaves its borrowed _client pointer intact when
// the peer is already disconnected. Detach before destroying a lazy client.
template <class HttpBase> class DetachingHttpClient : public HttpBase {
 public:
  void end() { HttpBase::end(); this->_client = nullptr; }
  ~DetachingHttpClient() { end(); }
};

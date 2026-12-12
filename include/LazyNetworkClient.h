#pragma once
#include <memory>
#include <new>
#include "NetworkLease.h"

template <class Client> class LazyNetworkClient {
 public:
  explicit LazyNetworkClient(NetworkOwner owner) : owner_(owner) {}
  ~LazyNetworkClient() { reset(); }
  bool acquire() {
    if (client_) return true;
    if (!networkLease().acquire(owner_)) return false;
    client_.reset(new (std::nothrow) Client());
    if (!client_) { networkLease().release(owner_); return false; }
    return true;
  }
  void reset() {
    if (!client_) return;
    client_.reset(); // Destructor/stop owns the socket until this returns.
    networkLease().release(owner_);
  }
  Client* get() const { return client_.get(); }
  Client* operator->() const { return client_.get(); }
  explicit operator bool() const { return bool(client_); }
 private:
  NetworkOwner owner_;
  std::unique_ptr<Client> client_;
};

#pragma once
#include <atomic>
#include <cstdint>

enum class NetworkOwner : uint8_t { None, Ntfy, Ota, Immich, Setup, LocalMemory };

// Nonblocking admission token. It is not a client mutex: only the successful
// owner may use/destroy its client, and destruction precedes token release.
class NetworkLease {
 public:
  bool acquire(NetworkOwner owner) {
    if (owner == NetworkOwner::None) return false;
    NetworkOwner expected = NetworkOwner::None;
    return owner_.compare_exchange_strong(expected, owner);
  }
  bool release(NetworkOwner owner) {
    if (owner == NetworkOwner::None) return false;
    return owner_.compare_exchange_strong(owner, NetworkOwner::None);
  }
  NetworkOwner owner() const { return owner_.load(); }
 private:
  std::atomic<NetworkOwner> owner_{NetworkOwner::None};
};

NetworkLease& networkLease();

#pragma once
#include <new>
namespace otahttp {
// Single owner, no exposed HTTP pointer survives this call. Destroy while
// its borrowed TLS object is still alive; its detaching destructor is safe
// even if HTTPClient::end() leaves a disconnected _client pointer intact.
// Reconstruct in the original storage, after freeing the TLS allocations.
template<class Http,class Tls> void renew(Http& http,Tls& tls){
  http.~Http();
  tls.reset();
  ::new (static_cast<void*>(&http)) Http();
}
}

#pragma once
#include <stdint.h>

class PortalWifi;
class TimeService;
class ImmichSyncService;
class NtfyClient;
class AnniversaryState;
class OtaService;
namespace ntfyconfig { struct Config; }

class PortalServices {
 public:
  static void attach(ImmichSyncService* sync);
  static void notifications(NtfyClient&, ntfyconfig::Config*);
  static void anniversaryDate(AnniversaryState*, TimeService&);
  static void updates(OtaService*);
  static bool drained();
  ~PortalServices();
  void submit(PortalWifi&, char* body);
  void tick(PortalWifi&, TimeService&, uint32_t now);
  const char* describe(const PortalWifi&);
  bool busy() const;
 private:
  const char* result_ = "";
  char* response_ = nullptr;
  char* albums_ = nullptr;
};

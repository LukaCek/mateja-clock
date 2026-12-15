#pragma once
#include <stdint.h>
#include "PortalOtaPolicy.h"
#include "MelodyUpload.h"

class PortalWifi;
class TimeService;
class ImmichSyncService;
class NtfyClient;
class AnniversaryState;
class OtaService;
class RtcLinkService;
namespace ntfyconfig { struct Config; }

class PortalServices {
 public:
  static void attach(ImmichSyncService* sync);
  static void notifications(NtfyClient&, ntfyconfig::Config*);
  static void anniversaryDate(AnniversaryState*, TimeService&);
  static void updates(OtaService*);
  static void device(RtcLinkService&, bool mounted);
  static void capture();
  static bool drained();
  ~PortalServices();
  void submit(PortalWifi&, char* body);
  void tick(PortalWifi&, TimeService&, uint32_t now);
  const char* describe(const PortalWifi&);
  bool busy() const;
  bool otaStaged() const { return otaAction_ != portalota::Action::None; }
  void commitOtaOnClose();
 private:
  portalota::Action otaAction_ = portalota::Action::None;
  const char* result_ = "";
  char* response_ = nullptr;
  char* albums_ = nullptr;
  MelodyUpload melodyUpload_;
  uint16_t melodyMask_ = 1;
  bool melodyScanned_ = false;
  bool chunkReply_ = false;
  char chunkJson_[224]{};
};

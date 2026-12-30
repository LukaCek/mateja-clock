#pragma once
#include <stdint.h>
#include <stddef.h>
#include "PortalOtaPolicy.h"
#include "LocalUploadBatch.h"

class PortalWifi;
class AlarmService;
class AlarmAudio;
class BrightnessService;
class TimeService;
class ImmichSyncService;
class NtfyClient;
class MessageService;
class AnniversaryState;
class OtaService;
class RtcLinkService;
namespace ntfyconfig { struct Config; }

class PortalServices {
 public:
  static void attach(ImmichSyncService* sync);
  static void notifications(NtfyClient&, ntfyconfig::Config*);
  static void temporaryInbox(MessageService&);
  const char* inboxMaintenance(char* body);
  static void anniversaryDate(AnniversaryState*, TimeService&);
  static void updates(OtaService*);
  static void device(RtcLinkService&, bool mounted);
  static void capture();
  static void prepareLocal();
  static bool backgroundDemand(bool allowed);
  static void requestUploadBatch(bool explicitClose=false);
  static const char* retryReviewedLocal(const char* exactId,bool portal=false);
  static void cancelUploadBatch();
  static localupload::Progress uploadBatchProgress();
  static void backgroundTick(TimeService&,bool allowed,bool parked);
  static void clockSettings(AlarmService&, AlarmAudio&, BrightnessService&, int (*minutesUntilAlarm)());
  bool mediaStart(size_t bytes);
  bool mediaWrite(const uint8_t*,size_t);
  void mediaFinish(PortalWifi&);
  void mediaAbort();
  static bool drained();
  ~PortalServices();
  void submit(PortalWifi&, char* body);
  void tick(PortalWifi&, TimeService&, uint32_t now);
  const char* describe(const PortalWifi&);
  bool busy() const;
  bool mediaActive() const;
  bool mediaNeedsStationOnly(uint32_t now) const;
  const char* describeProgress(const PortalWifi&, unsigned seconds, bool extend, bool finishing);
  const char* gallery(char* body);
  bool thumbnail(char* body,char* path,size_t capacity);
  const char* deletePhoto(char* body);
  bool soundPreviewAvailable() const;
  bool soundDeleteAvailable() const;
  bool soundPreviewPath(char* body,char* path,size_t capacity);
  bool anniversaryPreviewAvailable() const;
  bool anniversaryPreviewQueued() const { return anniversaryPreviewQueued_; }
  bool otaStaged() const { return otaAction_ != portalota::Action::None; }
  void commitOtaOnClose();
 private:
  bool anniversaryPreviewQueued_=false;
  portalota::Action otaAction_ = portalota::Action::None;
  const char* result_ = "";
  const char* mediaResult_ = "";
  const char* mediaKind_ = "";
  char progress_[640]{};
  char gallery_[1024]{};
  char* response_ = nullptr;
  char* albums_ = nullptr;
  size_t soundPage_=0;
  int localSlot_=-1;bool localNeedsFrame_=false;
};

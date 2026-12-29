#pragma once

#include <Arduino.h>

#include "AnniversaryLogic.h"
#include "ImmichSyncLogic.h"

class AnniversaryState {
 public:
  enum class MonthStatus : uint8_t { kNone, kPending, kReady };

  AnniversaryState() = default;
  ~AnniversaryState();
  AnniversaryState(const AnniversaryState&) = delete;
  AnniversaryState& operator=(const AnniversaryState&) = delete;

  bool begin(bool sdMounted);
  bool ensureMonth(int monthKey);
  bool completeLocal(int monthKey, bool allowEmpty);
  bool completeSync(int monthKey, const char* const* newIds,
                    uint16_t newCount);
  bool markViewed();
  bool setStart(const anniversary::RelationshipDate& date);
  // Reconcile against the reader-visible generation, including during
  // post-reload cleanup when completion has not yet been delivered.
  bool prepareGallery();

  const anniversary::RelationshipDate& relationshipDate() const {
    return relationshipDate_;
  }
  int monthKey() const { return monthKey_; }
  MonthStatus status() const { return status_; }
  bool pending() const { return status_ == MonthStatus::kPending; }
  bool invitationReady() const {
    return status_ == MonthStatus::kReady && !viewed_;
  }
  bool viewed() const { return viewed_; }
  uint16_t revealCount() const { return revealCount_; }
  uint16_t baselineCount() const { return baselineCount_; }
  const char* revealId(uint16_t index) const;

 private:
  bool load(const char* path);
  bool save();
  bool write(const char* path) const;
  bool recover();
  bool refreshBaselineFromCommittedState();
  bool addReveal(const char* id);
  bool reserveReveal(uint16_t count);

  bool sdMounted_ = false;
  anniversary::RelationshipDate relationshipDate_;
  int monthKey_ = 0;
  MonthStatus status_ = MonthStatus::kNone;
  bool viewed_ = false;
  uint16_t baselineCount_ = 0;
  uint16_t revealCount_ = 0;
  char (*revealIds_)[immichsync::kMaxAssetIdBytes] = nullptr;
  uint16_t revealCapacity_ = 0;
};

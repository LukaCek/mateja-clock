#include "AnniversaryState.h"
#include "DeviceStore.h"

#include <ArduinoJson.h>
#include <SD.h>

#include <cstring>
#include <new>

#include "SdArbiter.h"
#include "PhotoService.h"

namespace {
constexpr char kPath[] = "/clock/anniversary.json";
constexpr char kTempPath[] = "/clock/anniversary.tmp";
constexpr char kPreviousPath[] = "/clock/anniversary.prev";
constexpr uint32_t kSdWaitMs = 25;

// Avoid an SD available()/read() pair per byte on each verification pass.
class Lines {
 public:
  explicit Lines(File& file) : file_(file) {}
  bool next(char* output, size_t capacity) {
    size_t used = 0;
    for (;;) {
      if (pos_ == end_) {
        pos_ = 0;
        end_ = file_.read(buffer_, sizeof(buffer_));
        if (!end_ || end_ > sizeof(buffer_)) break;
      }
      const char value = buffer_[pos_++];
      if (value == '\n') break;
      if (value == '\r') continue;
      if (used + 1 >= capacity) return false;
      output[used++] = value;
    }
    output[used] = '\0';
    return used != 0;
  }
 private:
  File& file_;
  uint8_t buffer_[512];
  size_t pos_ = 0, end_ = 0;
};

const char* statusName(AnniversaryState::MonthStatus status) {
  switch (status) {
    case AnniversaryState::MonthStatus::kPending: return "pending";
    case AnniversaryState::MonthStatus::kReady: return "ready";
    default: return "none";
  }
}
}  // namespace

AnniversaryState::~AnniversaryState() { delete[] revealIds_; }

bool AnniversaryState::reserveReveal(uint16_t count) {
  if (count <= revealCapacity_) return true;
  if (count > immichsync::kMaxAssets) return false;
  auto* next = new (std::nothrow)
      char[count][immichsync::kMaxAssetIdBytes]();
  if (!next) return false;
  for (uint16_t i = 0; i < revealCount_; ++i) {
    std::strcpy(next[i], revealIds_[i]);
  }
  delete[] revealIds_;
  revealIds_ = next;
  revealCapacity_ = count;
  return true;
}

bool AnniversaryState::setStart(const anniversary::RelationshipDate& date) {
  // Only the duration origin changes. History stays in the existing SD generation.
  if (!storage::saveRelationship(date)) return false;
  relationshipDate_ = date;
  return true;
}

bool AnniversaryState::begin(bool sdMounted) {
  sdMounted_ = sdMounted;
  if (!sdMounted_) return false;
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;
  if (!recover()) return false;
  if (SD.exists(kPath)) return load(kPath) && storage::relationship(relationshipDate_);
  if (!storage::relationship(relationshipDate_)) return false;
  // Conservative first deployment: every currently committed asset is old.
  if (!refreshBaselineFromCommittedState()) return false;
  return save();
}

bool AnniversaryState::recover() {
  if (SD.exists(kPath) && load(kPath)) {
    SD.remove(kTempPath);
    SD.remove(kPreviousPath);
    return true;
  }
  if (SD.exists(kPreviousPath) && load(kPreviousPath)) {
    SD.remove(kPath);
    if (!SD.rename(kPreviousPath, kPath)) return false;
    SD.remove(kTempPath);
    return load(kPath);
  }
  SD.remove(kTempPath);
  return !SD.exists(kPath) && !SD.exists(kPreviousPath);
}

bool AnniversaryState::load(const char* path) {
  File file = SD.open(path, FILE_READ);
  Lines lines(file);
  char line[256];
  if (!file || !lines.next(line, sizeof(line))) {
    if (file) file.close();
    return false;
  }
  StaticJsonDocument<256> header;
  if (deserializeJson(header, line) || header.overflowed() ||
      header["version"] != 1 || !header["relationship_year"].is<int>() ||
      !header["relationship_month"].is<int>() ||
      !header["relationship_day"].is<int>() ||
      !header["month_key"].is<int>() || !header["status"].is<const char*>() ||
      !header["viewed"].is<bool>() || !header["baseline_count"].is<uint16_t>() ||
      !header["reveal_count"].is<uint16_t>()) {
    file.close();
    return false;
  }
  anniversary::RelationshipDate relationship(
      header["relationship_year"].as<int>(),
      header["relationship_month"].as<int>(), header["relationship_day"].as<int>());
  const int key = header["month_key"].as<int>();
  const char* statusText = header["status"];
  const uint16_t expectedBaseline = header["baseline_count"].as<uint16_t>();
  const uint16_t expectedReveal = header["reveal_count"].as<uint16_t>();
  if (!anniversary::validRelationshipDate(relationship) || key < 0 ||
      expectedBaseline > immichsync::kMaxAssets ||
      expectedReveal > immichsync::kMaxAssets) {
    file.close();
    return false;
  }
  if (!reserveReveal(expectedReveal)) { file.close(); return false; }
  MonthStatus status = MonthStatus::kNone;
  if (std::strcmp(statusText, "pending") == 0) status = MonthStatus::kPending;
  else if (std::strcmp(statusText, "ready") == 0) status = MonthStatus::kReady;
  else if (std::strcmp(statusText, "none") != 0) {
    file.close();
    return false;
  }
  uint16_t baseline = 0;
  uint16_t reveal = 0;
  while (lines.next(line, sizeof(line))) {
    StaticJsonDocument<128> item;
    if (deserializeJson(item, line) || item.overflowed() ||
        !item["kind"].is<const char*>() || !item["id"].is<const char*>()) {
      file.close();
      return false;
    }
    const char* kind = item["kind"];
    const char* id = item["id"];
    if (!id[0] || std::strlen(id) >= immichsync::kMaxAssetIdBytes) {
      file.close();
      return false;
    }
    if (std::strcmp(kind, "baseline") == 0) {
      if (baseline >= immichsync::kMaxAssets) { file.close(); return false; }
      ++baseline;
    } else if (std::strcmp(kind, "reveal") == 0) {
      if (reveal >= immichsync::kMaxAssets) { file.close(); return false; }
      if (!reserveReveal(static_cast<uint16_t>(reveal + 1))) {
        file.close(); return false;
      }
      for (uint16_t i = 0; i < reveal; ++i) {
        if (std::strcmp(revealIds_[i], id) == 0) { file.close(); return false; }
      }
      std::strcpy(revealIds_[reveal++], id);
    } else {
      file.close();
      return false;
    }
  }
  file.close();
  if (baseline != expectedBaseline || reveal != expectedReveal) return false;
  relationshipDate_ = relationship;
  monthKey_ = key;
  status_ = status;
  viewed_ = header["viewed"].as<bool>();
  baselineCount_ = baseline;
  revealCount_ = reveal;
  return true;
}

bool AnniversaryState::write(const char* path) const {
  SD.remove(path);
  File file = SD.open(path, FILE_WRITE);
  if (!file) return false;
  file.printf("{\"version\":1,\"relationship_year\":%d,"
              "\"relationship_month\":%d,\"relationship_day\":%d,"
              "\"month_key\":%d,\"status\":\"%s\",\"viewed\":%s,"
              "\"baseline_count\":%u,\"reveal_count\":%u}\n",
              relationshipDate_.year, relationshipDate_.month,
              relationshipDate_.day, monthKey_, statusName(status_),
              viewed_ ? "true" : "false", baselineCount_, revealCount_);
  File committed = SD.open(PhotoService::committedStatePath(), FILE_READ);
  Lines lines(committed);
  char line[256];
  uint16_t writtenBaseline = 0;
  if (!committed || !lines.next(line, sizeof(line))) {
    if (committed) committed.close();
    file.close();
    return false;
  }
  while (lines.next(line, sizeof(line))) {
    StaticJsonDocument<256> item;
    if (deserializeJson(item, line) || !item["id"].is<const char*>()) {
      committed.close(); file.close(); return false;
    }
    const char* id = item["id"];
    if (!id[0] || std::strlen(id) >= immichsync::kMaxAssetIdBytes ||
        writtenBaseline >= baselineCount_) {
      committed.close(); file.close(); return false;
    }
    file.printf("{\"kind\":\"baseline\",\"id\":\"%s\"}\n", id);
    ++writtenBaseline;
  }
  committed.close();
  if (writtenBaseline != baselineCount_) { file.close(); return false; }
  for (uint16_t i = 0; i < revealCount_; ++i) {
    file.printf("{\"kind\":\"reveal\",\"id\":\"%s\"}\n", revealIds_[i]);
  }
  file.flush();
  const bool ok = file.getWriteError() == 0;
  file.close();
  return ok;
}

bool AnniversaryState::save() {
  if (!sdMounted_ || !write(kTempPath)) return false;
  AnniversaryState verified;
  verified.sdMounted_ = true;
  if (!verified.load(kTempPath)) { SD.remove(kTempPath); return false; }
  SD.remove(kPreviousPath);
  if (SD.exists(kPath) && !SD.rename(kPath, kPreviousPath)) return false;
  if (!SD.rename(kTempPath, kPath) || !load(kPath)) {
    SD.remove(kPath);
    if (SD.exists(kPreviousPath)) SD.rename(kPreviousPath, kPath);
    load(kPath);
    return false;
  }
  SD.remove(kPreviousPath);
  return true;
}

bool AnniversaryState::refreshBaselineFromCommittedState() {
  uint16_t count = 0;
  bool present[immichsync::kMaxAssets] = {};
  File file = SD.open(PhotoService::committedStatePath(), FILE_READ);
  Lines lines(file);
  char line[256];
  if (!file) return false;
  if (!lines.next(line, sizeof(line))) { file.close(); return false; }
  StaticJsonDocument<256> header;
  if (deserializeJson(header, line) || !header["records"].is<uint16_t>()) return false;
  const uint16_t expected = header["records"];
  while (lines.next(line, sizeof(line))) {
    StaticJsonDocument<256> item;
    if (deserializeJson(item, line) || !item["id"].is<const char*>()) {
      file.close(); return false;
    }
    const char* id = item["id"];
    if (!id[0] || std::strlen(id) >= immichsync::kMaxAssetIdBytes ||
        count >= immichsync::kMaxAssets) { file.close(); return false; }
    for (uint16_t i = 0; i < revealCount_; ++i) {
      if (!std::strcmp(id, revealIds_[i])) present[i] = true;
    }
    ++count;
  }
  file.close();
  if (count < 2 || count != expected) return false;
  baselineCount_ = count;
  uint16_t kept = 0;
  for (uint16_t i = 0; i < revealCount_; ++i) {
    if (!present[i]) continue;
    if (i != kept) std::memmove(revealIds_[kept], revealIds_[i], sizeof(revealIds_[i]));
    ++kept;
  }
  revealCount_ = kept;
  return true;
}

bool AnniversaryState::prepareGallery() {
  SdArbiter::Guard sd(kSdWaitMs);
  return sd && invitationReady() && refreshBaselineFromCommittedState();
}

bool AnniversaryState::ensureMonth(int key) {
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;
  if (key <= 0) return false;
  if (monthKey_ == key) return true;
  monthKey_ = key;
  status_ = MonthStatus::kPending;
  viewed_ = false;
  revealCount_ = 0;
  return save();
}

bool AnniversaryState::addReveal(const char* id) {
  if (!id || !id[0] || std::strlen(id) >= immichsync::kMaxAssetIdBytes) return false;
  for (uint16_t i = 0; i < revealCount_; ++i) {
    if (std::strcmp(revealIds_[i], id) == 0) return true;
  }
  if (revealCount_ >= immichsync::kMaxAssets) return false;
  if (!reserveReveal(static_cast<uint16_t>(revealCount_ + 1))) return false;
  std::strcpy(revealIds_[revealCount_++], id);
  return true;
}

bool AnniversaryState::completeSync(int key, const char* const* newIds,
                                    uint16_t newCount) {
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;
  if (key != monthKey_ || newCount > immichsync::kMaxAssets) return false;
  if (!refreshBaselineFromCommittedState()) return false;
  for (uint16_t i = 0; i < newCount; ++i) {
    if (!addReveal(newIds[i])) return false;
  }
  status_ = MonthStatus::kReady;
  if (save()) return true;
  load(kPath);
  return false;
}

bool AnniversaryState::markViewed() {
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;
  if (status_ != MonthStatus::kReady) return false;
  viewed_ = true;
  if (save()) return true;
  viewed_ = false;
  return false;
}

const char* AnniversaryState::revealId(uint16_t index) const {
  return index < revealCount_ ? revealIds_[index] : nullptr;
}

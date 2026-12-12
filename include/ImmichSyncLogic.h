#pragma once

#include <cstddef>
#include <cstdint>

namespace immichsync {

constexpr std::uint32_t kUnsafeRetryMs = 5U * 1000U;
constexpr int kMinimumAlarmMarginMinutes = 60;

constexpr char kCanonicalAlbumName[] = "Mateja CLK";
constexpr std::size_t kMaxAssets = 128;
constexpr std::size_t kMaxAssetIdBytes = 40;
constexpr std::size_t kMaxTimestampBytes = 40;
constexpr std::size_t kMaxChecksumBytes = 96;
constexpr std::size_t kMaxEditFingerprintBytes = 512;
constexpr std::size_t kMaxEdits = 16;
constexpr std::size_t kMaxEditParameters = 16;
constexpr std::size_t kMaxEditIdBytes = 40;
constexpr std::size_t kMaxActionBytes = 32;
constexpr std::size_t kMaxParameterNameBytes = 32;
constexpr std::size_t kMaxParameterValueBytes = 96;

struct EditParameter {
  char name[kMaxParameterNameBytes] = {0};
  char value[kMaxParameterValueBytes] = {0};
};

struct Edit {
  // Immich's edit identifier is transport metadata and is not fingerprinted.
  char id[kMaxEditIdBytes] = {0};
  char action[kMaxActionBytes] = {0};
  EditParameter parameters[kMaxEditParameters];
  std::size_t parameterCount = 0;
};

// Produces an unambiguous canonical input. Edit order is significant, while
// parameter order is canonicalized by field name. A parameter named "id" is
// excluded along with Edit::id.
bool buildCanonicalEditFingerprintInput(
    const Edit* edits, std::size_t editCount,
    char* output, std::size_t outputCapacity);

struct RemoteAsset {
  char id[kMaxAssetIdBytes] = {0};
  char updatedAt[kMaxTimestampBytes] = {0};
  char checksum[kMaxChecksumBytes] = {0};
  bool isEdited = false;
  char editFingerprint[kMaxEditFingerprintBytes] = {0};
  bool complete = false;
};

struct LocalAsset {
  char id[kMaxAssetIdBytes] = {0};
  char updatedAt[kMaxTimestampBytes] = {0};
  char checksum[kMaxChecksumBytes] = {0};
  bool isEdited = false;
  char editFingerprint[kMaxEditFingerprintBytes] = {0};
  bool complete = false;
};

enum class FetchStatus : std::uint8_t {
  kComplete,
  kAlbumNotFound,
  kError,
  kMalformed,
};

struct RemoteSnapshot {
  char albumName[sizeof(kCanonicalAlbumName)] = {0};
  FetchStatus status = FetchStatus::kError;
  bool paginationComplete = false;
  std::size_t expectedAssetCount = 0;
  RemoteAsset assets[kMaxAssets];
  std::size_t assetCount = 0;
};

struct LocalSnapshot {
  LocalAsset assets[kMaxAssets];
  std::size_t assetCount = 0;
  std::size_t lastSuccessfulRemoteCount = 0;
};

enum class DiffAction : std::uint8_t {
  kAdd,
  kUpdate,
  kRemove,
  kUnchanged,
};

struct DiffEntry {
  DiffAction action = DiffAction::kUnchanged;
  char assetId[kMaxAssetIdBytes] = {0};
  std::size_t remoteIndex = kMaxAssets;
  std::size_t localIndex = kMaxAssets;
};

enum class PlanError : std::uint8_t {
  kNone,
  kAlbumNotFound,
  kFetchError,
  kMalformed,
  kPaginationIncomplete,
  kEmptyRemote,
  kExcessiveAutomaticDrop,
};

struct DiffPlan {
  PlanError error = PlanError::kFetchError;
  DiffEntry entries[kMaxAssets * 2];
  std::size_t entryCount = 0;
  std::size_t addCount = 0;
  std::size_t updateCount = 0;
  std::size_t removeCount = 0;
  std::size_t unchangedCount = 0;
};

// Builds a full deterministic plan: remote add/update/unchanged entries in
// remote order, followed by removals in local order.
DiffPlan buildDiffPlan(const RemoteSnapshot& remote,
                       const LocalSnapshot& local,
                       bool automaticSync);

struct SafetyConditions {
  bool wifiConnected = false;
  bool sdMounted = false;
  bool otaClear = false;
  bool resetClear = false;
  bool alarmArmed = false;
  bool alarmAudio = false;
  int minutesUntilAlarm = 0;
};

bool safeToSync(const SafetyConditions& conditions);
bool automaticShrinkAllowed(std::size_t remoteCount,
                             std::size_t lastSuccessfulRemoteCount);
bool parseNextPage(const char* value, std::uint16_t currentPage,
                   std::uint16_t& nextPage);
}  // namespace immichsync

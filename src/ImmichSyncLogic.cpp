#include "ImmichSyncLogic.h"

#include <cstring>

namespace immichsync {
namespace {

bool terminated(const char* value, std::size_t capacity) {
  return std::memchr(value, '\0', capacity) != nullptr;
}

bool nonEmpty(const char* value, std::size_t capacity) {
  return terminated(value, capacity) && value[0] != '\0';
}

class Writer {
 public:
  Writer(char* output, std::size_t capacity)
      : output_(output), capacity_(capacity) {
    if (output_ != nullptr && capacity_ != 0) {
      output_[0] = '\0';
    }
  }

  bool append(const char* value) {
    if (value == nullptr) {
      return false;
    }
    const std::size_t length = std::strlen(value);
    if (output_ == nullptr || position_ + length >= capacity_) {
      return false;
    }
    std::memcpy(output_ + position_, value, length);
    position_ += length;
    output_[position_] = '\0';
    return true;
  }

  bool appendSize(std::size_t value) {
    char reversed[3 * sizeof(std::size_t) + 1];
    std::size_t length = 0;
    do {
      reversed[length++] = static_cast<char>('0' + value % 10);
      value /= 10;
    } while (value != 0);
    if (output_ == nullptr || position_ + length >= capacity_) {
      return false;
    }
    while (length != 0) {
      output_[position_++] = reversed[--length];
    }
    output_[position_] = '\0';
    return true;
  }

  bool appendFramed(const char* value) {
    return appendSize(std::strlen(value)) && append(":") && append(value);
  }

 private:
  char* output_;
  std::size_t capacity_;
  std::size_t position_ = 0;
};

bool validRemoteAsset(const RemoteAsset& asset) {
  return asset.complete && nonEmpty(asset.id, sizeof(asset.id)) &&
         nonEmpty(asset.updatedAt, sizeof(asset.updatedAt)) &&
         nonEmpty(asset.checksum, sizeof(asset.checksum)) &&
         terminated(asset.editFingerprint, sizeof(asset.editFingerprint)) &&
         (!asset.isEdited || asset.editFingerprint[0] != '\0');
}

bool validLocalAsset(const LocalAsset& asset) {
  return asset.complete && nonEmpty(asset.id, sizeof(asset.id)) &&
         nonEmpty(asset.updatedAt, sizeof(asset.updatedAt)) &&
         nonEmpty(asset.checksum, sizeof(asset.checksum)) &&
         terminated(asset.editFingerprint, sizeof(asset.editFingerprint)) &&
         (!asset.isEdited || asset.editFingerprint[0] != '\0');
}

bool sameVersion(const RemoteAsset& remote, const LocalAsset& local) {
  return std::strcmp(remote.updatedAt, local.updatedAt) == 0 &&
         std::strcmp(remote.checksum, local.checksum) == 0 &&
         remote.isEdited == local.isEdited &&
         std::strcmp(remote.editFingerprint, local.editFingerprint) == 0;
}

template <typename Asset>
bool duplicateIds(const Asset* assets, std::size_t count) {
  for (std::size_t left = 0; left < count; ++left) {
    for (std::size_t right = left + 1; right < count; ++right) {
      if (std::strcmp(assets[left].id, assets[right].id) == 0) {
        return true;
      }
    }
  }
  return false;
}

void addEntry(DiffPlan& plan, DiffAction action, const char* id,
              std::size_t remoteIndex, std::size_t localIndex) {
  DiffEntry& entry = plan.entries[plan.entryCount++];
  entry.action = action;
  std::strcpy(entry.assetId, id);
  entry.remoteIndex = remoteIndex;
  entry.localIndex = localIndex;
  if (action == DiffAction::kAdd) {
    ++plan.addCount;
  } else if (action == DiffAction::kUpdate) {
    ++plan.updateCount;
  } else if (action == DiffAction::kRemove) {
    ++plan.removeCount;
  } else {
    ++plan.unchangedCount;
  }
}

}  // namespace

bool buildCanonicalEditFingerprintInput(const Edit* edits,
                                        std::size_t editCount,
                                        char* output,
                                        std::size_t outputCapacity) {
  Writer writer(output, outputCapacity);
  if ((edits == nullptr && editCount != 0) || editCount > kMaxEdits ||
      !writer.append("edits=") || !writer.appendSize(editCount) ||
      !writer.append(";")) {
    return false;
  }

  for (std::size_t editIndex = 0; editIndex < editCount; ++editIndex) {
    const Edit& edit = edits[editIndex];
    if (!nonEmpty(edit.action, sizeof(edit.action)) ||
        !terminated(edit.id, sizeof(edit.id)) ||
        edit.parameterCount > kMaxEditParameters) {
      return false;
    }

    std::size_t indexes[kMaxEditParameters];
    std::size_t canonicalCount = 0;
    for (std::size_t parameterIndex = 0;
         parameterIndex < edit.parameterCount; ++parameterIndex) {
      const EditParameter& parameter = edit.parameters[parameterIndex];
      if (!nonEmpty(parameter.name, sizeof(parameter.name)) ||
          !terminated(parameter.value, sizeof(parameter.value))) {
        return false;
      }
      if (std::strcmp(parameter.name, "id") == 0) {
        continue;
      }
      std::size_t insertion = canonicalCount;
      while (insertion != 0 &&
             std::strcmp(edit.parameters[indexes[insertion - 1]].name,
                         parameter.name) > 0) {
        indexes[insertion] = indexes[insertion - 1];
        --insertion;
      }
      if ((insertion != 0 &&
           std::strcmp(edit.parameters[indexes[insertion - 1]].name,
                       parameter.name) == 0) ||
          (insertion != canonicalCount &&
           std::strcmp(edit.parameters[indexes[insertion]].name,
                       parameter.name) == 0)) {
        return false;
      }
      indexes[insertion] = parameterIndex;
      ++canonicalCount;
    }

    if (!writer.append("edit=") || !writer.appendSize(editIndex) ||
        !writer.append(";action=") || !writer.appendFramed(edit.action) ||
        !writer.append(";fields=") || !writer.appendSize(canonicalCount) ||
        !writer.append(";")) {
      return false;
    }
    for (std::size_t fieldIndex = 0; fieldIndex < canonicalCount;
         ++fieldIndex) {
      const EditParameter& parameter = edit.parameters[indexes[fieldIndex]];
      if (!writer.append("field=") || !writer.appendFramed(parameter.name) ||
          !writer.append("=") || !writer.appendFramed(parameter.value) ||
          !writer.append(";")) {
        return false;
      }
    }
  }
  return true;
}

DiffPlan buildDiffPlan(const RemoteSnapshot& remote,
                       const LocalSnapshot& local,
                       bool automaticSync) {
  (void)automaticSync;
  DiffPlan plan;
  if (remote.status == FetchStatus::kAlbumNotFound) {
    plan.error = PlanError::kAlbumNotFound;
    return plan;
  }
  if (remote.status == FetchStatus::kError) {
    plan.error = PlanError::kFetchError;
    return plan;
  }
  if (remote.status == FetchStatus::kMalformed) {
    plan.error = PlanError::kMalformed;
    return plan;
  }
  if (remote.status != FetchStatus::kComplete) {
    plan.error = PlanError::kMalformed;
    return plan;
  }
  if (!remote.paginationComplete ||
      remote.assetCount != remote.expectedAssetCount) {
    plan.error = PlanError::kPaginationIncomplete;
    return plan;
  }
  // A single-photo response is not an acceptable replacement generation.
  // This is a content policy, independent of network/pagination validation.
  if (remote.assetCount < 2) {
    plan.error = PlanError::kEmptyRemote;
    return plan;
  }
  if (remote.assetCount > kMaxAssets || local.assetCount > kMaxAssets ||
      !terminated(remote.albumName, sizeof(remote.albumName)) ||
      std::strcmp(remote.albumName, kCanonicalAlbumName) != 0) {
    plan.error = PlanError::kMalformed;
    return plan;
  }

  for (std::size_t index = 0; index < remote.assetCount; ++index) {
    if (!validRemoteAsset(remote.assets[index])) {
      plan.error = PlanError::kMalformed;
      return plan;
    }
  }
  for (std::size_t index = 0; index < local.assetCount; ++index) {
    if (!validLocalAsset(local.assets[index])) {
      plan.error = PlanError::kMalformed;
      return plan;
    }
  }
  if (duplicateIds(remote.assets, remote.assetCount) ||
      duplicateIds(local.assets, local.assetCount)) {
    plan.error = PlanError::kMalformed;
    return plan;
  }

  plan.error = PlanError::kNone;
  for (std::size_t remoteIndex = 0; remoteIndex < remote.assetCount;
       ++remoteIndex) {
    std::size_t localIndex = local.assetCount;
    for (std::size_t index = 0; index < local.assetCount; ++index) {
      if (std::strcmp(remote.assets[remoteIndex].id,
                      local.assets[index].id) == 0) {
        localIndex = index;
        break;
      }
    }
    if (localIndex == local.assetCount) {
      addEntry(plan, DiffAction::kAdd, remote.assets[remoteIndex].id,
               remoteIndex, kMaxAssets);
    } else {
      addEntry(plan,
               sameVersion(remote.assets[remoteIndex], local.assets[localIndex])
                   ? DiffAction::kUnchanged
                   : DiffAction::kUpdate,
               remote.assets[remoteIndex].id, remoteIndex, localIndex);
    }
  }

  for (std::size_t localIndex = 0; localIndex < local.assetCount;
       ++localIndex) {
    bool found = false;
    for (std::size_t remoteIndex = 0; remoteIndex < remote.assetCount;
         ++remoteIndex) {
      if (std::strcmp(local.assets[localIndex].id,
                      remote.assets[remoteIndex].id) == 0) {
        found = true;
        break;
      }
    }
    if (!found) {
      addEntry(plan, DiffAction::kRemove, local.assets[localIndex].id,
               kMaxAssets, localIndex);
    }
  }
  return plan;
}

bool safeToSync(const SafetyConditions& conditions) {
  return conditions.wifiConnected && conditions.sdMounted &&
         conditions.otaClear && conditions.resetClear &&
         conditions.alarmArmed && !conditions.alarmAudio &&
          conditions.minutesUntilAlarm > kMinimumAlarmMarginMinutes;
}

bool automaticShrinkAllowed(std::size_t remoteCount,
                             std::size_t lastSuccessfulRemoteCount) {
  (void)lastSuccessfulRemoteCount;
  return remoteCount >= 2;
}

bool parseNextPage(const char* value, std::uint16_t currentPage,
                   std::uint16_t& nextPage) {
  if (value == nullptr || value[0] == '\0') return false;
  std::uint32_t parsed = 0;
  for (const char* cursor = value; *cursor != '\0'; ++cursor) {
    if (*cursor < '0' || *cursor > '9') return false;
    parsed = parsed * 10U + static_cast<std::uint32_t>(*cursor - '0');
    if (parsed > UINT16_MAX) return false;
  }
  if (parsed == 0 || parsed != static_cast<std::uint32_t>(currentPage) + 1U) {
    return false;
  }
  nextPage = static_cast<std::uint16_t>(parsed);
  return true;
}

}  // namespace immichsync

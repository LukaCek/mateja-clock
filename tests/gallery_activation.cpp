#define DIAG_PRINTF(...) Serial.printf(__VA_ARGS__)
#define DIAG_PRINTLN(...) Serial.println(__VA_ARGS__)
// Host fixture for test_gallery_activation.py. Directory values identify
// generations, so a reader exposed to an unverified rename is detectable.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
// PATHS
constexpr int kMainSdWaitMs = 25, kPhotoPipelineVersion = 2;
enum { FILE_READ, FILE_WRITE };
unsigned millis() { return 0; }
bool busy, held, previous, reloadFails;
int staged, active, badStaged, badActive, retired;
std::vector<std::string> journal;
struct SdArbiter {
  struct Guard {
    explicit Guard(int) { assert(!held); held = !busy; }
    operator bool() const { return held; }
    ~Guard() { held = false; }
  };
};
struct File {
  bool valid = true;
  operator bool() const { return valid; }
  void printf(const char*, ...) {}
  void println(const char*) {}
  void flush() {}
  void close() {}
  File openNextFile() { return {retired > 0}; }
  const char* name() { return "old.jpg"; }
} Serial;
struct Disk {
  std::map<std::string, int> files;
  bool exists(const char* p) { return files.count(p); }
  File open(const char* p, int mode) {
    if (mode == FILE_WRITE) files[p] = 2;
    return {exists(p)};
  }
  bool remove(const char* p) {
    if (std::string(p) == std::string(kPreviousPath) + "/old.jpg") {
      --retired;
      return true;
    }
    return files.erase(p);
  }
  void rmdir(const char* p) { files.erase(p); }
  bool rename(const char* a, const char* b) {
    assert(exists(a) && !exists(b));
    files[b] = files.at(a);
    return files.erase(a);
  }
} SD;
bool writeJournal(const char* phase) {
  journal.push_back(phase);
  SD.files[kJournalPath] = 2;
  return true;
}
bool validateManifest(const char* p, uint16_t& count, bool strict) {
  assert(SD.files.at(p) == 2 && strict == (std::string(p) == kManifestStagePath));
  count = 80;
  return true;
}
bool validateImage(const char* p, uint16_t index, bool strict) {
  assert(held && SD.files.at(p) == 2 && previous == !strict);
  int& n = strict ? staged : active;
  assert(++n == index);
  return n != (strict ? badStaged : badActive);
}
bool validateGeneration(const char* p, const char*) { return SD.files.at(p) == 1; }
void removeTree(const char* p) { SD.remove(p); }
void recoverStorage() { assert(false); }
struct ImmichSyncService {
  struct Photos {
    void usePrevious(bool v) { previous = v; }
    bool reloadManifest() {
      assert(!previous);
      return SD.files.at(kActivePath) == 1 || !reloadFails;
    }
  } photos_;
  uint16_t remoteCount_ = 80;
  // FIELDS
};
// METHOD
void run(int stageFault, int activeFault, bool renderFault) {
  SD.files = {{kActivePath,1}, {kManifestPath,1}, {kStatePath,1},
              {kStagePath,2}, {kStateStagePath,2}};
  staged = active = 0;
  retired = 80;
  journal.clear();
  badStaged = stageFault;
  badActive = activeFault;
  reloadFails = renderFault;
  ImmichSyncService sync;
  using Step = ImmichSyncService::Publication;
  bool ok = true;
  while (ok && sync.publication_ != Step::Done) {
    const int before = staged + active, left = retired;
    const auto phase = sync.publication_;
    busy = true;
    assert(sync.activate() && sync.publication_ == phase && !held);
    busy = false;
    ok = sync.activate();
    assert(!held && staged + active - before <= 1 && left - retired <= 1);
    if (ok && sync.publication_ < Step::Cleanup) {
      assert(SD.files.at(previous ? kPreviousPath : kActivePath) == 1);
      assert(SD.files.at(previous ? kStatePreviousPath : kStatePath) == 1);
    }
  }
  assert(!previous && !SD.exists(kJournalPath));
  assert(ok == !(stageFault || activeFault || renderFault));
  for (auto path : {kActivePath, kManifestPath, kStatePath})
    assert(SD.files.at(path) == (ok ? 2 : 1));
  if (stageFault) assert(journal.empty() && active == 0);
  if (ok) {
    assert(staged == 80 && active == 80 && retired == 0);
    assert((journal == std::vector<std::string>{"prepared","old_moved","new_moved","promoted"}));
  }
}
int main() {
  run(0, 0, false);
  run(80, 0, false);
  run(0, 40, false);
  run(0, 0, true);
}

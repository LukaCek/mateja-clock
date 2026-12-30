#pragma once
#include <cstdint>
namespace otatransfer {
enum class Stage:uint8_t {Idle,Prepare,Check,Connect,Download,Verify,Install,Ready,Cancelling,Checked,Failed,Cancelled};
struct Progress {Stage stage=Stage::Idle;uint32_t received=0,total=0;};
inline bool running(Stage s){return s>=Stage::Prepare&&s<=Stage::Cancelling;}
inline bool terminal(Stage s){return s>=Stage::Checked;}
inline bool cancellable(Stage s){return s>=Stage::Prepare&&s<=Stage::Install;}
inline unsigned percentage(uint32_t received,uint32_t total){return total?unsigned((uint64_t(received>total?total:received)*100)/total):0;}
inline bool changed(const Progress& a,const Progress& b){return a.stage!=b.stage||a.total!=b.total||percentage(a.received,a.total)!=percentage(b.received,b.total);}
constexpr uint32_t kSummaryMs=7000,kDrawIntervalMs=250;
}

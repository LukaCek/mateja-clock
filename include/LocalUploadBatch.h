#pragma once
#include <cstdint>
#include <cstddef>
namespace localupload {
constexpr unsigned kMaxItems=64,kMaxFailures=5;
constexpr uint32_t kTotalMs=600000,kWaitMs=30000,kItemMs=150000,kSummaryMs=15000;
constexpr uint32_t retryDelay(unsigned failures){return failures<=1?2000:failures==2?4000:8000;}
enum class Stage:uint8_t{Waiting,Verify,Album,Upload,Associate,RetryWait};
enum class Reason:uint8_t{None,Success,Network,Timeout,Memory,Rejected,Pending};
struct Progress {bool active=false,explicitClose=false,summary=false;Reason reason=Reason::None;unsigned completed=0,item=0,total=0,attempt=0,failures=0;Stage stage=Stage::Waiting;size_t bytes=0,uploaded=0;};
// Volatile foreground policy; durable local metadata and run latch remain authoritative.
struct Batch {
  bool active=false,explicitClose=false;unsigned started=0,completed=0,total=0,attempt=0,failures=0,skippedCount=0;uint64_t skipped=0,renewed=0;uint32_t began=0,lastAction=0,ended=0;Reason reason=Reason::None;
  bool request(uint32_t now,unsigned count,bool manual){if(active||!count)return false;active=true;explicitClose=manual;reason=Reason::None;started=completed=attempt=failures=skippedCount=0;skipped=renewed=0;total=count<kMaxItems?count:kMaxItems;began=lastAction=now;return true;}
  void stop(){active=false;reason=Reason::None;}
  void end(uint32_t now,Reason why){active=false;reason=explicitClose?why:Reason::None;ended=now;}
  bool summary(uint32_t now)const{return !active&&reason!=Reason::None&&now-ended<kSummaryMs;}
  bool expired(uint32_t now)const{return active&&now-began>=kTotalMs;}
  bool canStart(uint32_t now)const{return active&&completed+skippedCount<total&&started<kMaxItems*kMaxFailures&&now-began<=kTotalMs-kItemMs&&now-lastAction<kWaitMs;}
  void launched(uint32_t now){if(active){++started;++attempt;lastAction=now;}}
  void skip(uint32_t now,unsigned slot,Reason why){if(!active||slot>=kMaxItems||(skipped&(uint64_t(1)<<slot)))return;skipped|=uint64_t(1)<<slot;++skippedCount;lastAction=now;attempt=0;if(completed+skippedCount>=total)end(now,why);}
  void finish(uint32_t now,bool success,bool transient,Reason failure=Reason::Network){if(!active)return;lastAction=now;if(success){++completed;attempt=0;if(completed+skippedCount>=total)end(now,skippedCount?Reason::Rejected:Reason::Success);return;}if(!transient||!explicitClose)end(now,failure);else ++failures;}
};
inline unsigned percentage(size_t sent,size_t total){return total?unsigned((uint64_t(sent<total?sent:total)*100U)/total):0;}
}

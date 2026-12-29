#pragma once
#include "../src/rtclink/RtcDiagnostic.h"
#include <atomic>
namespace diaglog {
// Three fixed-size rows, try-lock only. Workers never write UART or wait.
class Queue {
 public:
  bool enabled()const{return on_.load();}
  bool enable(){if(on_.load())return true;if(lock_.test_and_set())return false;head_=tail_=count_=seq_=offset_=0;dropped_=0;on_=true;lock_.clear();return true;}
  void disable(){on_=false;}
  bool push(const char* line,uint16_t n,bool countDrop=true){
    if(!on_.load())return false;
    if(!rtcdiag::safeLine(line,n)){if(countDrop)++dropped_;return false;}
    if(lock_.test_and_set()){if(countDrop)++dropped_;return false;}
    bool ok=false;if(on_.load()&&count_<3){auto& row=rows_[tail_];row.seq=++seq_;if(!row.seq)row.seq=++seq_;row.n=n;memcpy(row.text,line,n);tail_=(tail_+1)%3;++count_;ok=true;}else if(on_.load()&&countDrop)++dropped_;
    lock_.clear();return ok;
  }
  // Copy one frame while locked, release before the serial write.
  uint8_t next(uint8_t* out,uint8_t cap,uint32_t& seq){
    if(!on_.load()||lock_.test_and_set())return 0;
    uint8_t n=0;
    if(on_.load()&&count_){auto& row=rows_[head_];rtcdiag::Chunk c;c.seq=row.seq;c.offset=offset_;c.total=row.n;c.size=uint8_t(row.n-offset_>rtcdiag::kChunkBytes?rtcdiag::kChunkBytes:row.n-offset_);c.bytes=reinterpret_cast<const uint8_t*>(row.text+offset_);n=rtcdiag::encode(c,out,cap);if(n){seq=row.seq;offset_+=c.size;if(offset_==row.n){head_=(head_+1)%3;--count_;offset_=0;}}}
    lock_.clear();return n;
  }
  void failed(uint32_t seq){++dropped_;if(lock_.test_and_set())return;if(count_&&rows_[head_].seq==seq){head_=(head_+1)%3;--count_;offset_=0;}lock_.clear();}
  uint32_t drops()const{return dropped_.load();}
  void drop(){++dropped_;}
 private:struct Row{uint32_t seq=0;uint16_t n=0;char text[rtcdiag::kMaxLine]{};};std::atomic<bool> on_{false};std::atomic_flag lock_=ATOMIC_FLAG_INIT;std::atomic<uint32_t> dropped_{0};unsigned head_=0,tail_=0,count_=0;uint32_t seq_=0;uint16_t offset_=0;Row rows_[3]{};
};
Queue& queue();
void mirrorFormatted(const char* fmt,...) __attribute__((format(printf,1,2)));
}
#ifdef ARDUINO
#include <Arduino.h>
namespace diaglog {
// Explicitly audited call sites only. Each argument is evaluated once and
// the existing direct USB write is exactly the original Serial call.
template<class... Args> inline void tee(const char* format,Args... args){Serial.printf(format,args...);if(queue().enabled())mirrorFormatted(format,args...);}
inline void teeLine(const char* line){Serial.println(line);if(queue().enabled())mirrorFormatted("%s\r\n",line);}
}
#define DIAG_PRINTF(...) diaglog::tee(__VA_ARGS__)
#define DIAG_PRINTLN(...) diaglog::teeLine(__VA_ARGS__)
#else
#define DIAG_PRINTF(...) Serial.printf(__VA_ARGS__)
#define DIAG_PRINTLN(...) Serial.println(__VA_ARGS__)
#endif

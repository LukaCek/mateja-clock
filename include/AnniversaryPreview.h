#pragma once
#include <cstdint>

namespace anniversarypreview {
// Entire preview lifecycle is volatile: no relationship or month journal
// state is represented here. An explicit browser close is the only request.
class Session {
 public:
  enum class Stage:uint8_t {Idle,Waiting,Invitation,Gallery};
  static constexpr uint32_t kWaitMs=720000, kViewMs=120000;
  bool request(uint32_t now){if(stage_!=Stage::Idle)return false;stage_=Stage::Waiting;at_=now;return true;}
  bool waiting()const{return stage_==Stage::Waiting;}
  bool active()const{return stage_==Stage::Invitation||stage_==Stage::Gallery;}
  bool gallery()const{return stage_==Stage::Gallery;}
  bool expired(uint32_t now)const{return stage_!=Stage::Idle&&now-at_>=(waiting()?kWaitMs:kViewMs);}
  bool start(uint32_t now,bool safe,unsigned count){if(!waiting()||!safe||expired(now))return false;stage_=Stage::Invitation;at_=now;count_=count;index_=0;return true;}
  bool open(){if(stage_!=Stage::Invitation||!count_)return false;stage_=Stage::Gallery;index_=0;return true;}
  void back(){if(gallery())stage_=Stage::Invitation;}
  void move(bool previous){if(gallery()){if(previous&&index_)--index_;else if(!previous&&index_+1<count_)++index_;}}
  unsigned count()const{return count_;}unsigned index()const{return index_;}
  void cancel(){stage_=Stage::Idle;count_=index_=0;}
 private:
  Stage stage_=Stage::Idle;
  uint32_t at_=0;
  unsigned count_=0,index_=0;
};
}

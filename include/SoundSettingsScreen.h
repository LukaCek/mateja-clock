#pragma once
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "SoundLogic.h"
class SoundSettingsScreen {
 public:
  enum class Action { None, Back, Refresh, Select, Download };
  SoundSettingsScreen(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t):d_(d),t_(t){}
  void reset(){catalog_=false;page_=0;count_=0;truncated_=false;error_=false;selectedIndex_=0;}
  soundlogic::Choice* choices(){return entries_;}
  static constexpr size_t capacity(){return 12;}
  void setChoices(size_t n,bool truncated,const soundlogic::Choice& selected){count_=n;truncated_=truncated;selected_=selected;if(!catalog_&&page_>=pages(count_))page_=0;}
  void setError(bool error){error_=error;}
  const soundlogic::Choice& choice() const {return entries_[selectedIndex_];}
  const char* downloadId()const{size_t n;auto defs=soundlogic::definitions(n);return selectedIndex_<n?defs[selectedIndex_].id:"";}
  void draw(const char* networkStatus,bool eligible);
  Action tap(int x,int y,bool eligible);
  bool catalogVisible()const{return catalog_;}
 private:
  static size_t pages(size_t n){return (n+2)/3;}
  Adafruit_GFX& d_;U8G2_FOR_ADAFRUIT_GFX& t_;
  soundlogic::Choice entries_[12]{},selected_{};
  size_t page_=0,count_=0,selectedIndex_=0;
  bool catalog_=false,truncated_=false,error_=false;
};

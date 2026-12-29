#pragma once
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "AnniversaryLogic.h"
class LocalSettingsScreens {
 public:
  enum class Action { None, Back, CheckUpdate };
  LocalSettingsScreens(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t):d_(d),t_(t){}
  void beginDate(const anniversary::RelationshipDate& date,bool available){date_=date;available_=available;}
  void drawDate();
  Action dateTap(int x,int y);
  void drawOta(const char* version,const char* status,const char* available,bool eligible,bool error);
  Action otaTap(int x,int y)const;
 private:
  Adafruit_GFX& d_;U8G2_FOR_ADAFRUIT_GFX& t_;
  anniversary::RelationshipDate date_{};bool available_=false;bool otaEligible_=false;
};

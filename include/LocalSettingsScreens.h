#pragma once
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "LocalSettingsLogic.h"
class LocalSettingsScreens {
 public:
  enum class Action { None, Back, SaveDate, CheckUpdate };
  LocalSettingsScreens(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t):d_(d),t_(t){}
  void beginDate(const anniversary::RelationshipDate& date,bool editable){date_=date;editable_=editable;error_=false;}
  const anniversary::RelationshipDate& date()const {return date_;}
  void setError(bool error){error_=error;}
  void drawDate();
  Action dateTap(int x,int y);
  void drawOta(const char* version,const char* status,const char* available,bool eligible,bool error);
  Action otaTap(int x,int y)const;
 private:
  Adafruit_GFX& d_;U8G2_FOR_ADAFRUIT_GFX& t_;
  anniversary::RelationshipDate date_{};bool editable_=false,error_=false;
};

#pragma once
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "SoundLogic.h"
class OtaService;
class SoundSettingsScreen {
 public:
  enum class Action { None, Back, RefreshInstalled, FetchCatalog, CatalogPage, Preview, Save, Download };
  SoundSettingsScreen(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t):d_(d),t_(t){}
  void reset(const soundlogic::Choice& selected,const OtaService* ota);
  soundlogic::Choice* choices(){return entries_;}
  static constexpr size_t capacity(){return 3;}
  size_t pageOffset()const{return page_*capacity();}
  size_t installedTotal()const{return total_;}
  void resetPage(){changePage(0);}
  // A refreshed remote catalog may shrink while this view is on a later page.
  void syncCatalogPage();
  void setChoices(size_t n,size_t total,bool truncated);
  void setScanning(bool scanning){scanning_=scanning;}
  void setError(bool error){error_=error;}
  void setNetworkHint(const char* hint){networkHint_=hint?hint:"";}
  const soundlogic::Choice& choice() const {return draft_;}
  const char* downloadId()const{return downloadId_;}
  void setCatalogInstalled(size_t row,bool installed){if(row<capacity())catalogInstalled_[row]=installed;}
  void draw(const char* networkStatus,bool eligible,bool previewActive,bool previewFailed);
  Action tap(int x,int y,bool eligible);
  bool catalogVisible()const{return catalog_;}
 private:
  static size_t pages(size_t n){return (n+capacity()-1)/capacity();}
  void changePage(size_t page);
  Adafruit_GFX& d_;U8G2_FOR_ADAFRUIT_GFX& t_;
  const OtaService* ota_=nullptr;
  soundlogic::Choice entries_[3]{},initial_{},draft_{};
  char downloadId_[32]{};
  const char* networkHint_="";
  size_t page_=0,count_=0,total_=0;
  bool catalog_=false,truncated_=false,scanning_=false,error_=false,catalogInstalled_[3]{};
};

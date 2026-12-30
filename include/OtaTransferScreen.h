#pragma once
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "OtaTransferProgress.h"
class OtaTransferScreen {
 public:
  OtaTransferScreen(Adafruit_GFX& display,U8G2_FOR_ADAFRUIT_GFX& text):d_(display),t_(text){}
  void draw(const otatransfer::Progress& p,const char* available,const char* error,bool full);
  static bool buttonHit(int x,int y){return x>=94&&x<226&&y>=199&&y<233;}
 private: Adafruit_GFX& d_;U8G2_FOR_ADAFRUIT_GFX& t_;
};

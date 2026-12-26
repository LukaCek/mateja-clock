#pragma once
#include <Adafruit_GFX.h>
// Synthetic non-photographic RGB565 test pattern. No user photographs.
class PhotoService {
 public:
 enum class StartResult:uint8_t{kReady,kSdUnavailable,kInvalidManifest};
 explicit PhotoService(Adafruit_GFX& d):d_(d){}
 bool healthy=true;unsigned index=0;
 bool renderCurrent(){
  if(!healthy)return false;
  for(int y=0;y<240;++y){
    uint16_t v=uint16_t(((index*9+y/20)%24+3)<<11)|uint16_t((40-y/7)<<5)|uint16_t(23-y/15);
    d_.drawFastHLine(0,y,320,v);
  }
  return true;
 }
 bool next(){++index;return renderCurrent();}
 bool previous(){if(index)--index;return renderCurrent();}
 bool random(){index=2;return renderCurrent();}
 bool renderAssetId(const char*){return renderCurrent();}
 uint32_t lastRenderMs()const{return 0;}
 private: Adafruit_GFX& d_;
};

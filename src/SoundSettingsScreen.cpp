#include "SoundSettingsScreen.h"
#include "ClockUi.h"
#include "OtaService.h"
#include <cstdio>
#include <cstring>
namespace {
bool hit(int x,int y,int l,int t,int w,int h){return x>=l&&x<l+w&&y>=t&&y<t+h;}
void txt(U8G2_FOR_ADAFRUIT_GFX& t,int x,int y,const char* s,uint16_t color=clockui::ink){clockui::font(t,u8g2_font_helvR12_te,color);clockui::center(t,x,y,s);}
bool same(const soundlogic::Choice& a,const soundlogic::Choice& b){return !strcmp(a.id,b.id)&&!strcmp(a.version,b.version);}
void fitted(U8G2_FOR_ADAFRUIT_GFX& t,int x,int y,const char* text,int width){
  if(!text)return;
  if(t.getUTF8Width(text)<=width){t.drawUTF8(x,y,text);return;}
  char shortText[68];snprintf(shortText,sizeof(shortText),"%s",text);
  size_t n=strlen(shortText);
  while(n>0){
    --n;while(n>0&&(static_cast<unsigned char>(shortText[n])&0xc0)==0x80)--n;
    shortText[n]=0;
    char candidate[72];snprintf(candidate,sizeof(candidate),"%s...",shortText);
    if(t.getUTF8Width(candidate)<=width){t.drawUTF8(x,y,candidate);return;}
  }
}
}
void SoundSettingsScreen::reset(const soundlogic::Choice& selected,const OtaService* ota){
  ota_=ota;initial_=draft_=selected;catalog_=false;page_=count_=total_=0;
  truncated_=error_=false;downloadId_[0]=0;networkHint_="";
  for(auto& installed:catalogInstalled_)installed=false;
}
void SoundSettingsScreen::changePage(size_t page){
  page_=page;error_=false;for(auto& installed:catalogInstalled_)installed=false;
}
void SoundSettingsScreen::setChoices(size_t n,size_t total,bool truncated){
  count_=n>capacity()?capacity():n;total_=total;truncated_=truncated;
}
void SoundSettingsScreen::draw(const char* networkStatus,bool eligible,bool previewActive,bool previewFailed){
  d_.fillScreen(clockui::background);clockui::button(d_,8,7,34,30);clockui::arrow(d_,25,22,false);
  clockui::font(t_,u8g2_font_helvB14_te);clockui::center(t_,160,31,catalog_?u8"Prenos melodij":u8"Melodije budilke");
  size_t total=catalog_?(ota_?ota_->catalogCount():0):total_;
  auto freshness=ota_?ota_->catalogFreshness():soundlogic::CatalogFreshness::None;
  for(size_t row=0;row<capacity();++row){
    const size_t i=pageOffset()+row;if(i>=total||(!catalog_&&row>=count_))break;
    const auto* remote=catalog_&&ota_?ota_->catalogEntry(i):nullptr;
    if(catalog_&&!remote)break;
    const auto& installed=entries_[row];
    const bool chosen=!catalog_&&same(installed,draft_);
    const bool saved=!catalog_&&same(installed,initial_);
    const char* id=catalog_?remote->id:installed.id;
    const char* name=catalog_?remote->title:(ota_?ota_->catalogTitle(id):nullptr);
    if(!name||!*name)name=soundlogic::name(id);
    if(!name||!*name)name=id;
    const int y=48+row*43;
    clockui::button(d_,12,y,296,39,chosen?clockui::raised:clockui::panel);
    clockui::font(t_,u8g2_font_helvR12_te,chosen?clockui::sage:clockui::ink);
    fitted(t_,22,y+23,name,180);
    const char* tag="";
    if(catalog_)tag=catalogInstalled_[row]?u8"Nameščeno":eligible&&freshness==soundlogic::CatalogFreshness::Live?u8"Prenesi":u8"Počakaj";
    else if(chosen)tag=previewActive?u8"Predogled":saved?u8"Shranjeno":u8"Izbrano";
    else tag=installed.version[0]?installed.version:u8"Izberi";
    clockui::font(t_,u8g2_font_6x12_te,chosen||catalogInstalled_[row]?clockui::sage:clockui::muted);
    t_.drawUTF8(298-t_.getUTF8Width(tag),y+23,tag);
  }
  if(total==0)txt(t_,160,97,catalog_?u8"Katalog še ni na voljo":u8"Ni nameščenih melodij",clockui::muted);
  const char* feedback="";
  if(!catalog_&&previewFailed)feedback=u8"Predogled ni uspel";
  else if(error_)feedback=catalog_?(*networkHint_?networkHint_:
    freshness!=soundlogic::CatalogFreshness::Live?u8"Najprej osveži katalog":u8"Zahteva zavrnjena"):
    u8"Shranjevanje ni uspelo";
  else if(catalog_){
    if(networkStatus&&(!strcmp(networkStatus,"checking")||!strcmp(networkStatus,"waiting_wifi")))feedback=ota_&&ota_->soundRequestActive()?u8"Preverjam melodijo …":u8"Osvežujem katalog …";
    else if(networkStatus&&!strcmp(networkStatus,"downloading"))feedback=u8"Prenos poteka …";
    else if(networkStatus&&(!strcmp(networkStatus,"failed")||!strcmp(networkStatus,"cancelled"))){
      const char* why=ota_?ota_->error():"";
      if(strstr(why,"alarm"))feedback=u8"Budilka ima prednost";
      else if(strstr(why,"Wi-Fi"))feedback=u8"Wi-Fi ali čas ni na voljo";
      else if(strstr(why,"SD"))feedback=u8"SD je zasedena ali polna";
      else if(strstr(why,"installed sound invalid"))feedback=u8"Datoteka ni veljavna";
      else if(strstr(why,"hash")||strstr(why,"validation")||strstr(why,"manifest"))feedback=u8"Preverjanje ni uspelo";
      else if(strstr(why,"HTTPS")||strstr(why,"network")||strstr(why,"connection")||strstr(why,"timeout"))feedback=u8"Napaka povezave · osveži";
      else feedback=u8"Prenos ni uspel · osveži";
    }
    else if(ota_&&!strcmp(ota_->soundResult(),"installed"))feedback=u8"Melodija je nameščena";
    else if(ota_&&!strcmp(ota_->soundResult(),"already-installed"))feedback=u8"Melodija je že nameščena";
    else if(*networkHint_)feedback=networkHint_;
    else if(freshness==soundlogic::CatalogFreshness::Cached)feedback=u8"Predpomnjeno · osveži";
    else if(freshness==soundlogic::CatalogFreshness::Live)feedback=u8"Aktualno z GitHuba";
  } else if(truncated_)feedback=u8"Seznam omejen · osveži";
  else if(!same(initial_,draft_))feedback=u8"Izbira še ni shranjena";
  else if(previewActive)feedback=u8"Predogled (do 8 s)";
  else feedback=u8"Dotik predvaja vzorec";
  txt(t_,160,184,feedback,error_||previewFailed||(catalog_&&networkStatus&&(!strcmp(networkStatus,"failed")||!strcmp(networkStatus,"cancelled")))?clockui::rose:clockui::muted);
  clockui::button(d_,8,195,36,37);clockui::button(d_,48,195,36,37);
  txt(t_,26,220,"<");txt(t_,66,220,">");
  clockui::button(d_,89,195,111,37);
  clockui::font(t_,u8g2_font_helvR12_te);clockui::center(t_,144,220,catalog_?u8"Nameščene":u8"Dodaj");
  clockui::button(d_,205,195,107,37,clockui::rose);
  clockui::font(t_,u8g2_font_helvB12_te,clockui::background);clockui::center(t_,258,220,catalog_?u8"Osveži":u8"Shrani");
}
SoundSettingsScreen::Action SoundSettingsScreen::tap(int x,int y,bool eligible){
  error_=false;if(hit(x,y,0,0,48,44))return Action::Back;
  const size_t total=catalog_?(ota_?ota_->catalogCount():0):total_;
  if(hit(x,y,8,195,36,37)){if(page_){changePage(page_-1);return catalog_?Action::CatalogPage:Action::RefreshInstalled;}return Action::None;}
  if(hit(x,y,48,195,36,37)){if(page_+1<pages(total)){changePage(page_+1);return catalog_?Action::CatalogPage:Action::RefreshInstalled;}return Action::None;}
  if(hit(x,y,89,195,111,37)){catalog_=!catalog_;changePage(0);return catalog_?Action::FetchCatalog:Action::RefreshInstalled;}
  if(hit(x,y,205,195,107,37))return catalog_?Action::FetchCatalog:Action::Save;
  for(size_t row=0;row<capacity();++row){
    const size_t i=pageOffset()+row;if(i>=total||(!catalog_&&row>=count_))break;
    if(!hit(x,y,12,48+row*43,296,39))continue;
    if(catalog_){
      const auto* item=ota_?ota_->catalogEntry(i):nullptr;
      if(catalogInstalled_[row])return Action::None;
      if(!eligible||!item||ota_->catalogFreshness()!=soundlogic::CatalogFreshness::Live){error_=true;return Action::None;}
      snprintf(downloadId_,sizeof(downloadId_),"%s",item->id);return Action::Download;
    }
    draft_=entries_[row];return Action::Preview;
  }
  return Action::None;
}

#include "SoundSettingsScreen.h"
#include "ClockUi.h"
#include <cstdio>
#include <cstring>
namespace {
bool hit(int x,int y,int l,int t,int w,int h){return x>=l&&x<l+w&&y>=t&&y<t+h;}
void txt(U8G2_FOR_ADAFRUIT_GFX& t,int x,int y,const char* s,uint16_t color=clockui::ink){clockui::font(t,u8g2_font_helvR12_te,color);clockui::center(t,x,y,s);}
}
void SoundSettingsScreen::draw(const char* networkStatus,bool eligible){
  d_.fillScreen(clockui::background);clockui::button(d_,8,7,34,30);clockui::arrow(d_,25,22,false);
  clockui::font(t_,u8g2_font_helvB14_te);clockui::center(t_,160,31,catalog_?u8"Prenos melodij":u8"Melodije budilke");
  size_t n;auto defs=soundlogic::definitions(n);const size_t total=catalog_?n:count_;
  for(size_t row=0;row<3;++row){size_t i=page_*3+row;if(i>=total)break;int y=48+row*43;bool chosen=!catalog_&&!strcmp(entries_[i].id,selected_.id)&&!strcmp(entries_[i].version,selected_.version);clockui::button(d_,12,y,296,39,chosen?clockui::raised:clockui::panel);const char* name=catalog_?defs[i].name:soundlogic::name(entries_[i].id);clockui::font(t_,u8g2_font_helvR12_te,chosen?clockui::sage:clockui::ink);t_.drawUTF8(22,y+23,name?name:"?");
    const char* tag=catalog_?(eligible?u8"Prenesi":u8"Počakaj"):(chosen?u8"Izbrano":(entries_[i].version[0]?entries_[i].version:u8"Izberi"));clockui::font(t_,u8g2_font_6x12_te,chosen?clockui::sage:clockui::muted);t_.drawUTF8(298-t_.getUTF8Width(tag),y+23,tag);
  }
  if(total==0)txt(t_,160,95,u8"Ni nameščenih melodij",clockui::muted);
  const char* feedback=error_?u8"Zahteva zavrnjena":(!eligible?u8"Prenos ali opravilo poteka":(truncated_&&!catalog_?u8"Neprikazani vnosi · osveži":""));
  if(catalog_ && eligible && networkStatus && !strcmp(networkStatus,"failed"))feedback=u8"Prenos ni uspel";
  txt(t_,160,184,feedback,error_?clockui::rose:clockui::muted);
  clockui::button(d_,12,195,50,37);clockui::button(d_,68,195,50,37);clockui::button(d_,124,195,184,37,clockui::rose);txt(t_,37,220,"<");txt(t_,93,220,">");clockui::font(t_,u8g2_font_helvB12_te,clockui::background);clockui::center(t_,216,220,catalog_?u8"Nameščene / osveži":u8"Dodaj melodije");
}
SoundSettingsScreen::Action SoundSettingsScreen::tap(int x,int y,bool eligible){
  error_=false;if(hit(x,y,0,0,48,44))return Action::Back;
  size_t n; soundlogic::definitions(n);const size_t total=catalog_?n:count_;
  if(hit(x,y,12,195,50,37)){if(page_)--page_;return Action::None;}
  if(hit(x,y,68,195,50,37)){if(page_+1<pages(total))++page_;return Action::None;}
  if(hit(x,y,124,195,184,37)){catalog_=!catalog_;page_=0;return catalog_?Action::None:Action::Refresh;}
  for(size_t row=0;row<3;++row){size_t i=page_*3+row;if(i>=total)break;if(hit(x,y,12,48+row*43,296,39)){selectedIndex_=i;if(catalog_&&!eligible){error_=true;return Action::None;}return catalog_?Action::Download:Action::Select;}}
  return Action::None;
}

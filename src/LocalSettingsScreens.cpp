#include "LocalSettingsScreens.h"
#include "ClockUi.h"
#include <cstdio>
#include <cstring>
namespace {
bool hit(int x,int y,int l,int t,int w,int h){return x>=l&&x<l+w&&y>=t&&y<t+h;}
void title(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t,const char* text){d.fillScreen(clockui::background);clockui::button(d,8,7,34,30);clockui::arrow(d,25,22,false);clockui::font(t,u8g2_font_helvB14_te);clockui::center(t,160,31,text);}
void label(U8G2_FOR_ADAFRUIT_GFX& t,int x,int y,const char* s,uint16_t c=clockui::ink){clockui::font(t,u8g2_font_helvR12_te,c);clockui::center(t,x,y,s);}
}
void LocalSettingsScreens::drawDate(){
  title(d_,t_,u8"Obletnica");
  label(t_,160,58,u8"Začetek zveze",clockui::muted);
  const char* labels[]={"Dan","Mesec","Leto"};int vals[]={date_.day,date_.month,date_.year};
  for(int i=0;i<3;++i){int cx=56+104*i;label(t_,cx,81,labels[i],clockui::muted);clockui::button(d_,cx-40,89,80,30,clockui::panel);label(t_,cx,111,"+");char v[8];snprintf(v,sizeof(v),i==2?"%04d":"%02d",vals[i]);clockui::font(t_,u8g2_font_helvB18_te);clockui::center(t_,cx,147,v);clockui::button(d_,cx-40,155,80,30,clockui::panel);label(t_,cx,177,"-");}
  if(!editable_)label(t_,160,201,u8"Datum ni na voljo",clockui::rose);
  else if(error_)label(t_,160,201,u8"Preveri datum in čas",clockui::rose);
  clockui::button(d_,80,207,160,30,editable_?clockui::rose:clockui::raised);clockui::font(t_,u8g2_font_helvB12_te,editable_?clockui::background:clockui::muted);clockui::center(t_,160,228,u8"Shrani");
}
LocalSettingsScreens::Action LocalSettingsScreens::dateTap(int x,int y){
  if(hit(x,y,0,0,48,44))return Action::Back;
  if(!editable_)return Action::None;
  for(int i=0;i<3;++i){int cx=56+104*i;if(hit(x,y,cx-40,89,80,30)){date_=localsettings::adjust(date_,i,1);error_=false;return Action::None;}if(hit(x,y,cx-40,155,80,30)){date_=localsettings::adjust(date_,i,-1);error_=false;return Action::None;}}
  return hit(x,y,80,207,160,30)?Action::SaveDate:Action::None;
}
void LocalSettingsScreens::drawOta(const char* version,const char* status,const char* available,bool eligible,bool error){
  title(d_,t_,u8"Posodobitve");
  label(t_,160,60,u8"Trenutna različica",clockui::muted);clockui::font(t_,u8g2_font_helvB18_te);clockui::center(t_,160,87,version);
  const char* state=status?status:"";const char* description="Pripravljeno";
  if(!strcmp(state,"waiting_wifi"))description=u8"Čakam Wi-Fi";
  else if(!strcmp(state,"failed"))description=u8"Preverjanje ni uspelo";
  else if(!eligible)description=u8"Trenutno ni na voljo";
  label(t_,160,117,description,clockui::muted);
  if(available && *available) {label(t_,160,140,u8"Na voljo:");label(t_,160,160,available,clockui::sage);}
  else label(t_,160,155,u8"Ni podatka o novi različici",clockui::muted);
  clockui::button(d_,18,176,284,42,eligible?clockui::rose:clockui::raised);clockui::font(t_,u8g2_font_helvB12_te,eligible?clockui::background:clockui::muted);clockui::center(t_,160,202,u8"Preveri posodobitve");
  label(t_,160,235,error?u8"Zahteva zavrnjena":u8"Namestitev prek telefona",error?clockui::rose:clockui::muted);
}
LocalSettingsScreens::Action LocalSettingsScreens::otaTap(int x,int y)const{
  if(hit(x,y,0,0,48,44))return Action::Back;
  if(hit(x,y,18,176,284,42))return Action::CheckUpdate;
  return Action::None;
}

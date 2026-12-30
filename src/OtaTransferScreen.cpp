#include "OtaTransferScreen.h"
#include "ClockUi.h"
#include <cstdio>
#include <cstring>
void OtaTransferScreen::draw(const otatransfer::Progress& p,const char* available,const char* error,bool full){
  using namespace clockui;using namespace otatransfer;
  if(full){d_.fillScreen(background);heart(d_,160,29,6);font(t_,u8g2_font_helvB14_te,ink);center(t_,160,64,u8"Posodobitev ure");}
  d_.fillRect(12,75,296,160,background);char text[48]{};
  const char* stage="";
  switch(p.stage){
    case Stage::Prepare:stage=u8"Pripravljam povezavo…";break;
    case Stage::Check:stage=u8"Preverjam različico…";break;
    case Stage::Connect:stage=u8"Vzpostavljam prenos…";break;
    case Stage::Download:stage=u8"Prenašam posodobitev";break;
    case Stage::Verify:stage=u8"Preverjam datoteko…";break;
    case Stage::Install:stage=u8"Pripravljam namestitev…";break;
    case Stage::Ready:stage=u8"Posodobitev pripravljena";break;
    case Stage::Cancelling:stage=u8"Prekinjam povezavo…";break;
    case Stage::Checked:stage=u8"Preverjanje končano";break;
    case Stage::Failed:stage=u8"Posodobitev ni uspela";break;
    case Stage::Cancelled:stage=u8"Posodobitev preklicana";break;
    default:break;
  }
  font(t_,u8g2_font_helvB12_te,ink);center(t_,160,100,stage);
  font(t_,u8g2_font_helvR12_te,muted);
  if(p.stage==Stage::Download&&p.total){
    const unsigned pct=percentage(p.received,p.total);
    snprintf(text,sizeof(text),"%u%%",pct);center(t_,160,130,text);
    d_.fillRoundRect(30,145,260,10,5,panel);if(pct)d_.fillRoundRect(30,145,pct*260/100,10,5,rose);
    snprintf(text,sizeof(text),"%u / %u B",unsigned(p.received),unsigned(p.total));font(t_,u8g2_font_6x12_te,muted);center(t_,160,178,text);
  }else if(p.stage==Stage::Checked&&available&&*available){snprintf(text,sizeof(text),"Različica: %s",available);center(t_,160,143,text);}
  else if(p.stage==Stage::Failed){const char* reason=error&&strstr(error,"memory")?u8"Premalo pomnilnika":error&&(strstr(error,"Wi-Fi")||strstr(error,"HTTPS"))?u8"Težava pri povezavi":u8"Poskusi znova pozneje";center(t_,160,143,reason);}
  else if(p.stage==Stage::Ready){center(t_,160,143,u8"Sledi ponoven zagon");}
  if(cancellable(p.stage)||terminal(p.stage)){button(d_,94,199,132,34,panel);font(t_,u8g2_font_helvB12_te,ink,panel);center(t_,160,221,terminal(p.stage)?u8"V redu":u8"Prekliči");}
}

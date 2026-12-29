#include "MessageScreens.h"
#include "ClockUi.h"

#include <cstdio>
#include <cstring>

namespace {
using namespace clockui;
constexpr int kListTop = 44, kRowHeight = 48, kRowGap = 4;
constexpr int kListFooter = 202;
constexpr unsigned kLinesPerPage = 6;

// All measurement and clipping operate on complete UTF-8 code points.
// Normalized private-use heart tokens are rendered as small vector hearts.
size_t unit(const char* p) {
  const unsigned char c = static_cast<unsigned char>(*p);
  size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 :
             (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
  for (size_t i=1; i<n; ++i)
    if (!p[i] || (static_cast<unsigned char>(p[i]) & 0xC0) != 0x80) return 1;
  return n;
}
bool isHeart(const char* p, size_t n) {
  return n == messagelogic::kHeartTokenLength &&
         !memcmp(p,messagelogic::heartTokenUtf8(),n);
}
int glyph(U8G2_FOR_ADAFRUIT_GFX& t, const char* p, size_t n, char (&s)[5]) {
  if (isHeart(p,n)) return 12;
  memcpy(s,p,n);
  s[n]=0;
  if (*p=='\t' || *p=='\r') { s[0]=' '; s[1]=0; }
  // Appending a known glyph makes this measure the advance rather than
  // the last glyph's ink bounds (notably for spaces).
  const int anchor=t.getUTF8Width("A");
  char measure[6]{};
  const size_t len=strlen(s);
  memcpy(measure,s,len);
  measure[len]='A';
  int w=t.getUTF8Width(measure)-anchor;
  if (w<=0) {
    if (*s==' ') return 4;
    s[0]='?'; s[1]=0;
    w=t.getUTF8Width("?A")-anchor;
  }
  return w>0?w:5;
}
struct Line { const char* start; const char* end; };

// Advances the cursor by at least one code point or newline. Prefer word
// breaks, but split long URLs/words at code-point boundaries.
Line nextLine(U8G2_FOR_ADAFRUIT_GFX& t,const char*& p,int width) {
  const char* start=p;
  const char* lastSpace=nullptr;
  int used=0;
  while (*p && *p!='\n') {
    char s[5]{};
    const size_t n=unit(p);
    const int w=glyph(t,p,n,s);
    if (used+w>width && p!=start) {
      if (lastSpace && lastSpace>start) p=lastSpace;
      const char* end=p;
      while (*p==' ' || *p=='\t') ++p;
      return {start,end};
    }
    if (*p==' ' || *p=='\t') lastSpace=p;
    used+=w;
    p+=n;
  }
  const char* end=p;
  if (*p=='\n') ++p;
  return {start,end};
}
void run(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t,int x,int baseline,
         Line line,uint16_t color) {
  t.setForegroundColor(color);
  for (const char* p=line.start;p<line.end;) {
    char s[5]{};
    const size_t n=unit(p);
    const int w=glyph(t,p,n,s);
    if (isHeart(p,n)) heart(d,x+6,baseline-7,2,rose);
    else t.drawUTF8(x,baseline,s);
    x+=w;
    p+=n;
  }
}
void fitted(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t,int x,int baseline,
            const char* s,int width,uint16_t color) {
  const char* p=s;
  Line line=nextLine(t,p,width);
  const bool clipped=*p || (*line.end=='\n');
  if (clipped) {
    p=s;
    line=nextLine(t,p,width-18);
  }
  run(d,t,x,baseline,line,color);
  if (clipped) t.drawUTF8(x+width-17,baseline,"...");
}
void timeLabel(U8G2_FOR_ADAFRUIT_GFX& t, const TimeService& clock,
               const MessageService::Summary& msg,int right,int baseline) {
  char label[32]{};
  const auto& now=clock.snapshot();
  if (messagelogic::formatMessageTimeLabelLocal(msg.time,now.epochSeconds,
      now.valid,label,sizeof(label)))
    t.drawUTF8(right-t.getUTF8Width(label),baseline,label);
}
void navButton(Adafruit_GFX& d,int x,int y,int w,bool right,bool enabled) {
  button(d,x,y,w,30,panel);
  arrow(d,x+w/2,y+14,right,enabled?ink:border);
}
} // namespace

MessagePopup::MessagePopup(Adafruit_GFX& display,U8G2_FOR_ADAFRUIT_GFX& text,
                           const MessageService& store)
    : display_(display),text_(text),store_(store) {}

void MessagePopup::show(std::size_t index) {
  if(index>=store_.count()) return;
  const auto& msg=store_.at(index);
  memcpy(id_,msg.id,sizeof(id_));
  channel_=msg.channel;
  active_=true;
  dirty_=true;
}
std::size_t MessagePopup::messageIndex() const {
  for(std::size_t i=0;i<store_.count();++i)
    if(store_.at(i).channel==channel_ && !strcmp(store_.at(i).id,id_)) return i;
  return store_.count();
}
void MessagePopup::update() {
  if(!active_)return;
  const auto i=messageIndex();
  if(i>=store_.count()||store_.at(i).read)dismiss();
}
void MessagePopup::dismiss() { active_=false; }
bool MessagePopup::offer() {
  if(active_)return false;
  const auto& arrival=store_.latestArrival();
  if(arrival.generation!=offeredGeneration_){
    bootOfferChecked_=true;offeredGeneration_=arrival.generation;
    for(size_t i=0;i<store_.count();++i){const auto& m=store_.at(i);
      if(m.channel==arrival.channel&&!strcmp(m.id,arrival.id)&&!m.read){show(i);return true;}
    }
    return false;
  }
  if(bootOfferChecked_)return false;
  bootOfferChecked_=true;
  for(size_t i=0;i<store_.count();++i)if(!store_.at(i).read){show(i);return true;}
  return false;
}
bool MessagePopup::contains(int16_t x,int16_t y) const {
  const int left=(display_.width()-kPopupWidth)/2,top=(display_.height()-kPopupHeight)/2;
  const int px=x-left,py=y-top;
  if(px<0||py<0||px>=kPopupWidth||py>=kPopupHeight)return false;
  constexpr int r=15;
  const int dx=px<r?r-px:px>=kPopupWidth-r?px-(kPopupWidth-r-1):0;
  const int dy=py<r?r-py:py>=kPopupHeight-r?py-(kPopupHeight-r-1):0;
  return dx*dx+dy*dy<=r*r;
}
MessagePopup::Tap MessagePopup::takeTap(int16_t x,int16_t y,size_t& index){
  if(!active_)return Tap::None;
  index=messageIndex();const bool open=contains(x,y)&&index<store_.count()&&!store_.at(index).read;
  dismiss();return open?Tap::Open:Tap::Dismiss;
}
void MessagePopup::draw(uint32_t backgroundRevision) {
  if(!active_||(!dirty_&&revision_==backgroundRevision))return;
  if(messageIndex()>=store_.count())return;
  // Draw only the envelope itself; the untouched photographic background is
  // genuinely transparent, with no full-screen blend/readback/framebuffer.
  constexpr uint16_t paper=0xFF5B,fold=0xF5D7,crease=0xD4D3,shadow=0x8B6D,seal=0xB34E,sealLight=0xD473;
  const int w=kPopupWidth,h=kPopupHeight,x=(display_.width()-w)/2,y=(display_.height()-h)/2,cx=x+w/2,cy=y+67;
  display_.fillRoundRect(x+3,y+4,w-2,h-2,15,shadow);
  display_.fillRoundRect(x,y,w,h,15,paper);
  // The flap begins near the upper rounded corners, and its apex
  // enters the wax seal higher up for a smaller blush area. The rounded
  // cap closes the top edge without an ivory strip.
  display_.drawLine(x+4,y+h-5,cx-3,cy,crease);
  display_.drawLine(x+w-5,y+h-5,cx+3,cy,crease);
  constexpr int r=15;
  constexpr int foldTop=5;
  for(int row=0;row<foldTop;++row){
    const int dy=r-row;int dx=0;
    while((dx+1)*(dx+1)+dy*dy<=r*r)++dx;
    const int inset=r-dx;
    display_.drawFastHLine(x+inset,y+row,w-2*inset,fold);
  }
  display_.fillTriangle(x+5,y+foldTop,x+w-6,y+foldTop,cx,cy-13,fold);
  display_.drawLine(x+5,y+foldTop,cx,cy-13,crease);
  display_.drawLine(x+w-6,y+foldTop,cx,cy-13,crease);
  display_.drawRoundRect(x,y,w,h,15,crease);
  display_.fillCircle(cx,cy+1,24,shadow);
  display_.fillCircle(cx,cy-1,24,seal);
  display_.drawCircle(cx,cy-1,21,sealLight);
  heart(display_,cx,cy-7,7,paper);
  font(text_,u8g2_font_helvB12_te,seal,paper);
  center(text_,cx,y+h-13,u8"Novo sporočilo");
  revision_=backgroundRevision;dirty_=false;
}

MessagesListScreen::MessagesListScreen(Adafruit_GFX& display,
    U8G2_FOR_ADAFRUIT_GFX& text,const MessageService& store,const TimeService& time)
    :display_(display),text_(text),store_(store),time_(time){}

void MessagesListScreen::draw() {
  visibleCount_=0;
  display_.fillScreen(background);
  button(display_,8,7,34,30,panel);
  arrow(display_,25,22,false);
  font(text_,u8g2_font_helvB14_te);
  text_.drawUTF8(52,29,u8"Sporočila");
  char count[16];
  snprintf(count,sizeof(count),"%u",unsigned(store_.count()));
  font(text_,u8g2_font_6x12_te,muted);
  text_.drawUTF8(306-text_.getUTF8Width(count),27,count);
  const auto total=store_.count();
  if(!total) {
    envelope(display_,149,91,rose);
    font(text_,u8g2_font_helvB12_te);
    center(text_,160,135,u8"Ni še sporočil");
    font(text_,u8g2_font_6x12_te,muted);
    center(text_,160,155,u8"Nova sporočila bodo tukaj.");
    return;
  }
  const auto maxOffset=((total-1)/kVisibleRows)*kVisibleRows;
  if(scrollOffset_>maxOffset) scrollOffset_=maxOffset;
  for(size_t row=0;row<kVisibleRows;++row) {
    const auto idx=scrollOffset_+row;
    if(idx>=total) break;
    const auto& msg=store_.at(idx);
    memcpy(visible_[row].id,msg.id,sizeof(visible_[row].id));
    visible_[row].channel=msg.channel;
    ++visibleCount_;
    const int y=kListTop+int(row)*(kRowHeight+kRowGap);
    display_.fillRoundRect(8,y,304,kRowHeight,8,msg.read?panel:raised);
    if(!msg.read) display_.fillCircle(20,y+15,3,rose);
    font(text_,u8g2_font_helvB12_te,ink);
    fitted(display_,text_,30,y+19,msg.sender,176,ink);
    font(text_,u8g2_font_6x12_te,msg.read?muted:rose);
    timeLabel(text_,time_,msg,300,y+17);
    font(text_,u8g2_font_helvR12_te,msg.read?muted:ink);
    fitted(display_,text_,20,y+39,msg.preview,278,msg.read?muted:ink);
  }
  navButton(display_,8,kListFooter,78,false,scrollOffset_>0);
  navButton(display_,234,kListFooter,78,true,scrollOffset_<maxOffset);
  char page[24];
  snprintf(page,sizeof(page),"%u / %u",unsigned(scrollOffset_/kVisibleRows+1),
           unsigned(maxOffset/kVisibleRows+1));
  font(text_,u8g2_font_6x12_te,muted);
  center(text_,160,221,page);
}
MessagesListScreen::Action MessagesListScreen::handleTap(int16_t x,int16_t y) {
  if(y<kHeaderHeight+4) return Action::Back;
  const auto total=store_.count();
  if(!total) return Action::None;
  const auto maxOffset=((total-1)/kVisibleRows)*kVisibleRows;
  if(scrollOffset_>maxOffset) scrollOffset_=maxOffset;
  if(y>=kListFooter) {
    if(x<86 && scrollOffset_>=kVisibleRows) scrollOffset_-=kVisibleRows;
    if(x>=234 && scrollOffset_<maxOffset) scrollOffset_+=kVisibleRows;
    return Action::None;
  }
  if(y<kListTop || x<8 || x>=312) return Action::None;
  const int relative=y-kListTop;
  const auto row=static_cast<size_t>(relative/(kRowHeight+kRowGap));
  if(relative%(kRowHeight+kRowGap)>=kRowHeight || row>=visibleCount_)
    return Action::None;
  for(size_t index=0;index<total;++index){
    const auto& message=store_.at(index);
    if(message.channel==visible_[row].channel && !strcmp(message.id,visible_[row].id)){
      selectedIndex_=index;
      return Action::OpenDetail;
    }
  }
  // The visible message was removed. Caller redraws rather than opening a
  // replacement whose content the user has not selected.
  return Action::None;
}

MessageDetailScreen::MessageDetailScreen(Adafruit_GFX& display,
    U8G2_FOR_ADAFRUIT_GFX& text,MessageService& store,const TimeService& time)
    :display_(display),text_(text),store_(store),time_(time){}

void MessageDetailScreen::open(std::size_t index) {
  if(index>=store_.count()) { opened_=false; return; }
  const auto& msg=store_.at(index);
  memcpy(id_,msg.id,sizeof(id_));
  channel_=msg.channel;
  opened_=true;
  page_=0;
  pages_=1;
  store_.markReadAtIndex(index);
}
void MessageDetailScreen::draw() {
  if(!opened_) return;
  size_t index=0;
  while(index<store_.count() && (store_.at(index).channel!=channel_ ||
        strcmp(store_.at(index).id,id_))) ++index;
  display_.fillScreen(background);
  button(display_,8,8,34,32,panel);
  arrow(display_,25,24,false);
  if(index>=store_.count()) {
    font(text_,u8g2_font_helvB12_te);
    center(text_,160,123,u8"Sporočilo ni na voljo");
    pages_=1;page_=0;
    return;
  }
  const auto& msg=store_.at(index);
  char sender[96]{};
  char body[messagelogic::kMaxTextBytes]{};
  const bool detail=store_.openDetail(index,sender,sizeof(sender),body,sizeof(body));
  font(text_,u8g2_font_helvB14_te);
  fitted(display_,text_,52,25,detail?sender:msg.sender,252,ink);
  font(text_,u8g2_font_6x12_te,muted);
  timeLabel(text_,time_,msg,304,42);
  display_.fillRoundRect(8,50,304,146,10,panel);
  font(text_,u8g2_font_helvR12_te,ink,panel);
  const char* content=detail?body:msg.preview;
  const char* p=content;
  unsigned lines=0;
  while(*p) { nextLine(text_,p,278); ++lines; }
  pages_=lines?(lines+kLinesPerPage-1)/kLinesPerPage:1;
  if(page_>=pages_) page_=pages_-1;
  p=content;
  for(unsigned i=0;i<page_*kLinesPerPage && *p;++i) nextLine(text_,p,278);
  for(unsigned i=0;i<kLinesPerPage && *p;++i)
    run(display_,text_,20,70+int(i)*20,nextLine(text_,p,278),ink);
  font(text_,u8g2_font_6x12_te,muted,panel);
  char label[24];
  snprintf(label,sizeof(label),"%u / %u",unsigned(page_+1),unsigned(pages_));
  center(text_,160,189,label);
  button(display_,8,202,104,30,raised);
  font(text_,u8g2_font_helvB12_te);
  center(text_,60,223,"Zapri");
  navButton(display_,122,202,88,false,page_>0);
  navButton(display_,220,202,92,true,page_+1<pages_);
}
MessageDetailScreen::Action MessageDetailScreen::handleTap(int16_t x,int16_t y) {
  if((x<48 && y<48) || (x<112 && y>=202)) {
    opened_=false;
    return Action::Back;
  }
  if(y>=202) {
    if(x>=122 && x<210 && page_>0) { --page_; draw(); }
    else if(x>=220 && page_+1<pages_) { ++page_; draw(); }
  }
  return Action::None;
}

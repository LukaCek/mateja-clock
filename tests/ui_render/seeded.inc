// Included by render.cpp: uses its real renderer objects and framebuffer.
#include <random>
#include <map>
#include <vector>
#include <cinttypes>
#include "SoundPreview.h"

namespace seeded {
struct Session {
  std::ofstream trace,failures;
  std::map<std::string,unsigned> counts,errors;
  uint32_t seed=0;unsigned step=0;
  unsigned actions=0,assertions=0,rendered=0;
  std::mt19937 rng;
  explicit Session():trace(folder+"/seeded-trace.csv"),failures(folder+"/seeded-failures.csv") {
    trace<<"seed,step,domain,action\n";
    failures<<"seed,step,check,pixel_diff\n";
  }
  unsigned pick(unsigned n){return n?rng()%n:0;}
  void action(const char* domain,const char* desc){
    ++actions;++counts[domain];trace<<seed<<","<<step<<","<<domain<<","<<desc<<"\n";
  }
  void snapshot(const char* label,const char* suffix,
                const std::array<uint16_t,320*240>* pixels=nullptr){
    char file[160];snprintf(file,sizeof(file),"seed_%u_step_%u_%s_%s",seed,step,label,suffix);
    auto previous=display.pixels;const auto clipped=display.clipped,writes=display.writes;
    if(pixels)display.pixels=*pixels;
    capture(display,file);
    display.pixels=previous;display.clipped=clipped;display.writes=writes;
  }
  void check(bool result,const char* label,size_t diff=0,
             const std::array<uint16_t,320*240>* actual=nullptr){
    ++assertions;
    if(result){
      if(getenv("MATEJA_UI_CAPTURE_REPRO")){
        const std::string name=label;
        if((seed==9&&step==4&&name=="alarm_volume_partial")||
           (seed==7&&step==22&&name=="sound_catalog_page_valid")||
           (seed==0&&step==0&&name=="home_storage_preserves_wifi")||
           name.rfind("title_visible_",0)==0||name=="title_version_overlap")
          snapshot(label,"fixed",name=="home_storage_preserves_wifi"?nullptr:actual);
      }
      return;
    }
    const unsigned prior=errors[label]++;
    failures<<seed<<","<<step<<","<<label<<","<<diff<<"\n";
    if(prior<1){
      if(actual)snapshot(label,"actual",actual);
      snapshot(label,"expected");
    }
  }
  void pixels(const char* label,const std::array<uint16_t,320*240>& actual){
    size_t diff=0; for(size_t i=0;i<actual.size();++i) if(actual[i]!=display.pixels[i])++diff;
    check(!diff,label,diff,&actual);
  }
  void clip(const char* label){
    ++rendered;check(display.clipped==0,label,display.clipped);
    display.clipped=display.writes=0;
  }
};
bool sameChoice(const soundlogic::Choice& a,const soundlogic::Choice& b){
 return !strcmp(a.id,b.id)&&!strcmp(a.version,b.version);
}
// Independent comparison uses only renderer-owned state, no timing or storage
// implementation substituted. Coordinates are actual production target centers.
void alarms(Session& s){
  AlarmSettingsScreen screen(display,unicodeText);
  alarmclock::AlarmConfig cfg{};
  cfg.hour=s.pick(24);cfg.minute=s.pick(60);cfg.softwareEnabled=s.pick(2);
  cfg.daysMask=1+s.pick(127);cfg.snoozeMinutes=1+s.pick(60);cfg.volume=s.pick(101);
  screen.beginEdit(cfg);screen.draw();s.clip("alarm_clip");
  for(s.step=0;s.step<24;++s.step){
    unsigned op=s.pick(10);auto before=screen.editConfig();
    if(screen.detailsVisible()){
      if(op<3){
        s.action("alarm","details_snooze");bool inc=op!=0;
        screen.handleTap(inc?274:46,102);
        s.check(screen.editConfig().snoozeMinutes==(inc?std::min<int>(60,before.snoozeMinutes+1):std::max<int>(1,before.snoozeMinutes-1)),"alarm_snooze_range");
        screen.draw();
      }else if(op<7){
        s.action("alarm","details_live_volume");screen.setLiveVolume(s.pick(101));
        auto partial=display.pixels;screen.draw();s.pixels("alarm_volume_partial",partial);
      }else if(op==7){
        s.action("alarm","details_save");s.check(screen.handleTap(160,218)==AlarmSettingsScreen::Action::Save,"details_save_action");
      }else{
        s.action("alarm","details_back");screen.handleTap(0,0);
        s.check(!screen.detailsVisible(),"details_back_action");screen.draw();
      }
    }else if(op<4){
      const AlarmScreenRect r[]={AlarmSettingsScreen::hourMinusTarget(),AlarmSettingsScreen::hourPlusTarget(),AlarmSettingsScreen::minuteMinusTarget(),AlarmSettingsScreen::minutePlusTarget()};
      const auto target=r[op];
      // Choose either center or a valid edge pixel; times can wrap uint32.
      int x=s.pick(2)?target.x:target.x+target.width-1;
      int y=s.pick(2)?target.y:target.y+target.height-1;
      s.action("alarm","hold_repeat");uint32_t t=s.pick(2)?UINT32_MAX-400:100;
      screen.checkRepeatStart(x,y,t);screen.handleRepeat(true,x,y,t+449);
      s.check(screen.editConfig().hour==before.hour&&screen.editConfig().minute==before.minute,"alarm_repeat_threshold");
      int h=before.hour,m=before.minute;
      unsigned times=1+s.pick(4);
      for(unsigned j=0;j<times;++j){
        screen.handleRepeat(true,x,y,t+450+120*j);
        if(op==0)h=(h+23)%24;if(op==1)h=(h+1)%24;
        if(op==2)m=((m+59)/5*5)%60;if(op==3)m=((m/5+1)*5)%60;
      }
      screen.handleRepeat(false,x,y,t+1000);
      s.check(screen.editConfig().hour==h&&screen.editConfig().minute==m,"alarm_repeat_value");
      auto partial=display.pixels;screen.draw();s.pixels("alarm_repeat_partial",partial);
    }else if(op==4){
      s.action("alarm","toggle_day");unsigned day=s.pick(7);auto r=AlarmSettingsScreen::dayTarget(day);
      screen.handleTap(r.x,r.y);unsigned mask=before.daysMask;
      if(mask!=(1u<<day))mask^=1u<<day;
      s.check(screen.editConfig().daysMask==mask&&mask,"alarm_nonempty_days");screen.draw();
    }else if(op==5){
      s.action("alarm","toggle_enable");screen.handleTap(244,8);
      s.check(screen.editConfig().softwareEnabled!=before.softwareEnabled,"alarm_enable");screen.draw();
    }else if(op==6){
      s.action("alarm","details_open");screen.handleTap(246,198);s.check(screen.detailsVisible(),"alarm_detail_action");screen.draw();
    }else if(op==7){
      s.action("alarm","save");s.check(screen.handleTap(80,198)==AlarmSettingsScreen::Action::Save,"alarm_save_action");
    }else if(op==8){
      s.action("alarm","hardware_gate");screen.setHardwareAllowed(s.pick(2)!=0);
      auto partial=display.pixels;screen.draw();s.pixels("alarm_gate_redraw",partial);
    }else{
      s.action("alarm","touch_gap");auto a=screen.handleTap(160,132);
      s.check(a==AlarmSettingsScreen::Action::None&&screen.editConfig().hour==before.hour&&screen.editConfig().minute==before.minute&&screen.editConfig().daysMask==before.daysMask,"alarm_gap_inert");screen.draw();
    }
    s.clip("alarm_clip");
  }
}

void tones(Session& s){
  OtaService ota;SoundSettingsScreen screen(display,unicodeText);
  std::vector<soundlogic::Choice> installed;
  installed.push_back(choice("default"));
  const unsigned n=1+s.pick(24);
  for(unsigned i=1;i<n;++i){
    char id[32],ver[24];snprintf(id,sizeof(id),"fixture_%u",i);
    snprintf(ver,sizeof(ver),"1.%u.%u",i,s.pick(100));
    installed.push_back(choice(id,ver));
  }
  auto fillCatalog=[&](unsigned count){
    ota.catalog.count=count;
    for(unsigned i=0;i<count;++i){
      auto& e=ota.catalog.entries[i];
      snprintf(e.id,sizeof(e.id),"fixture_%u",i+1);
      snprintf(e.version,sizeof(e.version),"1.%u.0",i);
      snprintf(e.title,sizeof(e.title),"Preizkus %u čšž %s",i,i%2?"z zelo dolgim naslovom in dodatnimi besedami":"🌿");
    }
  };
  fillCatalog(1+s.pick(24));
  auto saved=installed[s.pick(installed.size())],draft=saved;
  screen.reset(saved,&ota);page(screen,0,installed.data(),installed.size());
  soundpreview::Request pending;soundpreview::Window window;
  unsigned nominal=0;
  for(s.step=0;s.step<24;++s.step){
    unsigned op=s.pick(12);
    bool eligible=s.pick(4)!=0;
    ota.freshness=s.pick(3)==0?soundlogic::CatalogFreshness::Cached:soundlogic::CatalogFreshness::Live;
    auto stop=[&](){pending.cancel();window.stop();};
    if(op<3){
      s.action("sound","tap_row");unsigned row=s.pick(3);
      auto off=screen.pageOffset();bool cat=screen.catalogVisible();
      auto before=draft;
      auto action=screen.tap(22,48+43*row,eligible);
      if(cat){
        const bool available=off+row<ota.catalog.count;
        s.check(action==(available&&eligible&&ota.freshness==soundlogic::CatalogFreshness::Live?SoundSettingsScreen::Action::Download:SoundSettingsScreen::Action::None),"sound_catalog_eligibility");
        if(action==SoundSettingsScreen::Action::Download)
          s.check(!strcmp(screen.downloadId(),ota.catalog.entries[off+row].id),"sound_catalog_id");
      }else if(off+row<installed.size()){
        s.check(action==SoundSettingsScreen::Action::Preview,"sound_draft_preview_action");
        draft=installed[off+row];s.check(sameChoice(draft,screen.choice()),"sound_draft_selected");
        stop();pending.queue(nominal);
      }else s.check(action==SoundSettingsScreen::Action::None,"sound_empty_row_inert");
      if(cat)s.check(sameChoice(before,screen.choice()),"sound_catalog_preserves_draft");
    }else if(op==3||op==4){
      s.action("sound","page_navigation");stop();
      auto off=screen.pageOffset();size_t total=screen.catalogVisible()?ota.catalog.count:installed.size();
      auto a=screen.tap(op==3?8:48,195,eligible);
      size_t expected=off;
      if(op==3&&off)expected-=3;
      if(op==4&&off+3<total)expected+=3;
      s.check(screen.pageOffset()==expected,"sound_page_edge");
      if(a==SoundSettingsScreen::Action::RefreshInstalled)page(screen,screen.pageOffset(),installed.data(),installed.size());
    }else if(op==5){
      s.action("sound","toggle_catalog");stop();bool cat=screen.catalogVisible();
      auto a=screen.tap(89,195,eligible);
      s.check(screen.catalogVisible()!=cat&&screen.pageOffset()==0,"sound_catalog_toggle");
      s.check(a==(cat?SoundSettingsScreen::Action::RefreshInstalled:SoundSettingsScreen::Action::FetchCatalog),"sound_catalog_action");
      if(cat)page(screen,0,installed.data(),installed.size());
    }else if(op==6){
      s.action("sound","explicit_save");stop();
      auto a=screen.tap(205,195,eligible);
      if(!screen.catalogVisible()){
        s.check(a==SoundSettingsScreen::Action::Save,"sound_explicit_save_action");
        if(eligible)saved=draft;
        // Real UI exits on successful save, reopening reads the saved value.
        if(eligible){screen.reset(saved,&ota);page(screen,0,installed.data(),installed.size());}
      } else s.check(a==SoundSettingsScreen::Action::FetchCatalog,"sound_refresh_action");
    }else if(op==7){
      s.action("sound","back_discard");stop();
      s.check(screen.tap(0,0,eligible)==SoundSettingsScreen::Action::Back,"sound_back_action");
      draft=saved;screen.reset(saved,&ota);page(screen,0,installed.data(),installed.size());
      s.check(sameChoice(saved,screen.choice()),"sound_back_discards_draft");
    }else if(op==8){
      s.action("sound","catalog_shrink_refresh");if(screen.catalogVisible())fillCatalog(s.pick(ota.catalog.count+1));
    }else if(op==9){
      s.action("sound","preview_ready");nominal+=s.pick(2300);
      auto a=pending.poll(nominal,eligible,true);
      if(a==soundpreview::PendingAction::Begin){pending.began();window.start(nominal);}
      else if(a==soundpreview::PendingAction::Timeout)pending.fail();
      else if(a==soundpreview::PendingAction::Cancel)stop();
    }else if(op==10){
      s.action("sound","preview_time_or_alarm");nominal+=s.pick(10000);
      if(window.expired(nominal)||!eligible)stop();
      s.check(!window.expired(nominal),"preview_timer_bound");
    }else{
      s.action("sound","touch_gutter");auto before=draft;
      s.check(screen.tap(88,194,eligible)==SoundSettingsScreen::Action::None&&sameChoice(before,screen.choice()),"sound_gap_inert");
    }
    screen.draw("idle",eligible,pending.pending()||window.active(),pending.failed());
    if(screen.catalogVisible()&&ota.catalog.count)
      s.check(screen.pageOffset()<ota.catalog.count,"sound_catalog_page_valid");
    s.clip("sound_clip");
  }
}

void settings(Session& s){
  SetupPortal screen;
  int p=s.pick(102)-1;bool valid=s.pick(2),rtc=s.pick(2);
  screen.menu(display,unicodeText,false,p);screen.updateClockStatus(display,unicodeText,valid,rtc);
  for(s.step=0;s.step<8;++s.step){
    s.action("settings","battery_rtc_update");
    p=int(s.pick(102))-1;valid=s.pick(2);rtc=s.pick(2);
    screen.updateBattery(display,unicodeText,p);screen.updateClockStatus(display,unicodeText,valid,rtc);
    auto partial=display.pixels;
    SetupPortal full;full.menu(display,unicodeText,false,p);full.updateClockStatus(display,unicodeText,valid,rtc);
    s.pixels("settings_partial_full",partial);s.clip("settings_clip");
  }
}

void ringing(Session& s){
  RingingScreen screen(display,unicodeText);
  bool valid=s.pick(2);int h=s.pick(24),m=s.pick(60);uint8_t snooze=1+s.pick(60);
  screen.draw(valid,h,m,snooze,pump);
  for(s.step=0;s.step<8;++s.step){
    s.action("ringing","time_refresh");valid=s.pick(2);h=s.pick(24);m=s.pick(60);
    screen.refreshCurrentTime(valid,h,m);
    auto partial=display.pixels;screen.draw(valid,h,m,snooze,pump);
    s.pixels("ringing_partial_full",partial);s.clip("ringing_clip");
    s.check(screen.handleTap(4,148)==RingingScreen::Action::Snooze&&screen.handleTap(161,148)==RingingScreen::Action::None&&screen.handleTap(162,148)==RingingScreen::Action::Stop,"ringing_touch_boundary");
  }
}

void messagesTest(Session& s){
  messages.rows.clear();
  const unsigned n=s.pick(9);
  // Malformed sequences and valid unsupported glyphs are independent
  // fixtures, not a reconstruction of actual incoming messages.
  const char* atoms[]={"abc ","\x80","\xf0\x80","\xe2\x82","\xc0\xaf",u8"čšž",u8"🌿",u8"♥","\n","\t","WWWWWWWWWWWWWWWWWWWW"};
  for(unsigned i=0;i<n;++i){
    MessageService::Fixture f;
    snprintf(f.summary.id,sizeof(f.summary.id),"seed_%u_%u",s.seed,i);
    f.summary.channel=s.pick(3);f.summary.time=clockTime.value.epochSeconds-s.pick(300000);
    f.summary.read=s.pick(2);f.detailAvailable=s.pick(5)!=0;
    std::string body;
    for(unsigned j=0;j<1+s.pick(180);++j)body+=atoms[s.pick(sizeof(atoms)/sizeof(atoms[0]))];
    if(body.size()>=messagelogic::kMaxTextBytes)body.resize(messagelogic::kMaxTextBytes-1);
    char normalized[messagelogic::kMaxTextBytes]{};
    snprintf(normalized,sizeof(normalized),"%s",body.c_str());messagelogic::normalizeHearts(normalized,sizeof(normalized));f.body=normalized;
    messagelogic::copyPreviewUtf8(normalized,f.summary.preview,sizeof(f.summary.preview),sizeof(f.summary.preview)-1);
    snprintf(f.summary.sender,sizeof(f.summary.sender),"Test %u %s",i,atoms[s.pick(sizeof(atoms)/sizeof(atoms[0]))]);
    messages.rows.push_back(f);
  }
  MessagesListScreen list(display,unicodeText,messages,clockTime);
  MessageDetailScreen detail(display,unicodeText,messages,clockTime);
  MessagePopup popup(display,unicodeText,messages);
  list.draw();s.clip("messages_clip");
  for(s.step=0;s.step<12;++s.step){
    unsigned op=s.pick(6);
    if(op==0){
      s.action("message","page_next");list.handleTap(234,202);list.draw();
    }else if(op==1){
      s.action("message","page_previous");list.handleTap(8,202);list.draw();
    }else if(op==2){
      s.action("message","open_row");
      auto a=list.handleTap(8,44+52*s.pick(3));
      if(a==MessagesListScreen::Action::OpenDetail){
        size_t i=list.selectedIndex();s.check(i<messages.count(),"message_selected_index");
        if(i<messages.count()){
          detail.open(i);s.check(messages.rows[i].summary.read,"message_read_fixture");detail.draw();
          auto first=display.pixels;detail.handleTap(220,202);detail.handleTap(122,202);
          s.pixels("message_detail_roundtrip",first);detail.handleTap(0,0);list.draw();
        }
      }
    }else if(op==3){
      s.action("message","popup");if(messages.count()){
        hostMillis=UINT32_MAX-s.pick(500);size_t i=s.pick(messages.count());messages.rows[i].summary.read=false;popup.show(i);
        popup.draw(1);const std::string chosen=messages.rows[i].summary.id;
        // New incoming item changes index but must preserve identity.
        auto add=messages.rows[i];snprintf(add.summary.id,sizeof(add.summary.id),"new_%u",s.step);
        messages.rows.insert(messages.rows.begin(),add);popup.update();
        s.check(popup.active()&&popup.messageIndex()<messages.count()&&!strcmp(messages.rows[popup.messageIndex()].summary.id,chosen.c_str()),"message_popup_identity");
        hostMillis+=600000;popup.update();s.check(popup.active(),"message_popup_wrap_persistent");size_t chosenIndex=0;s.check(popup.takeTap(10,10,chosenIndex)==MessagePopup::Tap::Dismiss&&!popup.active()&&!messages.at(chosenIndex).read,"message_popup_outside_consumed");
      }
      list.draw();
    }else if(op==4){
      s.action("message","remove_message");if(messages.count())messages.rows.erase(messages.rows.begin()+s.pick(messages.count()));list.draw();
    }else{
      s.action("message","tap_row_gap");s.check(list.handleTap(160,92)==MessagesListScreen::Action::None,"message_gap_inert");list.draw();
    }
    s.clip("messages_clip");
  }
}

void homeStates(Session& s){
  messages.rows.clear();photos.healthy=true;
  homeScreen.setPhotoStartResult(PhotoService::StartResult::kReady);
  clockTime.value.valid=true;clockTime.value.hour=s.pick(24);clockTime.value.minute=s.pick(60);
  clockTime.online=false;alarmFixture.value={true,true,7,30};alarmFixture.snoozed=false;
  storage::fixtureHealthy=true;screenMode=ScreenMode::Home;volumeOverlayVisible=false;
  homeScreen.refresh();s.clip("home_clip");
  for(s.step=0;s.step<12;++s.step){
    const unsigned op=s.pick(6);
    if(op<2){
      s.action("home","physical_gate");alarmFixture.value.hardwareAllowed=s.pick(2)!=0;
      homeScreen.refreshAlarm();auto partial=display.pixels;homeScreen.refresh();s.pixels("home_gate_partial",partial);
    }else if(op==2){
      s.action("home","volume_overlay_and_photo_revision");screenMode=ScreenMode::Home;
      volumeOverlayPercent=s.pick(101);drawVolumeOverlay();
      volumeOverlayPercent=s.pick(101);drawVolumeOverlay();
      if(s.pick(2)){homeScreen.nextPhoto();drawVolumeOverlay();}
      dismissVolumeOverlay();auto partial=display.pixels;homeScreen.refresh();s.pixels("home_volume_restore",partial);
    }else if(op==3){
      s.action("home","wifi_time_snooze_refresh");clockTime.online=s.pick(2);clockTime.value.valid=s.pick(2);
      alarmFixture.snoozed=s.pick(2);homeScreen.refresh();
      auto before=display.pixels;homeScreen.flashMessagesControl();homeScreen.flashAlarmControl();s.pixels("home_flash_restore",before);
    }else if(op==4){
      s.action("home","ringing_volume_time_change");
      screenMode=ScreenMode::Ringing;clockTime.value.valid=true;
      clockTime.value.hour=s.pick(24);clockTime.value.minute=s.pick(60);
      ringingScreen.draw(true,clockTime.value.hour,clockTime.value.minute,10,pump);
      volumeOverlayPercent=s.pick(101);drawVolumeOverlay();
      clockTime.value.minute=(clockTime.value.minute+1)%60;
      dismissVolumeOverlay();auto partial=display.pixels;
      ringingScreen.draw(true,clockTime.value.hour,clockTime.value.minute,10,pump);
      s.pixels("ringing_volume_restore",partial);
      screenMode=ScreenMode::Home;homeScreen.refresh();
    }else{
      s.action("home","storage_failure_and_wifi_marker");clockTime.online=false;
      storage::fixtureHealthy=true;homeScreen.refresh();
      const auto healthy=display.pixels;
      storage::fixtureHealthy=false;homeScreen.refreshAlarm();
      size_t diff=0;
      // Wi-Fi icon sits at x=6..28, y=30..48. Storage warning must not
      // overwrite it when both distinct conditions are active.
      for(int y=30;y<49;++y)for(int x=6;x<30;++x)
        diff+=healthy[size_t(y)*320+x]!=display.pixels[size_t(y)*320+x];
      s.check(!diff,"home_storage_preserves_wifi",diff,&healthy);
      auto partial=display.pixels;homeScreen.refresh();s.pixels("home_storage_partial",partial);
      storage::fixtureHealthy=true;homeScreen.refresh();
    }
    s.clip("home_clip");
  }
  storage::fixtureHealthy=true;volumeOverlayVisible=false;
}
void titles(Session& s){
  OtaService ota;ota.catalog.count=1;ota.freshness=soundlogic::CatalogFreshness::Live;
  auto& entry=ota.catalog.entries[0];
  snprintf(entry.id,sizeof(entry.id),"fixture");
  snprintf(entry.version,sizeof(entry.version),"1.0.0");
  SoundSettingsScreen screen(display,unicodeText);
  auto def=choice("default");
  screen.reset(def,&ota);page(screen,0,&def,1);
  screen.tap(144,220,true);
  const char* names[]={"ascii_spaces","zero_width","line_separator","paragraph_separator","bom","emoji_only","valid_mixed","invalid_truncated","invalid_continuation","max_ascii"};
  const char* values[]={"    ",u8"​",u8" ",u8" ",u8"﻿",u8"🌿",u8"Čudovito jutro 🌿","\xe2\x82","\x80","WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"};
  for(unsigned i=0;i<sizeof(values)/sizeof(values[0]);++i){
    s.step=i;s.action("title",names[i]);
    bool accepted=soundlogic::validTitle(values[i]);
    snprintf(entry.title,sizeof(entry.title),"%s",values[i]);
    if(!accepted){std::cout<<"TITLE "<<names[i]<<" accepted=no\n";continue;}
    screen.draw("idle",true,false,false);
    size_t ink=0;
    for(int y=53;y<80;++y)for(int x=22;x<205;++x)
      if(display.pixels[size_t(y)*320+x]==clockui::ink)++ink;
    std::cout<<"TITLE "<<names[i]<<" accepted=yes ink_pixels="<<ink<<"\n";
    s.check(ink>0,(std::string("title_visible_")+names[i]).c_str());
    s.clip("title_clip");
  }
  // Worst valid installed version has 23 characters. Protect the tag and
  // its four-pixel breathing room: a long title must not alter those pixels.
  s.step=100;s.action("title","long_version_overlap");
  auto installed=choice("fixture","1234567.1234567.1234567");
  screen.reset(def,&ota);page(screen,0,&installed,1);
  snprintf(entry.title,sizeof(entry.title),"WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");
  screen.draw("idle",true,false,false);auto longTitle=display.pixels;
  clockui::font(unicodeText,u8g2_font_6x12_te);
  int left=298-unicodeText.getUTF8Width(installed.version);
  snprintf(entry.title,sizeof(entry.title),"K");
  screen.draw("idle",true,false,false);
  size_t diff=0;
  for(int y=53;y<80;++y)for(int x=std::max(22,left-4);x<299;++x)
    diff+=display.pixels[size_t(y)*320+x]!=longTitle[size_t(y)*320+x];
  std::cout<<"TITLE long_version_tag_left="<<left<<" protected_diff="<<diff<<"\n";
  s.check(diff==0,"title_version_overlap",diff,&longTitle);
  s.clip("title_clip");
}
unsigned run(){
  Session s;const char* chosen=getenv("MATEJA_UI_SEED");unsigned first=chosen?strtoul(chosen,nullptr,10):0;
  const char* env=getenv("MATEJA_UI_SEEDS");unsigned total=chosen?1:env?strtoul(env,nullptr,10):64;
  total=std::min<unsigned>(total,4096);
  for(unsigned i=0;i<total;++i){
    s.seed=first+i;s.rng.seed(s.seed);
    display.clipped=display.writes=0;
    alarms(s);tones(s);settings(s);ringing(s);messagesTest(s);homeStates(s);
  }
  titles(s);
  unsigned failures=0;for(auto& it:s.errors){failures+=it.second;std::cout<<"SEEDED_ERROR "<<it.first<<"="<<it.second<<"\n";}
  for(auto& it:s.counts)std::cout<<"SEEDED_DOMAIN "<<it.first<<"="<<it.second<<"\n";
  std::cout<<"SEEDED_SUMMARY seeds="<<total<<" actions="<<s.actions<<" assertions="<<s.assertions<<" renders="<<s.rendered<<" failures="<<failures<<"\n";
  return failures;
}
}

#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "AlarmScreens.h"
#include "LocalSettingsScreens.h"
#include "SetupPortal.h"
#include "SoundSettingsScreen.h"
#include "OtaService.h"
#include "MessageScreens.h"
#include "HomeScreen.h"
#include "DeviceStore.h"
#include "ClockUi.h"
#include <array>
#include <numeric>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <cstdio>

struct Framebuffer : Adafruit_GFX {
  Framebuffer():Adafruit_GFX(320,240){}
  std::array<uint16_t,320*240> pixels{};
  size_t clipped=0, writes=0;
  int ax=0,ay=0,aw=0,apos=0;
  void setAddrWindow(int x,int y,int w,int){ax=x;ay=y;aw=w;apos=0;}
  void writePixels(uint16_t* p,size_t n){for(size_t i=0;i<n;++i,++apos)drawPixel(ax+apos%aw,ay+apos/aw,p[i]);}
  void drawPixel(int16_t x,int16_t y,uint16_t c) override {
    ++writes;
    if(x<0||x>=320||y<0||y>=240){++clipped;return;}
    pixels[size_t(y)*320+x]=c;
  }
};
// Exact main.cpp renderer bodies are generated at build time. Their global
// inputs below are explicitly synthetic and only model the displayed values.
Framebuffer display;
U8G2_FOR_ADAFRUIT_GFX unicodeText;
PhotoService photos(display);
TimeService clockTime;
MessageService messages;
struct FixtureAlarm : AlarmStatusProvider {
  home::AlarmStatus value{true,true,7,30};
  bool snoozed=false;
  home::AlarmStatus status()const override{return value;}
  bool snoozeActive()const override{return snoozed;}
} alarmFixture;
HomeScreen homeScreen(display,unicodeText,photos,clockTime,messages,alarmFixture);
RingingScreen ringingScreen(display,unicodeText);
enum class ScreenMode {Home,Ringing,AnniversaryInvitation,AnniversaryGallery,AnniversarySync};
ScreenMode screenMode=ScreenMode::Home;
struct FixtureBrightness {bool blank=false;bool screenBlanked()const{return blank;}} brightness;
struct FixtureAnniversary {
  anniversary::RelationshipDate relation{2024,1,11};
  unsigned count=0;bool marked=false,K=true;
  const anniversary::RelationshipDate& relationshipDate()const{return relation;}
  unsigned revealCount()const{return count;}
  const char* revealId(unsigned)const{return "synthetic-pattern";}
  bool markViewed(){marked=true;return K;}
} anniversaryState;
unsigned anniversaryGalleryIndex=0;
uint32_t anniversaryNextPollMs=0;
void showHome(){screenMode=ScreenMode::Home;homeScreen.refresh();}
struct PhotoProcessingWorker {enum class State{kIdle,kProcessing};};
struct FixtureSync{
  unsigned total=0,index=0;bool running=false;
  PhotoProcessingWorker::State state=PhotoProcessingWorker::State::kIdle;
  unsigned progressAssetCount()const{return total;}
  unsigned progressAssetIndex()const{return index;}
  PhotoProcessingWorker::State workerState()const{return state;}
  bool active()const{return running;}
} syncFixture;
FixtureSync* immichSync=&syncFixture;
constexpr uint16_t kFallbackBackground=0x1082;
uint32_t volumeOverlayDrawMs=0;bool volumeOverlayDirty=false,volumeOverlayVisible=false;
uint8_t volumeOverlayPercent=57;
#include "main_render.inc"
void renderPhoneWait(Adafruit_GFX&,U8G2_FOR_ADAFRUIT_GFX&);
bool renderPhoneActive(Adafruit_GFX&,U8G2_FOR_ADAFRUIT_GFX&);
static std::string folder;
static std::ofstream metrics;
static unsigned frames=0,checks=0,audioCalls=0;
void pump(){++audioCalls;}
void expect(bool b,const char* name){
  ++checks;
  if(!b){std::cerr<<"FAIL "<<name<<"\n";throw std::runtime_error(name);}
  std::cout<<"PASS "<<name<<"\n";
}
void capture(Framebuffer& d,const char* name){
  ++frames;
  const std::string file=folder+"/"+name+".ppm";
  std::ofstream out(file,std::ios::binary);
  out<<"P6\n320 240\n255\n";
  uint64_t hash=1469598103934665603ULL;
  for(uint16_t c:d.pixels){
    const auto r=(c>>11)&31,g=(c>>5)&63,b=c&31;
    const unsigned char rgb[]={static_cast<unsigned char>((r<<3)|(r>>2)),
      static_cast<unsigned char>((g<<2)|(g>>4)),static_cast<unsigned char>((b<<3)|(b>>2))};
    out.write(reinterpret_cast<const char*>(rgb),3);
    hash=(hash^c)*1099511628211ULL;
  }
  metrics<<name<<","<<d.writes<<","<<d.clipped<<","<<hash<<"\n";
  std::cout<<"FRAME "<<name<<" clipped="<<d.clipped<<" writes="<<d.writes<<"\n";
  d.clipped=d.writes=0;
}
soundlogic::Choice choice(const char* id,const char* ver=""){
  soundlogic::Choice c{};snprintf(c.id,sizeof(c.id),"%s",id);
  snprintf(c.version,sizeof(c.version),"%s",ver);return c;
}
void page(SoundSettingsScreen& sc,size_t offset,const soundlogic::Choice* items,size_t count,bool trunc=false){
  auto n=std::min(sc.capacity(),offset<count?count-offset:0);
  for(size_t i=0;i<n;++i)sc.choices()[i]=items[offset+i];
  sc.setChoices(n,count,trunc);
}
int main(int argc,char** argv){
  if(argc!=2)return 2;
  folder=argv[1];metrics.open(folder+"/metrics.csv");
  metrics<<"frame,pixel_writes,clipped_pixel_attempts,rgb565_hash\n";
  auto& d=display;auto& t=unicodeText;t.begin(d);
  SetupPortal setup;
  setup.menu(d,t,false,97);setup.updateClockStatus(d,t,true,true);capture(d,"01_settings_97_rtc");
  setup.updateBattery(d,t,8);capture(d,"02_settings_low_battery");
  setup.updateBattery(d,t,0);capture(d,"03_settings_zero_battery");
  setup.updateBattery(d,t,-1);setup.updateClockStatus(d,t,true,false);capture(d,"04_settings_unknown_battery_invalid_rtc");
  setup.updateClockStatus(d,t,false,false);capture(d,"05_settings_invalid_time");
  setup.menu(d,t,true,-1);capture(d,"06_settings_busy");
  renderPhoneWait(d,t);capture(d,"06b_phone_setup_wait");
  if(renderPhoneActive(d,t))capture(d,"06c_phone_setup_active_fixture");
  else std::cout<<"SKIP phone AP QR fixture: qrencode unavailable\n";
  LocalSettingsScreens local(d,t);
  anniversary::RelationshipDate date{};date.year=2024;date.month=4;date.day=11;
  local.beginDate(date,true);local.drawDate();capture(d,"07_anniversary_date");
  expect(local.dateTap(20,20)==LocalSettingsScreens::Action::Back,"date back");
  expect(local.dateTap(160,120)==LocalSettingsScreens::Action::None,"date readonly");
  local.beginDate(date,false);local.drawDate();capture(d,"08_anniversary_unavailable");
  local.drawOta("1.1.8","idle","",true,false);capture(d,"09_ota_idle");
  local.drawOta("1.1.8","waiting_wifi","",false,false);capture(d,"10_ota_waiting_wifi");
  local.drawOta("1.1.8","failed","",true,true);capture(d,"11_ota_failed");
  local.drawOta("1.1.8","idle","1.1.9",true,false);capture(d,"12_ota_available");
  local.drawOta("1.1.8","downloading","1.1.9",false,false);capture(d,"13_ota_busy");
  expect(local.otaTap(20,20)==LocalSettingsScreens::Action::Back,"ota back");
  expect(local.otaTap(160,198)==LocalSettingsScreens::Action::CheckUpdate,"ota check request");
  expect(local.otaTap(17,198)==LocalSettingsScreens::Action::None,"ota button left boundary");
  expect(local.otaTap(302,198)==LocalSettingsScreens::Action::None,"ota button right boundary");
  AlarmSettingsScreen alarm(d,t);
  alarmclock::AlarmConfig cfg{};cfg.hour=0;cfg.minute=0;cfg.softwareEnabled=true;cfg.daysMask=0x7f;cfg.snoozeMinutes=10;cfg.volume=57;
  alarm.beginEdit(cfg);alarm.draw();capture(d,"14_alarm_enabled");
  expect(alarm.handleTap(40,100)==AlarmSettingsScreen::Action::None&&alarm.editConfig().hour==23,"hour wrap minus");
  expect(alarm.handleTap(134,100)==AlarmSettingsScreen::Action::None&&alarm.editConfig().hour==0,"hour wrap plus");
  expect(alarm.handleTap(186,100)==AlarmSettingsScreen::Action::None&&alarm.editConfig().minute==55,"minute wrap minus");
  expect(alarm.handleTap(280,100)==AlarmSettingsScreen::Action::None&&alarm.editConfig().minute==0,"minute wrap plus");
  expect(alarm.handleTap(276,22)==AlarmSettingsScreen::Action::None&&!alarm.editConfig().softwareEnabled,"alarm toggle off");
  alarm.draw();capture(d,"15_alarm_disabled");
  alarm.handleTap(276,22);alarm.setHardwareAllowed(false);capture(d,"16_alarm_hardware_blocked");
  alarm.setHardwareAllowed(true);
  for(unsigned day=0;day<7;++day){
    auto rect=AlarmSettingsScreen::dayTarget(day);
    auto before=alarm.editConfig().daysMask;
    alarm.handleTap(rect.x+rect.width/2,rect.y+rect.height/2);
    expect(alarm.editConfig().daysMask==(before==(1u<<day)?before:(before^(1u<<day))),"day toggle / final selected day protected");
  }
  alarm.draw();capture(d,"17_alarm_last_day_error");
  expect(alarm.handleTap(160,216)==AlarmSettingsScreen::Action::Save,"alarm explicit save");
  expect(alarm.handleTap(208,24)==AlarmSettingsScreen::Action::Settings,"alarm settings navigation");
  expect(alarm.handleTap(20,20)==AlarmSettingsScreen::Action::Cancel,"alarm cancel");
  alarm.beginEdit(cfg);alarm.draw();
  alarm.checkRepeatStart(134,100,1000);alarm.handleRepeat(true,134,100,1449);
  expect(alarm.editConfig().hour==0,"repeat initial hold threshold");
  alarm.handleRepeat(true,134,100,1450);
  expect(alarm.editConfig().hour==1,"repeat after threshold");
  alarm.handleRepeat(true,134,100,1570);
  expect(alarm.editConfig().hour==2,"repeat cadence");
  alarm.handleRepeat(true,5,5,1700);alarm.handleRepeat(true,134,100,1840);
  expect(alarm.editConfig().hour==2,"repeat move outside cancels");
  capture(d,"18_alarm_repeat_partial");
  auto partial=d.pixels;alarm.draw();capture(d,"19_alarm_repeat_full");
  expect(partial==d.pixels,"hour repeat partial pixels equal full redraw");
  alarm.checkRepeatStart(280,100,2000);alarm.handleRepeat(true,280,100,2450);
  alarm.handleRepeat(true,280,100,2570);alarm.handleRepeat(false,280,100,2590);
  capture(d,"19b_alarm_minute_repeat_partial");partial=d.pixels;alarm.draw();
  capture(d,"19c_alarm_minute_repeat_full");
  expect(partial==d.pixels,"minute repeat partial pixels equal full redraw");
  alarm.handleTap(280,216);expect(alarm.detailsVisible(),"alarm more details");alarm.draw();capture(d,"20_alarm_details");
  alarm.setLiveVolume(0);capture(d,"21_alarm_volume_zero");
  alarm.setLiveVolume(100);capture(d,"22_alarm_volume_full");
  partial=d.pixels;alarm.draw();capture(d,"23_alarm_volume_full_redraw");
  expect(partial==d.pixels,"volume partial pixels equal full redraw");
  for(int i=0;i<70;++i)alarm.handleTap(46,102);
  expect(alarm.editConfig().snoozeMinutes==1,"snooze lower limit");alarm.draw();capture(d,"24_alarm_snooze_one");
  for(int i=0;i<70;++i)alarm.handleTap(274,102);
  expect(alarm.editConfig().snoozeMinutes==60,"snooze upper limit");alarm.draw();capture(d,"25_alarm_snooze_sixty");
  alarm.setSaveError(true);alarm.draw();capture(d,"26_alarm_details_save_error");
  expect(alarm.handleTap(160,216)==AlarmSettingsScreen::Action::Save,"detail explicit save");
  alarm.handleTap(20,20);expect(!alarm.detailsVisible(),"detail back");
  RingingScreen ringing(d,t);ringing.draw(true,7,30,10,pump);capture(d,"27_ringing");
  expect(audioCalls>=10,"ringing render pumps audio between chunks");
  expect(ringing.handleTap(80,190)==RingingScreen::Action::Snooze,"ringing snooze touch");
  expect(ringing.handleTap(240,190)==RingingScreen::Action::Stop,"ringing stop touch");
  expect(ringing.handleTap(160,190)==RingingScreen::Action::None,"ringing gap is inert");
  ringing.refreshCurrentTime(true,7,31);capture(d,"28_ringing_partial_time");partial=d.pixels;
  ringing.draw(true,7,31,10,pump);capture(d,"29_ringing_full_time");
  expect(partial==d.pixels,"ringing time partial pixels equal full redraw");
  ringing.draw(false,0,0,60,pump);capture(d,"30_ringing_invalid_time");
  OtaService ota;SoundSettingsScreen sound(d,t);
  const soundlogic::Choice installed[]={choice("default"),choice("morning_dew","1.1.6"),choice("forest_dawn","1.1.6"),choice("sunrise_bells","1.1.6"),choice("quiet_meadow","1.1.6"),choice("gentle_stream","1.1.6"),choice("morning_dew","1.1.7")};
  sound.reset(installed[0],&ota);page(sound,0,installed,7);
  sound.draw("idle",true,false,false);capture(d,"31_sound_installed");
  expect(sound.tap(150,110,true)==SoundSettingsScreen::Action::Preview&&strcmp(sound.choice().id,"morning_dew")==0,"sound tap draft preview");
  sound.draw("idle",false,true,false);capture(d,"32_sound_preview_active");
  sound.draw("idle",true,false,true);capture(d,"33_sound_preview_failed");
  expect(sound.tap(258,220,true)==SoundSettingsScreen::Action::Save,"sound explicit save");
  sound.draw("idle",true,false,false);capture(d,"34_sound_unsaved_draft");
  expect(sound.tap(66,220,true)==SoundSettingsScreen::Action::RefreshInstalled&&sound.pageOffset()==3,"installed next page");
  page(sound,3,installed,7);sound.draw("idle",true,false,false);capture(d,"35_sound_installed_page2");
  expect(sound.tap(66,220,true)==SoundSettingsScreen::Action::RefreshInstalled&&sound.pageOffset()==6,"installed final page");
  page(sound,6,installed,7);sound.draw("idle",true,false,false);capture(d,"36_sound_installed_page3");
  expect(sound.tap(66,220,true)==SoundSettingsScreen::Action::None,"installed final page boundary");
  expect(sound.tap(26,220,true)==SoundSettingsScreen::Action::RefreshInstalled,"installed previous page");
  expect(sound.tap(144,220,true)==SoundSettingsScreen::Action::FetchCatalog&&sound.catalogVisible(),"catalog open");
  sound.draw("waiting_wifi",false,false,false);capture(d,"37_catalog_empty_waiting");
  ota.catalog.count=4;const char* ids[]={"morning_dew","forest_dawn","sunrise_bells","quiet_meadow"};
  const char* names[]={u8"Jutranja rosa",u8"Gozdno jutro",u8"Zelo dolg naslov · čudovito jutro in svetel sončni vzhod",u8"Tihi travnik"};
  for(size_t i=0;i<4;++i){
    snprintf(ota.catalog.entries[i].id,sizeof(ota.catalog.entries[i].id),"%s",ids[i]);
    snprintf(ota.catalog.entries[i].title,sizeof(ota.catalog.entries[i].title),"%s",names[i]);
    snprintf(ota.catalog.entries[i].version,sizeof(ota.catalog.entries[i].version),"1.1.6");
  }
  ota.freshness=soundlogic::CatalogFreshness::Cached;sound.draw("idle",true,false,false);capture(d,"38_catalog_cached_long_utf8_title");
  expect(sound.tap(150,110,true)==SoundSettingsScreen::Action::None,"cached catalog cannot download");
  sound.draw("idle",true,false,false);capture(d,"39_catalog_cached_rejected");
  ota.freshness=soundlogic::CatalogFreshness::Live;sound.setCatalogInstalled(0,true);
  sound.tap(0,100,true);sound.draw("idle",true,false,false);capture(d,"40_catalog_live_installed");
  expect(sound.tap(150,65,true)==SoundSettingsScreen::Action::None,"installed catalog row inert");
  expect(sound.tap(150,110,false)==SoundSettingsScreen::Action::None,"busy catalog cannot download");
  expect(sound.tap(150,110,true)==SoundSettingsScreen::Action::Download&&strcmp(sound.downloadId(),"forest_dawn")==0,"live catalog download");
  sound.draw("downloading",false,false,false);capture(d,"41_catalog_downloading");
  sound.draw("failed",false,false,false);capture(d,"42_catalog_failure");
  expect(sound.tap(66,220,true)==SoundSettingsScreen::Action::CatalogPage&&sound.pageOffset()==3,"catalog next page");
  sound.draw("idle",true,false,false);capture(d,"43_catalog_last_page");
  expect(sound.tap(66,220,true)==SoundSettingsScreen::Action::None,"catalog final boundary");
  expect(sound.tap(258,220,true)==SoundSettingsScreen::Action::FetchCatalog,"catalog refresh");
  expect(sound.tap(144,220,true)==SoundSettingsScreen::Action::RefreshInstalled&&!sound.catalogVisible(),"catalog back to installed");
  page(sound,0,installed,7,true);sound.draw("idle",true,false,false);capture(d,"44_sound_truncated");
  expect(sound.tap(20,20,true)==SoundSettingsScreen::Action::Back,"sound back");
  sound.reset(installed[0],&ota);sound.setChoices(0,0,false);sound.draw("idle",false,false,false);capture(d,"45_sound_empty");
  expect(sound.tap(150,65,true)==SoundSettingsScreen::Action::None,"no installed row touch");
#if defined(MATEJA_UI_ACCEPTANCE_119)
  sound.reset(installed[0],&ota);page(sound,0,installed,7);
  sound.tap(144,220,true);ota.freshness=soundlogic::CatalogFreshness::Live;
  sound.setNetworkHint(u8"Budilka je blizu · počakaj");
  sound.draw("idle",false,false,false);capture(d,"46_catalog_near_alarm_hint");
  sound.setNetworkHint("");
  ota.soundRequest=true;sound.draw("downloading",false,false,false);
  capture(d,"47_catalog_request_active");ota.soundRequest=false;
  ota.errorText="hash_mismatch";sound.draw("failed",false,false,false);
  capture(d,"48_catalog_detailed_failure");ota.errorText="";
  ota.soundResultText="installed";sound.setCatalogInstalled(1,true);sound.draw("idle",true,false,false);
  capture(d,"49_catalog_install_success");
  ota.soundResultText="already-installed";sound.draw("idle",true,false,false);
  capture(d,"50_catalog_already_installed");ota.soundResultText="";
#endif
  // Actual home renderer using a clearly synthetic, no-photo fixture.
  clockTime.value.valid=true;clockTime.value.epochSeconds=1798266600;
  clockTime.value.year=2026;clockTime.value.month=11;clockTime.value.day=26;
  clockTime.value.weekday=6;clockTime.value.hour=7;clockTime.value.minute=30;
  clockTime.online=true;homeScreen.setPhotoStartResult(PhotoService::StartResult::kReady);
  expect(homeScreen.showInitial(),"home renders fixture");capture(d,"51_home_online_armed_fixture");
  const auto revision=homeScreen.renderRevision();
  expect(homeScreen.nextPhoto()&&homeScreen.renderRevision()==revision+1,"home next fixture and revision");
  capture(d,"52_home_next_fixture");
  expect(homeScreen.previousPhoto(),"home previous fixture");
  clockTime.online=false;expect(homeScreen.wifiIndicatorChanged(),"home WiFi transition detected");
  homeScreen.refresh();capture(d,"53_home_offline");
  expect(!homeScreen.wifiIndicatorChanged(),"home WiFi marker updated");
  clockTime.value.valid=false;homeScreen.refresh();capture(d,"54_home_invalid_clock");
  clockTime.value.valid=true;alarmFixture.snoozed=true;homeScreen.refresh();capture(d,"55_home_snoozed");
  expect(home::isSnoozeIndicatorTouch(280,120,true)&&!home::isSnoozeIndicatorTouch(280,120,false),"home snooze target gate");
  alarmFixture.snoozed=false;alarmFixture.value.hardwareAllowed=false;homeScreen.refresh();capture(d,"56_home_alarm_hardware_blocked");
  alarmFixture.value.softwareEnabled=false;homeScreen.refresh();capture(d,"57_home_alarm_off");
  storage::fixtureHealthy=false;homeScreen.refresh();capture(d,"58_home_storage_failure");storage::fixtureHealthy=true;
  homeScreen.setPhotoStartResult(PhotoService::StartResult::kSdUnavailable);expect(!homeScreen.showInitial(),"home SD unavailable");capture(d,"59_home_sd_unavailable");
  homeScreen.setPhotoStartResult(PhotoService::StartResult::kInvalidManifest);expect(!homeScreen.showInitial(),"home invalid manifest");capture(d,"60_home_bad_manifest");
  homeScreen.setPhotoStartResult(PhotoService::StartResult::kReady);photos.healthy=false;expect(!homeScreen.refresh(),"home failed fixture decode");capture(d,"61_home_photo_failed");photos.healthy=true;
  // Populate only dummy messages, using the production message text/heart logic.
  MessagesListScreen list(d,t,messages,clockTime);MessageDetailScreen detail(d,t,messages,clockTime);MessagePopup popup(d,t,messages);
  list.draw();capture(d,"62_messages_empty");
  expect(list.handleTap(160,70)==MessagesListScreen::Action::None,"empty message list inert");
  const char* sample[]={u8"Preizkusno sporočilo ♥; č, š, ž.",u8"Naslednji zapis; drugi dan.",u8"Dolg prikaz za preizkus preloma besedila.",u8"Četrti zapis"};
  for(unsigned j=0;j<4;++j){
    MessageService::Fixture f;
    snprintf(f.summary.id,sizeof(f.summary.id),"fixture-%u",j);
    snprintf(f.summary.sender,sizeof(f.summary.sender),"%s",j==0?"Testni pošiljatelj":j==1?"Testni dolg naziv pošiljatelja za obrezovanje":"Testna oseba");
    f.summary.time=clockTime.value.epochSeconds-(j?int64_t(j)*86400:1);f.summary.read=j==1;
    char body[messagelogic::kMaxTextBytes]{};
    snprintf(body,sizeof(body),"%s",sample[j]);
    if(j==0)for(int k=0;k<8;++k)strncat(body,u8"\nTo je umetno besedilo z diakritiko čšž. https://example.invalid/preizkus-dolge-besede",sizeof(body)-strlen(body)-1);
    messagelogic::normalizeHearts(body,sizeof(body));f.body=body;
    messagelogic::copyPreviewUtf8(body,f.summary.preview,sizeof(f.summary.preview),sizeof(f.summary.preview)-1);
    messages.rows.push_back(f);
  }
  homeScreen.refresh();capture(d,"63_home_unread_badge");
  for(int j=0;j<8;++j){auto f=messages.rows[2];snprintf(f.summary.id,sizeof(f.summary.id),"extra-%d",j);messages.rows.push_back(f);}
  homeScreen.refresh();capture(d,"64_home_unread_9plus");
  messages.rows.resize(4);
  list.draw();capture(d,"65_messages_list");
  expect(list.handleTap(160,47)==MessagesListScreen::Action::OpenDetail&&list.selectedIndex()==0,"message row opens detail");
  expect(list.handleTap(160,93)==MessagesListScreen::Action::None,"message row gap inert");
  expect(list.handleTap(274,220)==MessagesListScreen::Action::None,"message next page");
  list.draw();capture(d,"66_messages_list_last_page");
  expect(list.handleTap(160,65)==MessagesListScreen::Action::OpenDetail&&list.selectedIndex()==3,"message last-page row index");
  expect(list.handleTap(38,220)==MessagesListScreen::Action::None,"message previous page");
  expect(list.handleTap(20,20)==MessagesListScreen::Action::Back,"message list back");
  detail.open(0);expect(messages.rows[0].summary.read,"message detail marks read in fixture");detail.draw();capture(d,"67_message_detail_long_utf8");
  partial=d.pixels;detail.handleTap(274,220);capture(d,"68_message_detail_page2");
  expect(partial!=d.pixels,"message detail pagination changes pixels");
  detail.handleTap(155,220);expect(partial==d.pixels,"message previous page exact pixels");
  expect(detail.handleTap(60,220)==MessageDetailScreen::Action::Back,"message detail close");
  messages.rows[1].detailAvailable=false;detail.open(1);detail.draw();capture(d,"69_message_detail_preview_fallback");
  detail.open(3);messages.rows.pop_back();detail.draw();capture(d,"70_message_missing_after_open");
  homeScreen.refresh();hostMillis=1000;popup.show(0);popup.draw(homeScreen.renderRevision());capture(d,"71_message_popup");
  expect(popup.active()&&popup.contains(160,100)&&!popup.contains(160,77),"message popup touch bounds");
  hostMillis=5499;popup.update();expect(popup.active(),"message popup before deadline");
  hostMillis=5500;popup.update();expect(!popup.active(),"message popup timeout");
  homeScreen.refresh();capture(d,"72_message_popup_dismiss_restored_home");
  popup.show(0);messages.rows.clear();popup.update();expect(!popup.active(),"message popup removed message dismiss");
  // Actual main rendering logic for volume and anniversary.
  screenMode=ScreenMode::Home;homeScreen.refresh();const auto homeBeforeOverlay=d.pixels;homeScreen.flashMessagesControl();homeScreen.flashAlarmControl();expect(homeBeforeOverlay==d.pixels,"home controls flash restores pixels");volumeOverlayPercent=0;drawVolumeOverlay();capture(d,"73_home_volume_0");
  volumeOverlayPercent=100;drawVolumeOverlay();capture(d,"74_home_volume_100");
  dismissVolumeOverlay();capture(d,"75_home_volume_dismissed");expect(homeBeforeOverlay==d.pixels,"home volume dismissal restores pixels");
  screenMode=ScreenMode::Ringing;ringingScreen.draw(true,7,30,10,pump);const auto ringBeforeOverlay=d.pixels;
  volumeOverlayPercent=57;drawVolumeOverlay();capture(d,"76_ringing_volume_57");
  dismissVolumeOverlay();capture(d,"77_ringing_volume_dismissed");expect(ringBeforeOverlay==d.pixels,"ringing volume dismissal restores pixels");
  anniversaryState.count=0;drawAnniversaryInvitation();capture(d,"78_anniversary_invitation_empty");
  anniversaryState.count=3;drawAnniversaryInvitation();capture(d,"79_anniversary_invitation_three");
  anniversaryGalleryIndex=0;showAnniversaryGallery();capture(d,"80_anniversary_gallery_first");
  anniversaryGalleryIndex=2;showAnniversaryGallery();capture(d,"81_anniversary_gallery_last");
  photos.healthy=false;showAnniversaryGallery();capture(d,"82_anniversary_gallery_error");photos.healthy=true;
  syncFixture.total=0;drawAnniversarySync();capture(d,"83_anniversary_sync_loading");
  syncFixture.total=10;syncFixture.index=4;syncFixture.running=true;drawAnniversarySync();capture(d,"84_anniversary_sync_downloading");
  syncFixture.state=PhotoProcessingWorker::State::kProcessing;drawAnniversarySync();capture(d,"85_anniversary_sync_processing");
  partial=d.pixels;brightness.blank=true;drawAnniversarySync();expect(partial==d.pixels,"blank display suppresses anniversary sync draw");brightness.blank=false;
  std::cout<<"SUMMARY frames="<<frames<<" checks="<<checks<<"\n";
}

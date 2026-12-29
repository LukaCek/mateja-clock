"""Exercise production SetupPortal update and both explicit user close dispatches, no hardware."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_physical_browser_and_other_close_paths(tmp_path):
    src=(ROOT/'src/SetupPortal.cpp').read_text();update=src[src.index('bool SetupPortal::update('):]
    main=(ROOT/'src/main.cpp').read_text();header=(ROOT/'include/SetupPortal.h').read_text();
    assert 'if (x >= 175 && y >= 184) setupPortal.closeByUser();' in main
    assert 'void closeByUser() { if (active()) { cancel_ = true; userClose_ = true; } }' in header
    assert 'void cancel() { cancel_ = true; userClose_ = false; }' in header
    assert 'cancel_ = userClose_ = false;' in src
    unit=tmp_path/'close.cpp';unit.write_text(r"""
#include <cassert>
#include <cstdio>
#include <new>
#include <vector>
#include "SetupPolicy.h"
using setupportal::Step;
uint32_t t=10;uint32_t millis(){return t;}
struct Adafruit_GFX{void fillScreen(int){}void fillRect(int,int,int,int,int){}};struct U8G2_FOR_ADAFRUIT_GFX{};
constexpr int bg=0,WIFI_OFF=0,WIFI_STA=1,WIFI_AP=2;void label(U8G2_FOR_ADAFRUIT_GFX&,const char*,int,int){}void cancelButton(Adafruit_GFX&,U8G2_FOR_ADAFRUIT_GFX&){}void memory(const char*){}
struct WiFiT{int mode_=WIFI_AP;int getMode(){return mode_;}void mode(int n){mode_=n;}int channel(){return 11;}}WiFi;
struct TimeService{bool wifiConnected(){return true;}struct Profiles{int preferred=0;}p;Profiles& profiles(){return p;}void resumeStation(){}void suspendStation(){}} clockService;
enum class NetworkOwner{None,Setup};struct Lease{NetworkOwner n=NetworkOwner::Setup;NetworkOwner owner(){return n;}void release(NetworkOwner){n=NetworkOwner::None;}bool acquire(NetworkOwner x){n=x;return true;}}lease;Lease& networkLease(){return lease;}
bool startAp(Adafruit_GFX&,U8G2_FOR_ADAFRUIT_GFX&,int){return true;}
std::vector<int> events;struct PortalServices{bool staged=false,occupied=false,media=false,previewQueued=false,previewAvailable=true;bool anniversaryPreviewQueued(){return previewQueued;}bool anniversaryPreviewAvailable(){return previewAvailable;}bool otaStaged(){return staged;}bool busy(){return occupied;}bool mediaActive(){return media;}static bool drained(){return true;}static void requestUploadBatch(bool direct){events.push_back(direct?1:2);}void commitOtaOnClose(){events.push_back(4);}};
struct SetupPortal{struct Server{struct Wifi{bool test=false;bool testing(){return test;}bool mediaApPaused(){return false;}}wifi;PortalServices services;bool closing=false,closeDelivered=false,serveResult=true;bool begin(unsigned,int){return true;}bool serve(uint32_t,TimeService&,setupportal::Session*){return serveResult;}};
 Server* server_=nullptr;setupportal::Session session_;bool cancel_=false,userClose_=false,resume_=false,anniversaryPreviewReady_=false;uint32_t stoppedAt_=0,lastSeconds_=0;
 bool update(bool,bool,TimeService&,uint16_t,Adafruit_GFX&,U8G2_FOR_ADAFRUIT_GFX&);
 void stop(){events.push_back(3);delete server_;server_=nullptr;session_.finish();cancel_=userClose_=false;}
 void closeByUser(){if(session_.state!=Step::Idle){cancel_=true;userClose_=true;}}void cancel(){cancel_=true;userClose_=false;}
 void reset(){delete server_;server_=new Server;events.clear();t=10;session_.finish();session_.request(t,false,false);session_.state=Step::Serve;cancel_=userClose_=false;anniversaryPreviewReady_=false;WiFi.mode_=WIFI_AP;}
} p;
"""+update+r"""
int main(){Adafruit_GFX d;U8G2_FOR_ADAFRUIT_GFX text;auto tick=[&](bool alarm=false){return p.update(true,alarm,clockService,0,d,text);};
 p.reset();p.server_->services.previewQueued=true;p.closeByUser();assert(tick()&&(events==std::vector<int>{1,3})&&!p.anniversaryPreviewReady_);assert(!tick()&&events.size()==2);
 p.reset();p.server_->closing=true;p.server_->closeDelivered=true;p.server_->serveResult=false;assert(tick()&&(events==std::vector<int>{1,4,3})&&!p.anniversaryPreviewReady_);
 p.reset();p.server_->closing=true;p.server_->closeDelivered=true;p.server_->serveResult=false;p.server_->services.previewQueued=true;assert(tick()&&(events==std::vector<int>{1,4,3})&&p.anniversaryPreviewReady_);
 p.reset();p.server_->closing=true;p.server_->closeDelivered=true;p.server_->serveResult=false;p.server_->services.previewQueued=true;p.server_->services.previewAvailable=false;assert(tick()&&(events==std::vector<int>{1,4,3})&&!p.anniversaryPreviewReady_);
 p.reset();p.cancel();assert(tick()&&(events==std::vector<int>{3}));
 p.reset();p.closeByUser();assert(tick(true)&&(events==std::vector<int>{3}));
 p.reset();p.server_->services.occupied=true;p.closeByUser();assert(tick()&&(events==std::vector<int>{3}));
 p.reset();p.server_->services.media=true;p.closeByUser();assert(tick()&&(events==std::vector<int>{3}));
 p.reset();p.server_->wifi.test=true;p.closeByUser();assert(tick()&&(events==std::vector<int>{3}));
 p.reset();p.server_->services.staged=true;p.closeByUser();assert(tick()&&(events==std::vector<int>{3}));
 p.reset();p.server_->services.staged=true;p.server_->services.previewQueued=true;p.server_->closeDelivered=true;p.server_->serveResult=false;assert(tick()&&(events==std::vector<int>{4,3})&&!p.anniversaryPreviewReady_);
 p.reset();p.server_->services.previewQueued=true;p.server_->serveResult=false;assert(tick()&&(events==std::vector<int>{3})&&!p.anniversaryPreviewReady_);
 p.reset();p.server_->services.previewQueued=true;t+=setupportal::kTimeoutMs;assert(tick()&&(events==std::vector<int>{2,3})&&!p.anniversaryPreviewReady_);
 p.reset();t+=setupportal::kTimeoutMs;p.server_->services.occupied=true;assert(tick()&&(events==std::vector<int>{3}));
 p.reset();p.session_.state=Step::Wait;p.closeByUser();assert(tick()&&(events==std::vector<int>{3}));
 p.reset();WiFi.mode_=WIFI_OFF;p.closeByUser();assert(tick()&&(events==std::vector<int>{3}));
}
""");exe=tmp_path/'close';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(unit),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)

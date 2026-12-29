"""Drive the firmware editor with deterministic radio and storage outcomes."""
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def test_candidate_lifetime(tmp_path):
    source = (ROOT / "include/PortalWifi.h").read_text()
    unit = tmp_path / "edit.cpp"
    unit.write_text(r'''
        #include "SetupEdit.h"
        #include <cassert>
        #include <cstdio>
        #include <string>
        uint32_t now = UINT32_MAX-200;
        uint32_t millis(){ return now; }
        void mbedtls_platform_zeroize(void* p,size_t n){ memset(p,0,n); }
        void esp_fill_random(void* p,size_t n){ memset(p,42,n); }
        enum { WIFI_STA=1, WIFI_AP=2, WIFI_AP_STA=3, WL_CONNECTED=4 };
        struct {
          int link=0;
          int starts=0;
          int current=WIFI_AP;
          int getMode(){ return current; }
          void disconnect(){ link=0; }
          bool mode(int m){ current=m; return true; }
          int status(){return link;}
          uint32_t localIP(){return link==WL_CONNECTED ? 42 : 0;}
          void begin(const char*,const char*){ ++starts; }
        } WiFi;
        constexpr int ESP_OK=0,WIFI_IF_AP=0,WIFI_MODE_AP=WIFI_AP,WIFI_AUTH_WPA2_PSK=3;
        struct wifi_config_t {struct {int authmode;char password[16];} ap;};
        wifi_config_t apConfig{{WIFI_AUTH_WPA2_PSK,"test-only"}};
        int esp_wifi_get_config(int,wifi_config_t* c){*c=apConfig;return ESP_OK;}
        int esp_wifi_stop(){return ESP_OK;} int esp_wifi_start(){return ESP_OK;}
        int esp_wifi_set_mode(int mode){WiFi.current=mode;return ESP_OK;}
        int esp_wifi_set_config(int,const wifi_config_t* c){apConfig=*c;return ESP_OK;}
        struct TimeService {
          wificonfig::Profiles list;
          bool fail=false;
          int writes=0;
          const wificonfig::Profiles& profiles() const { return list; }
          static bool associated(const wificonfig::Profile& p) {
            return WiFi.link==WL_CONNECTED && strcmp(p.password,"incorrect") &&
                   strcmp(p.ssid,"unavailable");
          }
          bool commitProfiles(const wificonfig::Profiles& p){
            ++writes;
            if(fail)return false;
            list=p;
            return true;
          }
        };
    ''' + source[source.index("class PortalWifi"):] + r'''
        int main(){
          TimeService clock;
          PortalWifi ui;
          ui.begin(-1);
          char add[]="op=add&ssid=one&mode=replace&password=original&hidden=0";
          ui.submit(clock,add);
          ui.tick(clock,now+101);
          assert(WiFi.starts==1 && !clock.writes);
          WiFi.link=WL_CONNECTED;
          ui.tick(clock,now+300);
          assert(clock.writes==1 && clock.list.count==1);
          for(auto body:{"op=edit&ssid=one&mode=replace&password=incorrect&hidden=0",
                         "op=add&ssid=unavailable&mode=open&password=&hidden=1"}){
            std::string form=body;
            ui.submit(clock,form.data());
            ui.tick(clock,now+150);
            ui.tick(clock,now+14999);
            ui.tick(clock,now+15000);
            assert(clock.writes==1 && clock.list.count==1);
            assert(!strcmp(clock.list.items[0].password,"original"));
          }
          clock.fail=true;
          char edit[]="op=edit&ssid=one&mode=replace&password=changed1&hidden=0";
          ui.submit(clock,edit);
          ui.tick(clock,now+101);
          WiFi.link=WL_CONNECTED;
          ui.tick(clock,now+200);
          assert(clock.writes==2 && !strcmp(clock.list.items[0].password,"original"));
          clock.fail=false;
          char another[]="op=add&ssid=%22%3Ctwo%3E&mode=replace&password=secondpw&hidden=1";
          ui.submit(clock,another);
          ui.tick(clock,now+120);
          assert(clock.writes==2); // previous success must not authenticate this edit
          WiFi.link=WL_CONNECTED;
          ui.tick(clock,now+350);
          ui.describe(clock);
          assert(clock.list.count==2 && clock.writes==3);
          assert(strstr(ui.json,"\\\"<two>") && !strstr(ui.json,"secondpw") &&
                 !strstr(ui.json,"original"));
          char del[]="op=delete&ssid=one&confirm=yes";
          ui.submit(clock,del);
          assert(clock.list.count==1 && clock.list.items[0].hidden);
          for(int event=0;event<3;++event){
            setupportal::Session s;
            s.request(now,false,false);
            s.state=setupportal::Step::Serve;
            PortalWifi pending;
            char candidate[]="op=add&ssid=cancel&mode=open&password=&hidden=0";
            pending.submit(clock,candidate);
            pending.tick(clock,now+110);
            assert(s.next(now+(event==0?600000:200),false,event==1,event==2)
                   ==setupportal::Step::Close);
          }
          assert(clock.writes==4 && clock.list.count==1);
          WiFi.current=WIFI_AP;ui.resetAttempts();const std::string token=ui.token;
          assert(ui.pauseMediaAp()&&ui.mediaApPaused()&&WiFi.current==WIFI_STA);
          assert(!ui.exhausted(clock,now)&&WiFi.current==WIFI_STA);
          WiFi.link=WL_CONNECTED; assert(!ui.exhausted(clock,now+1)&&ui.online());
          ui.releaseMediaStation();assert(!ui.mediaApPaused()&&WiFi.current==WIFI_AP&&token==ui.token);
          assert(apConfig.ap.authmode==WIFI_AUTH_WPA2_PSK&&!strcmp(apConfig.ap.password,"test-only"));
        }
    ''')
    binary = tmp_path / "edit"
    subprocess.run(["g++", "-std=c++17", "-I", str(ROOT / "include"),
                    str(unit), str(ROOT / "src/WifiConfig.cpp"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

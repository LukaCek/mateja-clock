"""Use the production station loop with simulated radio events and time."""
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def test_station_fallback_and_backoff(tmp_path):
    source = (ROOT / "src/TimeService.cpp").read_text()
    methods = source[source.index("void TimeService::begin"):source.index("void TimeService::setRadioOff")]
    constants = source[source.index("namespace {"):source.index("void TimeService::begin")]
    unit = tmp_path / "station.cpp"
    unit.write_text(r'''
        #include "TimeService.h"
        #include <cassert>
        #include <atomic>
        #include <sys/time.h>
        void (*ntpCallback)(struct timeval*) = nullptr;
        void sntp_set_time_sync_notification_cb(void (*cb)(struct timeval*)) {ntpCallback=cb;}
        #include <cstring>
        #include <string>
        #include <vector>
        enum { WIFI_SCAN_RUNNING=-1, ESP_OK=0, WL_CONNECTED=1, WIFI_STA=1,
               WIFI_AUTH_OPEN=0, WIFI_AUTH_WPA2_PSK=3 };
        struct wifi_ap_record_t { unsigned char ssid[33]; int authmode; };
        struct {
          std::vector<std::string> attempts;
          int link=0, ip=0, scans=0, found=0, stopped=0;
          void persistent(bool value){assert(!value);}
          void setAutoReconnect(bool value){assert(!value);}
          void mode(int mode){assert(mode==WIFI_STA);}
          void begin(const char* ssid,const char*){attempts.emplace_back(ssid);}
          int localIP(){return ip;}
          int status(){return link;}
          void disconnect(){link=ip=0;}
          int scanNetworks(bool async,bool,bool,int){assert(async); ++scans; return -1;}
          int scanComplete(){return found;}
          void scanDelete(){}
          std::string SSID(int i){return i?"strong":"weak";}
          int RSSI(int i){return i?-40:-81;}
        } WiFi;
        void esp_wifi_scan_stop(){++WiFi.stopped;}
        int esp_wifi_sta_get_ap_info(wifi_ap_record_t* info){
          strcpy((char*)info->ssid, WiFi.attempts.back().c_str()); return ESP_OK;
        }
        namespace storage {
          int writes=0;
          wificonfig::Profiles saved;
          bool loadWifi(wificonfig::Profiles& out){out=saved;return true;}
          bool saveWifi(const wificonfig::Profiles& in){++writes;saved=in;return true;}
        }
    ''' + constants + methods + r'''
        int main(){
          TimeService clock;
          clock.begin();
          assert(ntpCallback);
          assert(!ntpSynchronized.load());
          struct timeval invalid{0,0}; ntpCallback(&invalid);
          assert(!ntpSynchronized.load());
          struct timeval valid{1767225600,0}; ntpCallback(&valid);
          assert(ntpSynchronized.load());
          clock.updateStation(false);
          assert(WiFi.attempts.empty());
          for(auto name:{"weak","strong","preferred"}){
            wificonfig::Profile item;
            strcpy(item.ssid,name);
            assert(storage::saved.put(item,false));
          }
          clock.begin();
          nowMs=UINT32_MAX-2000;
          clock.updateStation(false);
          assert(WiFi.attempts.back()=="preferred");
          nowMs+=15000;
          clock.updateStation(false);
          assert(WiFi.scans==1);
          WiFi.found=2;
          clock.updateStation(false);
          assert(WiFi.attempts.back()=="strong");
          WiFi.link=WL_CONNECTED;
          clock.updateStation(false);
          assert(!storage::writes); // associated, no IP
          WiFi.ip=1;
          clock.updateStation(false);
          assert(storage::saved.preferred==1 && storage::writes==1);
          nowMs+=120000;
          clock.updateStation(false);
          assert(WiFi.scans==1 && WiFi.attempts.size()==2);
          WiFi.disconnect();
          clock.updateStation(false);
          assert(WiFi.attempts.back()=="strong");
          nowMs+=15000;
          clock.updateStation(false);
          clock.updateStation(true);
          assert(WiFi.stopped==1);
          WiFi.found=0;
          clock.updateStation(false);
          nowMs+=15000;
          clock.updateStation(false);
          clock.updateStation(false);
          size_t attempts=WiFi.attempts.size();
          nowMs+=59999;
          clock.updateStation(false);
          assert(WiFi.attempts.size()==attempts);
          ++nowMs;
          clock.updateStation(false);
          assert(WiFi.attempts.size()==attempts+1 && storage::writes==1);
          clock.suspendStation();
          nowMs+=100000;
          clock.updateStation(false);
          assert(WiFi.attempts.size()==attempts+1);
        }
    ''')
    binary = tmp_path / "station"
    subprocess.run(["g++", "-std=c++17", "-I", str(ROOT / "tests/store"),
                    "-I", str(ROOT / "include"), str(unit), str(ROOT / "src/WifiConfig.cpp"),
                    "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

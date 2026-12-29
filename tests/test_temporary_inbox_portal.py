"""Actual local maintenance handler and authenticated route, synthetic messages."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_temporary_inbox_route(tmp_path):
    src=(ROOT/'src/PortalServices.cpp').read_text()
    number=src[src.index('bool number('):src.index('bool sdMounted;')]
    method=src[src.index('const char* PortalServices::inboxMaintenance('):src.index('bool PortalServices::anniversaryPreviewAvailable()')]
    unit=tmp_path/'inbox.cpp'
    unit.write_text(r'''
#include <ArduinoJson.h>
#include <cassert>
#include <string>
#include <cstring>
#include "SetupEdit.h"
#include "PortalServices.h"
#include "MessageLogic.h"
struct MessageService{
 struct Summary{char id[32];uint32_t channel;int64_t time;char sender[48],preview[64];};
 Summary rows[3]={{"same",17,1798549000,"Fixture","<synthetic>"},{"same",18,1798548000,"Other","Text"},{"last",4294967295U,1798547000,"Third","Text"}};
 bool ready=true;unsigned calls=0,n=3;
 bool maintenanceReady(){return ready;} unsigned count(){return n;} const Summary& at(unsigned i){return rows[i];}
 bool deleteExact(const char* id,uint32_t channel){++calls;for(unsigned i=0;i<n;++i)if(rows[i].channel==channel&&!strcmp(rows[i].id,id)){for(unsigned j=i;j+1<n;++j)rows[j]=rows[j+1];--n;return true;}return false;}
} store,*temporaryInboxStore=&store;
struct NtfyClient{bool park=true,quiet=true,ack=false;bool parked(){return park;}bool quiescent(){return quiet;}bool ackBusy(){return ack;}} client,*notificationsClient=&client;
bool safe=true;bool PortalServices::soundDeleteAvailable()const{return safe;}PortalServices::~PortalServices(){}
'''+number+method+r'''
int main(){
 PortalServices s;auto run=[&](const char* input){char body[512];strcpy(body,input);return std::string(s.inboxMaintenance(body));};
 auto list=run("op=list&page=0");assert(list.find("<synthetic>")!=std::string::npos&&list.find("\"more\":true")!=std::string::npos&&list.find("last")==std::string::npos);
 assert(run("op=list&page=1").find("4294967295")!=std::string::npos);
 const char* selected="op=delete&id=same&channel=17&confirm=yes";
 assert(run("op=delete&id=same&channel=4294967313&confirm=yes")=="{\"ok\":false}"&&store.calls==0);
 assert(run("op=delete&id=same&channel=17&confirm=no")=="{\"ok\":false}"&&run("op=delete&id=same&channel=17&confirm=yes&id=last")=="{\"ok\":false}"&&store.calls==0);
 safe=false;assert(run(selected)=="{\"ok\":false}");safe=true;client.park=false;assert(run(selected)=="{\"ok\":false}");client.park=true;client.quiet=false;assert(run(selected)=="{\"ok\":false}");client.quiet=true;client.ack=true;assert(run(selected)=="{\"ok\":false}");client.ack=false;assert(store.calls==0);
 assert(run(selected)=="{\"ok\":true}"&&store.n==2&&store.rows[0].channel==18);assert(run(selected)=="{\"ok\":false}"&&store.n==2);
 auto parse=[](const char* token,const char* origin,const char* host){std::string b="op=list&page=0",h="POST /inbox-maintenance HTTP/1.1\r\nHost: "+std::string(host)+"\r\nOrigin: "+origin+"\r\nX-Session: "+token+"\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: "+std::to_string(b.size())+"\r\n\r\n"+b;return setupportal::route(&h[0],"session");};
 using setupportal::Route;assert(parse("session","http://192.168.4.1","192.168.4.1")==Route::InboxMaintenance);assert(parse("wrong","http://192.168.4.1","192.168.4.1")==Route::Reject);assert(parse("session","http://wrong","192.168.4.1")==Route::Reject);assert(parse("session","http://192.168.4.1","wrong")==Route::Reject);
}
''')
    exe=tmp_path/'inbox'
    json=ROOT/'.pio/libdeps/cyd_tiny_wav_development/ArduinoJson/src'
    subprocess.run(['g++','-std=c++17','-I',str(json),'-I',str(ROOT/'include'),str(unit),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

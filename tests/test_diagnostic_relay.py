from pathlib import Path
import subprocess,re
ROOT=Path(__file__).resolve().parents[1]

def test_approved_line_transport_and_legacy_rtc_priority(tmp_path):
    p=tmp_path/'relay.cpp';p.write_text(r'''
#include "DiagnosticLog.h"
#include "RtcLinkCore.h"
#include "RtcConsole.h"
#include <cassert>
#include <string>
#include <cstring>
using namespace rtclink;
static Frame parse(const uint8_t* b,uint8_t n){FrameParser p;ParseStatus s=ParseStatus::kIncomplete;for(unsigned i=0;i<n;++i)s=p.push(b[i]);assert(s==ParseStatus::kFrame);return p.frame();}
static void input(RtcLinkCore& core,const uint8_t* b,uint8_t n,uint32_t t){for(unsigned i=0;i<n;++i)core.pushByte(b[i],t);}
int main(){
 uint8_t buf[kMaxFrame];uint32_t seq=0;rtcdiag::Console console;diaglog::Queue q;assert(!q.enabled()&&!q.push("[BOOT] x\n",9));assert(console.tick(0,true,true)==0);console.start(100);assert(console.tick(100,true,false)==0&&console.tick(100,true,true)==1&&console.tick(101,true,true)==0);
 // Strict new subscription: normal heartbeat unaffected, old peer gets an
 // unknown additive frame (same version and length, no type collision).
 RtcLinkCore core;auto n=encodePong(buf,sizeof(buf));input(core,buf,n,100);assert(core.connected(100));n=rtcdiag::subscription(true,buf,sizeof(buf));input(core,buf,n,101);assert(core.diagnosticActive(101)&&core.lastSeenMs()==100);assert(core.diagnosticActive(11999));core.onTick(3100);assert(core.hasOutFrame()&&parse(core.outData(),core.outLength()).type==Type::kRequestStatus);core.clearOutFrame();core.onTick(3101);assert(core.hasOutFrame()&&parse(core.outData(),core.outLength()).type==Type::kPing);core.clearOutFrame();
 n=encodeSnoozePressed(buf,sizeof(buf));input(core,buf,n,3102);assert(core.consumeSnoozePressed()==1);n=encodeVolumeChanged(45,buf,sizeof(buf));input(core,buf,n,3103);assert(core.volumePercent()==45);BatteryStatus battery;battery.valid=true;battery.cellMv=3800;n=encodeBatteryStatus(battery,buf,sizeof(buf));input(core,buf,n,3104);assert(core.batteryKnown(3104)&&core.batteryMv()==3800);
 n=rtcdiag::subscription(false,buf,sizeof(buf));input(core,buf,n,3105);assert(!core.diagnosticActive(3105)&&core.lastSeenMs()==3104);n=rtcdiag::subscription(true,buf,sizeof(buf));input(core,buf,n,3106);assert(core.diagnosticActive(3106));uint8_t invalid=2;n=encodeFrame(Type::kDiagSubscribe,&invalid,1,buf,sizeof(buf));input(core,buf,n,3107);assert(core.lastSeenMs()==3104&&core.diagnosticActive(3107));
 assert(q.enable());std::string line="[PORTAL_MEDIA] TLS before heap=101234 largest=49140 internal8=62040 largest8=49140 stack=5824 priority=0\n";assert(q.push(line.data(),line.size()));assert(!q.push("[SETUP_CREDENTIALS] password=secret\n",35));assert(!q.push("[BOOT] escape\x1b\n",15));const char disguised[]="[BOOT] ToKeN=secret\n";assert(!q.push(disguised,sizeof(disguised)-1));
 // Exact multi-chunk reconstruction including newline. No partial output.
 unsigned chunks=0;while((n=q.next(buf,sizeof(buf),seq))){++chunks;assert(console.receive(parse(buf,n),200+chunks));if(n==kMaxFrame)assert(!console.line());}assert(chunks>2&&console.supported()&&console.length()==line.size()&&!memcmp(console.line(),line.data(),line.size()));console.consumed(true);assert(!console.line());
 // Four queued rows overflow deterministically, no old data overwrite.
 const char a[]="[BOOT] a\n",b[]="[BOOT] b\n",c[]="[BOOT] c\n",d[]="[BOOT] d\n";assert(q.push(a,sizeof(a)-1)&&q.push(b,sizeof(b)-1)&&q.push(c,sizeof(c)-1)&&!q.push(d,sizeof(d)-1));assert(q.drops()>=3);n=q.next(buf,sizeof(buf),seq);assert(console.receive(parse(buf,n),220)&&!memcmp(console.line(),a,sizeof(a)-1));console.consumed(false);assert(console.dropped()==1);n=q.next(buf,sizeof(buf),seq);assert(console.receive(parse(buf,n),221)&&!memcmp(console.line(),b,sizeof(b)-1));console.consumed(true);
 // Incomplete/duplicate/out-of-order and CRC-damaged frames cannot print.
 q.disable();assert(!q.next(buf,sizeof(buf),seq)&&q.enable()&&q.push(line.data(),line.size()));n=q.next(buf,sizeof(buf),seq);auto first=parse(buf,n);assert(console.receive(first,240));n=q.next(buf,sizeof(buf),seq); // skip this chunk
 n=q.next(buf,sizeof(buf),seq);assert(!console.receive(parse(buf,n),241)&&!console.line());q.disable();assert(q.enable()&&q.push(a,sizeof(a)-1));n=q.next(buf,sizeof(buf),seq);buf[n-1]^=1;FrameParser bad;ParseStatus result=ParseStatus::kIncomplete;for(unsigned i=0;i<n;++i)result=bad.push(buf[i]);assert(result==ParseStatus::kCrcError);
 // A valid diagnostic frame from wrong direction never refreshes RTC heartbeat.
 q.disable();assert(q.enable()&&q.push(a,sizeof(a)-1));n=q.next(buf,sizeof(buf),seq);input(core,buf,n,9000);assert(core.lastSeenMs()==3104);core.onTick(15104);assert(!core.connected(15104)&&!core.diagnosticActive(15104));
 // Old peer: explicit probe cap, no traffic before opt-in and stop on USB unplug.
 rtcdiag::Console old;old.start(0);for(unsigned i=0;i<rtcdiag::kProbeLimit;++i)assert(old.tick(i*rtcdiag::kRenewMs,true,true)==1);assert(old.tick(rtcdiag::kProbeLimit*rtcdiag::kRenewMs,true,true)==0&&!old.active());console.stop();assert(console.tick(500,true,true)==2&&!console.active());console.start(600);assert(console.tick(600,false,true)==0&&!console.active());
 // Existing USB RTC parser stays exact, no proxy of arbitrary commands.
 rtcconsole::Parser p;auto feed=[&](const char* l){rtcconsole::Command r={rtcconsole::Action::None,0};for(;*l;++l)r=p.push(*l);return r;};assert(feed("!cydlog on\n").action==rtcconsole::Action::CydLogOn);assert(feed("!cydlog off\n").action==rtcconsole::Action::CydLogOff);assert(feed("!cydlog status\n").action==rtcconsole::Action::CydLogStatus);assert(feed("!cydlog on rtc set 123\n").action==rtcconsole::Action::Invalid);assert(feed("!rtc\n").action==rtcconsole::Action::Read);assert(feed("!rtc set 1789482605\n").action==rtcconsole::Action::Set);
}
''')
    exe=tmp_path/'relay'
    subprocess.run(['g++','-std=c++17','-I'+str(ROOT/'include'),'-I'+str(ROOT/'src/rtclink'),'-I'+str(ROOT/'firmware/c3/src'),str(ROOT/'src/rtclink/RtclinkProtocol.cpp'),str(ROOT/'src/RtcLinkCore.cpp'),str(ROOT/'firmware/c3/src/RtcPolicy.cpp'),str(p),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

def test_no_raw_serial_or_secret_mirror_and_priority():
    src=(ROOT/'src/RtcLinkService.cpp').read_text();c3=(ROOT/'firmware/c3/src/main.cpp').read_text()
    assert src.index('if (normal) {link_->write(core_.outData()')<src.index('q.next(data,sizeof(data),sequence)')
    assert 'link_->availableForWrite()<2*rtclink::kMaxFrame' in src and 'Serial0.availableForWrite()>=2*rtclink::kMaxFrame' in c3
    assert c3.index('updatePot();\n  pumpDiagnostic();')>0 and 'Serial.setTxTimeoutMs(1)' in c3
    for p in (ROOT/'src').glob('*.cpp'):
        text=p.read_text()
        for match in re.finditer(r'DIAG_(?:PRINTF|PRINTLN)\(\s*([^\n]*?)\n',text):
            line=match[1].lower()
            assert all(x not in line for x in ('password','credential','api-key','token=','sender=','id=%.','path=%s','host=%s','ssid=')), (p,line)
    assert 'Serial.printf("[SETUP_CREDENTIALS]' in (ROOT/'src/SetupPortal.cpp').read_text()


def test_old_protocol_parser_ignores_additive_frame(tmp_path):
    for name in ('RtclinkProtocol.h','RtclinkProtocol.cpp'):
        (tmp_path/name).write_bytes((ROOT/'tests/fixtures/rtclink_139'/name).read_bytes())
    (tmp_path/'old.cpp').write_text(r'''
#include "RtclinkProtocol.h"
#include <cassert>
using namespace rtclink;
int main(){FrameParser p;uint8_t b[kMaxFrame],payload[40]={1};auto feed=[&](uint8_t n){ParseStatus s=ParseStatus::kIncomplete;for(unsigned i=0;i<n;++i)s=p.push(b[i]);return s;};
assert(feed(encodeFrame(static_cast<Type>(0x1A),payload,1,b,sizeof(b)))==ParseStatus::kUnknownType);
assert(feed(encodeFrame(static_cast<Type>(0x1B),payload,40,b,sizeof(b)))==ParseStatus::kUnknownType);
assert(feed(encodePing(b,sizeof(b)))==ParseStatus::kFrame&&p.frame().type==Type::kPing);assert(feed(encodeSnoozePressed(b,sizeof(b)))==ParseStatus::kFrame);}
''')
    exe=tmp_path/'old';subprocess.run(['g++','-std=c++17',str(tmp_path/'old.cpp'),str(tmp_path/'RtclinkProtocol.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)


def test_actual_tee_retains_original_usb_output_and_mirrors_exact_line(tmp_path):
    (tmp_path/'Arduino.h').write_text(r'''
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <cstdarg>
inline struct MockSerial{std::string output;void printf(const char* fmt,...){char b[512];va_list a;va_start(a,fmt);int n=vsnprintf(b,sizeof(b),fmt,a);va_end(a);if(n>0)output.append(b,size_t(n));}void println(const char* line){output+=line;output+="\r\n";}}Serial;
''')
    (tmp_path/'tee.cpp').write_text(r'''
#include "DiagnosticLog.h"
#include <cassert>
int main(){using namespace rtclink;auto& q=diaglog::queue();unsigned x=0;
 DIAG_PRINTF("[BOOT] n=%u\n",++x);assert(x==1&&Serial.output=="[BOOT] n=1\n"&&!q.enabled());
 assert(q.enable());Serial.output.clear();DIAG_PRINTF("[PORTAL_MEDIA] TLS before heap=%u stack=%u\n",++x,5824u);assert(x==2);auto exact=Serial.output;
 rtcdiag::Console c;c.start(0);uint8_t b[kMaxFrame];uint32_t seq=0;while(auto n=q.next(b,sizeof(b),seq)){FrameParser p;ParseStatus s=ParseStatus::kIncomplete;for(unsigned i=0;i<n;++i)s=p.push(b[i]);assert(s==ParseStatus::kFrame);assert(c.receive(p.frame(),1));}
 assert(c.length()==exact.size()&&!memcmp(c.line(),exact.data(),exact.size()));c.consumed(true);
 Serial.output.clear();DIAG_PRINTLN("[ALARM] test fixture only");assert(Serial.output=="[ALARM] test fixture only\r\n");
 while(auto n=q.next(b,sizeof(b),seq)){FrameParser p;for(unsigned i=0;i<n;++i)p.push(b[i]);assert(c.receive(p.frame(),2));}assert(c.length()==Serial.output.size()&&!memcmp(c.line(),Serial.output.data(),Serial.output.size()));c.consumed(true);
 Serial.output.clear();DIAG_PRINTF("[BOOT] password=%s\n","synthetic-secret");assert(Serial.output=="[BOOT] password=synthetic-secret\n"&&!q.next(b,sizeof(b),seq)&&q.drops()==1);
 q.disable();Serial.output.clear();DIAG_PRINTLN("[DISPLAY] blanked");assert(Serial.output=="[DISPLAY] blanked\r\n"&&!q.next(b,sizeof(b),seq));}
''')
    exe=tmp_path/'tee';subprocess.run(['g++','-std=c++17','-DARDUINO','-I'+str(tmp_path),'-I'+str(ROOT/'include'),str(ROOT/'src/DiagnosticLog.cpp'),str(ROOT/'src/rtclink/RtclinkProtocol.cpp'),str(tmp_path/'tee.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)

"""Exercise the firmware socket pump on loopback, without Wi-Fi or device data."""
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def test_setup_socket_lifetime(tmp_path):
    source = (ROOT / "src/SetupPortal.cpp").read_text()
    responses = source[source.index("constexpr char headers"):source.index("void memory(")]
    server = source[source.index("void drop("):source.index("void SetupPortal::menu(")]
    # Let the kernel select unprivileged ports. The client discovers them
    # with getsockname; all protocol, bounds and cleanup code is production.
    server = server.replace("htons(port)", "htons(0)")
    unit = tmp_path / "server.cpp"
    unit.write_text(r'''
        #include <algorithm>
        #include <cassert>
        #include <cerrno>
        #include <cstdio>
        #include <string>
        #include <fcntl.h>
        #include <netinet/in.h>
        #include <sys/socket.h>
        #include <unistd.h>
        #include "SetupPolicy.h"
        #include "PortalPage.h"
        struct SdArbiter{struct Guard{Guard(unsigned){}explicit operator bool(){return true;}};};
        std::string syntheticThumb(3072,'x'),syntheticWav=std::string(4096,'w');unsigned thumbReads=0,wavReads=0;
        struct File{bool valid=false,wav=false;size_t off=0;explicit operator bool(){return valid;}const std::string& data(){return wav?syntheticWav:syntheticThumb;}size_t size(){return data().size();}size_t read(uint8_t* d,size_t n){assert(n<=1024);++(wav?wavReads:thumbReads);n=std::min(n,data().size()-off);memcpy(d,data().data()+off,n);off+=n;return n;}bool seek(size_t target){off=target;return target<=data().size();}void close(){valid=false;}};
        constexpr int FILE_READ=0;struct SDT{File open(const char* p,int){assert(!strcmp(p,"/mock/frame.jpg")||!strcmp(p,"/mock/audio.wav"));File f;f.valid=true;f.wav=!strcmp(p,"/mock/audio.wav");return f;}}SD;
        uint32_t fakeMillis=0,finishAt=0;uint32_t millis(){return fakeMillis;}
        struct TimeService {} clockService;
        struct PortalWifi {
          char token[33]{}, json[1024]{"{}"};
          bool paused=false; bool mediaApPaused(){return paused;} bool pauseMediaAp(){paused=true;return true;}
          void begin(int) {}
          void tick(TimeService&, uint32_t) {}
          bool testing() const { return false; }
          void submit(TimeService&, char*) {}
          void describe(TimeService&) {}
        };
        struct PortalServices {
          static void prepareLocal(){}
          static void requestUploadBatch(bool=false){}
          bool staged = false, needPause=false, active=false, finishNow=false;
          std::string media;bool done=false,aborted=false;
          bool mediaStart(size_t n){return n==8;}
          bool mediaWrite(const uint8_t* d,size_t n){media.append(reinterpret_cast<const char*>(d),n);return true;}
          void mediaAbort(){aborted=true;}
          void mediaFinish(PortalWifi&){done=true;if(finishAt)fakeMillis=finishAt;}
          bool otaStaged() const { return staged; }
          bool busy() const { return false; }
          bool mediaActive() const { return active; }
          bool mediaNeedsStationOnly(uint32_t) const { return needPause; }
          const char* describeProgress(PortalWifi&,unsigned,bool,bool){return "{}";}
          const char* gallery(char*){return "{\"rows\":[]}";}
          const char* inboxMaintenance(char* body){return !strcmp(body,"op=list&page=0")?"{\"ok\":true}":"{\"ok\":false}";}
          const char* deletePhoto(char* body){return !strcmp(body,"id=synthetic&confirm=yes")?"{\"ok\":true}":"{\"ok\":false}";}
          bool thumbnail(char* body,char* path,size_t size){if(strcmp(body,"id=synthetic"))return false;snprintf(path,size,"/mock/frame.jpg");return true;}
          bool previewAllowed=true;bool soundPreviewAvailable()const{return previewAllowed;}
          bool soundPreviewPath(char* body,char* path,size_t size){if(!previewAllowed||strcmp(body,"id=default&version="))return false;snprintf(path,size,"/mock/audio.wav");return true;}
          void submit(PortalWifi&, char*) {}
          void tick(PortalWifi& w, TimeService&, uint32_t) {if(w.paused&&finishNow){active=needPause=w.paused=false;}}
          const char* describe(PortalWifi&) { return "{}"; }
        };
        struct ifreq { char ifr_name[16]; };
        int* esp_netif_get_handle_from_ifkey(const char*) { static int ap; return &ap; }
        int esp_netif_get_netif_impl_name(int*, char*) { return 0; }
        #define ESP_OK 0
        #define MATEJA_CLOCK_VERSION "test"
        struct SetupPortal { struct Server; };
        void mbedtls_platform_zeroize(void* p, size_t n) { memset(p, 0, n); }
        void memory(const char*) {}
        // Force short writes and backpressure even on an empty loopback socket.
        int writes = 0;
        bool failSend = false, codecTesting = false;size_t codecMaxWrite=0;
        ssize_t limitedSend(int fd, const void* data, size_t size, int flags) {
          if(codecTesting)codecMaxWrite=std::max(codecMaxWrite,size);
          if (failSend) { errno = EPIPE; return -1; }
          if (++writes % 3 == 0) { errno = EAGAIN; return -1; }
          return send(fd, data, std::min<size_t>(size, 233), flags);
        }
        #define send limitedSend
        namespace {
        using setupportal::Route;
        constexpr uint32_t apAddress = INADDR_LOOPBACK;
    ''' + responses + server + r'''
        #undef send
        int dial(int fd, int type) {
          sockaddr_in addr{};
          socklen_t len = sizeof(addr);
          assert(getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
          int client = socket(AF_INET, type, 0);
          assert(client >= 0);
          assert(connect(client, reinterpret_cast<sockaddr*>(&addr), len) == 0);
          return client;
        }
        int main() {
          syntheticWav.replace(0,4,"RIFF");syntheticWav.replace(8,4,"WAVE");
          int listener, dns, accepted;
          {
            SetupPortal::Server s;
            assert(s.begin(80,-1));
            listener = s.listener;
            dns = s.dns;
            int udp = dial(dns, SOCK_DGRAM);
            unsigned char q[] = {0,1,1,0,0,1,0,0,0,0,0,0,1,'a',0,0,1,0,1};
            assert(send(udp, q, sizeof(q), 0) == sizeof(q));
            assert(s.serve(0, clockService));
            unsigned char reply[64];
            assert(recv(udp, reply, sizeof(reply), 0) == sizeof(q)+16);
            assert(!memcmp(reply+sizeof(q)+12, "\xc0\xa8\x04\x01", 4));
            close(udp);

            strcpy(s.wifi.token,"fake");
            int mediaPeer=dial(listener,SOCK_STREAM);assert(s.serve(1,clockService));
            const char head[]="POST /media HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: http://192.168.4.1\r\nX-Session: fake\r\nContent-Type: application/octet-stream\r\nContent-Length: 8\r\n\r\n";
            assert(send(mediaPeer,head,sizeof(head)-1,0)==sizeof(head)-1);
            assert(s.serve(2,clockService));
            const char part[]={1,0,2,3,4,0,5,6};
            assert(send(mediaPeer,part,3,0)==3);assert(s.serve(3,clockService));
            assert(send(mediaPeer,part+3,5,0)==5);assert(s.serve(4,clockService));
            assert(s.services.done&&s.services.media==std::string(part,8));
            for(int i=0;i<30&&s.client>=0;i++)assert(s.serve(5,clockService));
            close(mediaPeer);
            size_t bytes=0;
            auto parse=[&](std::string h,const char* token="fake"){
              return setupportal::route(&h[0],token,&bytes);
            };
            assert(parse(head)==Route::Media&&bytes==8);
            assert(parse(head,"wrong")==Route::Reject);
            std::string wrongOrigin=head;wrongOrigin.replace(wrongOrigin.find("Origin: http://192.168.4.1"),strlen("Origin: http://192.168.4.1"),"Origin: http://example.invalid");
            assert(parse(wrongOrigin)==Route::Reject);
            auto tooBig=std::string(head);tooBig.replace(tooBig.find("Content-Length: 8"),strlen("Content-Length: 8"),"Content-Length: 12582913");
            assert(parse(tooBig)==Route::Reject);
            auto wrongType=std::string(head);wrongType.replace(wrongType.find("application/octet-stream"),strlen("application/octet-stream"),"text/plain");
            assert(parse(wrongType)==Route::Reject);
            auto chunked=std::string(head);chunked.insert(chunked.size()-2,"Transfer-Encoding: chunked\r\n");
            assert(parse(chunked)==Route::Reject);
            auto repeated=std::string(head);repeated.insert(repeated.size()-2,"Content-Length: 8\r\n");
            assert(parse(repeated)==Route::Reject);
            s.services.done=false;s.services.aborted=false;s.services.media.clear();
            mediaPeer=dial(listener,SOCK_STREAM);assert(s.serve(6,clockService));
            assert(send(mediaPeer,head,sizeof(head)-1,0)==sizeof(head)-1);assert(s.serve(7,clockService));
            assert(send(mediaPeer,part,3,0)==3);assert(s.serve(8,clockService));
            close(mediaPeer);assert(s.serve(9,clockService));assert(s.services.aborted&&!s.services.done);
            s.services.done=false;s.services.aborted=false;s.services.media.clear();
            mediaPeer=dial(listener,SOCK_STREAM);assert(s.serve(6,clockService));
            assert(send(mediaPeer,head,sizeof(head)-1,0)==sizeof(head)-1);assert(s.serve(7,clockService));
            assert(s.serve(10007,clockService));assert(s.services.aborted&&!s.services.done);close(mediaPeer);
            int peer = dial(listener, SOCK_STREAM);
            assert(s.serve(10, clockService));
            assert(send(peer, "GET ", 4, 0) == 4);
            assert(s.serve(20, clockService));
            assert(s.serve(3009, clockService));
            assert(s.client >= 0);
            assert(s.serve(3010, clockService));
            char buf[40960]{};
            assert(recv(peer, buf, sizeof(buf), 0) == 0);
            close(peer);

            peer = dial(listener, SOCK_STREAM);
            assert(s.serve(3100, clockService));
            const char req[] = "GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n";
            assert(send(peer, req, sizeof(req)-1, 0) == sizeof(req)-1);
            for (int i=0; i<320; ++i) assert(s.serve(3110+i, clockService));
            const auto received = recv(peer, buf, sizeof(buf)-1, MSG_WAITALL);
            assert(received > 0 && writes > 3 && strstr(buf,"200 OK"));
            const char* body = strstr(buf, "\r\n\r\n");
            assert(body && std::string(body + 4) == std::string(page) + "80" + footer);
            close(peer);

            for (const char* path : {"/app.js", "/wifi", "/setup/credentials"}) {
              peer = dial(listener, SOCK_STREAM);
              const std::string get = std::string("GET ") + path +
                  " HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n";
              assert(send(peer, get.data(), get.size(), 0) == ssize_t(get.size()));
              // Short writes of 233 bytes and EAGAIN every third write must
              // allow the complete growing script to drain before blocking recv.
              for (int i=0; i<600 && (i==0||s.client>=0); ++i) assert(s.serve(3400+i, clockService));
              assert(s.client<0);
              char reply[65536]{};
              assert(recv(peer, reply, sizeof(reply)-1, MSG_WAITALL) > 0);
              const char* payload = strstr(reply, "\r\n\r\n");
              assert(payload);
              if (!strcmp(path, "/app.js")) assert(!strcmp(payload+4, portalScript));
              else if (!strcmp(path, "/wifi")) assert(!strcmp(payload+4, "{}"));
              else assert(strstr(reply, "400 Bad Request") && !payload[4]);
              close(peer);
            }

            // Idle browser preconnects must yield to the queued real request.
            int idle = dial(listener, SOCK_STREAM);
            assert(s.serve(4000, clockService));
            peer = dial(listener, SOCK_STREAM);
            assert(send(peer, req, sizeof(req)-1, 0) == sizeof(req)-1);
            assert(s.serve(4499, clockService) && s.client >= 0);
            assert(s.serve(4500, clockService));
            assert(recv(idle, buf, sizeof(buf), 0) == 0);
            close(idle);
            for (int i=0; i<320; ++i) assert(s.serve(4501+i, clockService));
            assert(recv(peer, buf, sizeof(buf), MSG_WAITALL) == received);
            close(peer);

            peer = dial(listener, SOCK_STREAM);
            assert(s.serve(5000, clockService));
            accepted = s.client;
            close(peer);
          }
          { SetupPortal::Server s; assert(s.begin(80,-1)); strcpy(s.wifi.token,"fake");
            s.services.active=s.services.needPause=true;
            assert(s.serve(100,clockService)&&s.wifi.paused&&s.listener<0&&s.dns<0);
            assert(s.serve(200,clockService)&&s.wifi.paused);
            s.services.finishNow=true;
            assert(s.serve(300,clockService)&&!s.wifi.paused&&s.listener>=0&&s.dns>=0&&!strcmp(s.wifi.token,"fake"));
            int peer=dial(s.listener,SOCK_STREAM);assert(peer>=0);close(peer);
          }
          { SetupPortal::Server s;assert(s.begin(80,-1));strcpy(s.wifi.token,"fake");
            int p=dial(s.listener,SOCK_STREAM);assert(s.serve(10,clockService));
            const char req[]="POST /media HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: http://192.168.4.1\r\nX-Session: fake\r\nContent-Type: application/octet-stream\r\nContent-Length: 8\r\n\r\n12345678";
            assert(send(p,req,sizeof(req)-1,0)==sizeof(req)-1);finishAt=5010;assert(s.serve(11,clockService)&&s.services.done);
            for(int i=0;i<30&&s.client>=0;i++)assert(s.serve(5011+i,clockService));char reply[1024]{};assert(recv(p,reply,sizeof(reply)-1,MSG_WAITALL)>0&&strstr(reply,"200 OK"));close(p);finishAt=fakeMillis=0;
          }
          { SetupPortal::Server s;assert(s.begin(80,-1));strcpy(s.wifi.token,"fake");
            auto request=[&](const std::string& path,const std::string& token,const std::string& body){int p=dial(s.listener,SOCK_STREAM);assert(s.serve(10,clockService));std::string req="POST "+path+" HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: http://192.168.4.1\r\nX-Session: "+token+"\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;assert(send(p,req.data(),req.size(),0)==ssize_t(req.size()));for(int i=0;i<100&&s.client>=0;i++)assert(s.serve(11+i,clockService));char reply[8192]{};auto n=recv(p,reply,sizeof(reply)-1,MSG_WAITALL);assert(n>0);close(p);return std::string(reply,n);};
            assert(request("/gallery","wrong","page=0").find("400 Bad Request")!=std::string::npos);
            assert(request("/gallery","fake","page=0").find("rows")!=std::string::npos);
            assert(request("/delete-photo","wrong","id=synthetic&confirm=yes").find("400 Bad Request")!=std::string::npos);
            assert(request("/delete-photo","fake","id=synthetic&confirm=no").find("false")!=std::string::npos);
            assert(request("/delete-photo","fake","id=synthetic&confirm=yes").find("true")!=std::string::npos);
            assert(request("/thumb","fake","id=../private").find("400 Bad Request")!=std::string::npos);
            auto image=request("/thumb","fake","id=synthetic");assert(image.find("Content-Type: image/jpeg")!=std::string::npos&&image.substr(image.find("\r\n\r\n")+4)==syntheticThumb&&thumbReads==3);
            assert(request("/sound-preview","wrong","id=default&version=").find("400 Bad Request")!=std::string::npos);
            assert(request("/sound-preview","fake","id=../private&version=").find("400 Bad Request")!=std::string::npos);
            auto wav=request("/sound-preview","fake","id=default&version=");assert(wav.find("Content-Type: audio/wav")!=std::string::npos&&wav.find("Content-Length: 4096")!=std::string::npos&&wav.substr(wav.find("\r\n\r\n")+4)==syntheticWav&&wavReads==5);
            s.services.previewAllowed=false;assert(request("/sound-preview","fake","id=default&version=").find("400 Bad Request")!=std::string::npos);
            s.services.previewAllowed=true;int p=dial(s.listener,SOCK_STREAM);assert(s.serve(10,clockService));std::string req="POST /sound-preview HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: http://192.168.4.1\r\nX-Session: fake\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: 19\r\n\r\nid=default&version=";assert(send(p,req.data(),req.size(),0)==ssize_t(req.size()));assert(s.serve(11,clockService)&&s.thumbnailWav);s.services.previewAllowed=false;assert(s.serve(12,clockService)&&s.client<0&&!s.thumbnailFile);close(p);

          }
          // Real read-only embedded gzip asset, binary-safe through the
          // production nonblocking socket pump under short writes/EAGAIN.
          { SetupPortal::Server s;assert(s.begin(80,-1));setupportal::Session session;session.request(0,false,false);session.state=setupportal::Step::Serve;
            const int p=dial(s.listener,SOCK_STREAM);assert(s.serve(1,clockService,&session));const char req[]="GET /amr-codec.js HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n";
            assert(send(p,req,sizeof(req)-1,0)==sizeof(req)-1);codecTesting=true;codecMaxWrite=0;std::string reply;char block[2048];
            for(unsigned i=2;i<3000&&s.client>=0;i++){fakeMillis=i;assert(s.serve(i,clockService,&session));for(;;){ssize_t n=recv(p,block,sizeof(block),MSG_DONTWAIT);if(n<=0)break;reply.append(block,n);}}
            codecTesting=false;assert(s.client<0&&codecMaxWrite<=1024);for(;;){ssize_t n=recv(p,block,sizeof(block),0);assert(n>=0);if(!n)break;reply.append(block,n);}close(p);fakeMillis=0;
            const size_t body=reply.find("\r\n\r\n");assert(body!=std::string::npos&&reply.find("Content-Encoding: gzip")!=std::string::npos&&reply.find("Content-Length: 106449")!=std::string::npos);
            const size_t assetSize=size_t(reinterpret_cast<uintptr_t>(amrCodecEnd)-reinterpret_cast<uintptr_t>(amrCodecStart));assert(assetSize==106449&&reply.size()-body-4==assetSize&&!memcmp(reply.data()+body+4,amrCodecStart,assetSize));
            const int expired=dial(s.listener,SOCK_STREAM);assert(s.serve(600001,clockService,&session));assert(send(expired,req,sizeof(req)-1,0)==sizeof(req)-1);for(unsigned i=600002;i<600050&&s.client>=0;i++)assert(s.serve(i,clockService,&session));char rejected[1024]{};assert(recv(expired,rejected,sizeof(rejected)-1,MSG_WAITALL)>0&&strstr(rejected,"400 Bad Request"));close(expired);
          }
          // A staged OTA intent may only be handed off after the entire
          // explicit close response has been sent, not on accept or error.
          for (int scenario : {0,1,2}) {
            const bool fail = scenario == 1;
            SetupPortal::Server s;
            assert(s.begin(80,-1));
            s.services.staged = true;
            const int peer = dial(s.listener, SOCK_STREAM);
            const char req[] = "POST /close HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                               "Origin: http://192.168.4.1\r\nContent-Length: 0\r\n\r\n";
            assert(send(peer, req, sizeof(req)-1, 0) == sizeof(req)-1);
            assert(s.serve(0,clockService));
            assert(s.serve(1,clockService) && s.closing && !s.closeDelivered);
            failSend = fail;
            bool serving = true;
            for (int i=2;i<100 && serving;++i) serving=s.serve(i,clockService);
            failSend = false;
            assert(!s.closeDelivered && serving==!fail);
            char response[1024]{};
            const auto bytes=recv(peer,response,sizeof(response)-1,MSG_WAITALL);
            if(fail) assert(bytes==0);
            else assert(bytes>0 && strstr(response,closedOta));
            if (scenario==2) {
              assert(!s.serve(3000,clockService));
              assert(!s.closeDelivered);
            }
            close(peer);
            if (scenario==0) {
              assert(!s.serve(110,clockService));
              assert(s.closeDelivered);
            }
          }
          for (int fd : {listener, dns, accepted}) {
            assert(fd >= 0 && fcntl(fd, F_GETFD) == -1 && errno == EBADF);
          }
        }
    ''')
    binary = tmp_path / "server"
    codec = tmp_path / "codec.o"
    subprocess.run(["ld", "-r", "-b", "binary", "assets/amr_codec.js.gz", "-o", str(codec)], cwd=ROOT, check=True)
    subprocess.run(["g++", "-std=c++11", "-I", str(ROOT / "include"),
                    str(unit), str(codec), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=5)

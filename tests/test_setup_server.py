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
        struct TimeService {} clockService;
        struct PortalWifi {
          char token[33]{}, json[1024]{"{}"};
          void begin(int) {}
          void tick(TimeService&, uint32_t) {}
          bool testing() const { return false; }
          void submit(TimeService&, char*) {}
          void describe(TimeService&) {}
        };
        struct PortalServices {
          bool staged = false;
          bool otaStaged() const { return staged; }
          bool busy() const { return false; }
          void submit(PortalWifi&, char*) {}
          void tick(PortalWifi&, TimeService&, uint32_t) {}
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
        bool failSend = false;
        ssize_t limitedSend(int fd, const void* data, size_t size, int flags) {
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

            int peer = dial(listener, SOCK_STREAM);
            assert(s.serve(10, clockService));
            assert(send(peer, "GET ", 4, 0) == 4);
            assert(s.serve(20, clockService));
            assert(s.serve(3009, clockService));
            assert(s.client >= 0);
            assert(s.serve(3010, clockService));
            char buf[24576]{};
            assert(recv(peer, buf, sizeof(buf), 0) == 0);
            close(peer);

            peer = dial(listener, SOCK_STREAM);
            assert(s.serve(3100, clockService));
            const char req[] = "GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n";
            assert(send(peer, req, sizeof(req)-1, 0) == sizeof(req)-1);
            for (int i=0; i<200; ++i) assert(s.serve(3110+i, clockService));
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
              for (int i=0; i<200; ++i) assert(s.serve(3400+i, clockService));
              char reply[24576]{};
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
            for (int i=0; i<200; ++i) assert(s.serve(4501+i, clockService));
            assert(recv(peer, buf, sizeof(buf), MSG_WAITALL) == received);
            close(peer);

            peer = dial(listener, SOCK_STREAM);
            assert(s.serve(5000, clockService));
            accepted = s.client;
            close(peer);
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
    subprocess.run(["g++", "-std=c++11", "-I", str(ROOT / "include"),
                    str(unit), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=5)

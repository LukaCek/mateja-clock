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
        #include <fcntl.h>
        #include <netinet/in.h>
        #include <sys/socket.h>
        #include <unistd.h>
        #include "SetupPolicy.h"
        #define MATEJA_CLOCK_VERSION "test"
        struct SetupPortal { struct Server; };
        void mbedtls_platform_zeroize(void* p, size_t n) { memset(p, 0, n); }
        void memory(const char*) {}
        namespace {
        using setupportal::Route;
        constexpr uint32_t apAddress = INADDR_LOOPBACK;
    ''' + responses + server + r'''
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
            assert(s.begin(80));
            listener = s.listener;
            dns = s.dns;
            int udp = dial(dns, SOCK_DGRAM);
            unsigned char q[] = {0,1,1,0,0,1,0,0,0,0,0,0,1,'a',0,0,1,0,1};
            assert(send(udp, q, sizeof(q), 0) == sizeof(q));
            assert(s.serve(0));
            unsigned char reply[64];
            assert(recv(udp, reply, sizeof(reply), 0) == sizeof(q)+16);
            assert(!memcmp(reply+sizeof(q)+12, "\xc0\xa8\x04\x01", 4));
            close(udp);

            int peer = dial(listener, SOCK_STREAM);
            assert(s.serve(10));
            assert(send(peer, "GET ", 4, 0) == 4);
            assert(s.serve(3009));
            assert(s.serve(3010));
            char buf[4096]{};
            assert(recv(peer, buf, sizeof(buf), 0) == 0);
            close(peer);

            peer = dial(listener, SOCK_STREAM);
            assert(s.serve(3100));
            const char req[] = "GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n";
            assert(send(peer, req, sizeof(req)-1, 0) == sizeof(req)-1);
            for (int i=0; i<10; ++i) assert(s.serve(3110+i));
            assert(recv(peer, buf, sizeof(buf)-1, MSG_WAITALL) > 0);
            assert(strstr(buf,"200 OK") && strstr(buf,"<b>80</b>"));
            close(peer);

            peer = dial(listener, SOCK_STREAM);
            assert(s.serve(3200));
            accepted = s.client;
            close(peer);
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

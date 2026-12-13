"""Exercise the actual invitation/gallery tap branches without device storage."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def test_invitation_navigation(tmp_path):
    source = (ROOT / "src/main.cpp").read_text()
    handler = source.split("void handleTap(uint16_t x, uint16_t y, uint32_t duration) {")[1]
    branches = handler[handler.index("  if (screenMode == ScreenMode::AnniversaryInvitation)"):
                       handler.index("  if (screenMode == ScreenMode::AnniversarySync)")]
    # Deliberately no sync object: live work must be arbitrated by update(),
    # never used as a reason to discard a tap on a ready invitation.
    unit = tmp_path / "tap.cpp"
    unit.write_text(r'''
        #include <cassert>
        enum class ScreenMode { AnniversaryInvitation, AnniversaryGallery,
                                AnniversaryOpening, Messages, Home };
        ScreenMode screenMode = ScreenMode::AnniversaryInvitation;
        int anniversaryGalleryIndex = 0;
        bool viewed = false, feedback = false;
        const int kWarmWhite = 1;
        struct {
          int width() { return 320; }
          void fillRect(int,int,int,int,int) {}
          void setCursor(int,int) {}
          void print(const char*) { feedback = true; }
          int revealCount() { return 76; }
        } display, unicodeText, anniversaryState;
        const int u8g2_font_helvB14_te = 1;
        namespace clockui {
          const int rose = 2, background = 3;
          template<class D> void button(D&, int, int, int, int, int) {}
          template<class T> void font(T&, int, int, int) {}
          template<class T> void center(T& text, int, int, const char* label) {
            text.print(label);
          }
        }
        void showAnniversaryGallery() { screenMode = ScreenMode::AnniversaryGallery; }
        void showMessagesList() { screenMode = ScreenMode::Messages; }
        void drawAnniversaryInvitation() { screenMode = ScreenMode::AnniversaryInvitation; }
        void finishGallery() { viewed = true; screenMode = ScreenMode::Home; }
        void tap(int x, int y) {
    ''' + branches + r'''
        }
        int main() {
          tap(150,130);
          assert(feedback && screenMode == ScreenMode::AnniversaryOpening && !viewed);
          showAnniversaryGallery();
          tap(10,100);
          assert(anniversaryGalleryIndex == 0);
          tap(260,100);
          assert(anniversaryGalleryIndex == 1);
          tap(110,220);
          assert(screenMode == ScreenMode::AnniversaryInvitation && !viewed);
          tap(290,20);
          assert(screenMode == ScreenMode::Messages && !viewed);
          showAnniversaryGallery();
          tap(260,220);
          assert(viewed && screenMode == ScreenMode::Home);
        }
    ''')
    binary = tmp_path / "tap"
    subprocess.run(["g++", "-std=c++11", str(unit), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

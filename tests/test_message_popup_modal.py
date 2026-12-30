"""Exercise the actual main-loop modal touch and priority routing with fixtures."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_modal_main_routing(tmp_path):
    src=(ROOT/'src/main.cpp').read_text()
    def extract(start,end):
        a=src.index(start);return src[a:src.index(end,a)]
    tap=extract('bool handleMessagePopupTap(', 'void handleTap(')
    update=extract('void updateMessagePopup() {', 'void loop() {')
    route=extract('void handleTap(', 'void handleTouch() {')
    assert route.index('if (brightness.screenBlanked())') < route.index('if (screenMode == ScreenMode::Ringing)') < route.index('if(handleMessagePopupTap(x,y))') < route.index('if (home::isHomeHeartTouch(x, y))') < route.index('home::isSnoozeIndicatorTouch')
    assert route.index('if(handleMessagePopupTap(x,y))') < route.index('showMessagesList();',route.index('if(handleMessagePopupTap(x,y))'))
    assert 'if (!ringing&&!foregroundVisible&&!otaUi) updateMessagePopup();' in src
    assert 'messagePopup.active() && !brightness.screenBlanked() && !volumeOverlayVisible' in src
    assert 'messagePopup.dismiss()' not in src
    test=tmp_path/'modal.cpp'
    test.write_text(r'''
#include <cassert>
#include <cstddef>
#include <cstdint>
enum class ScreenMode{Home,Ringing,LocalUpload,OtaTransfer,MessageDetail};ScreenMode screenMode=ScreenMode::Home;
bool volumeOverlayVisible=false,volumeOverlayDirty=false;
struct Brightness{bool blank=false;bool screenBlanked(){return blank;}} brightness;
struct Home{int redraw=0;void refresh(){++redraw;}} homeScreen;
struct MessagePopup{enum class Tap{None,Dismiss,Open};bool visible=false,pending=false,invalid=false;unsigned offers=0,updates=0;bool active(){return visible;}void update(){++updates;if(invalid)visible=false;}bool offer(){++offers;if(visible||!pending)return false;pending=false;visible=true;return true;}Tap takeTap(uint16_t x,uint16_t,size_t& idx){idx=7;visible=false;return x>100?Tap::Open:Tap::Dismiss;}} messagePopup;
unsigned details=0;void showMessageDetail(size_t i){assert(i==7);++details;screenMode=ScreenMode::MessageDetail;}
'''+tap+update+r'''
int main(){
 messagePopup.pending=true;brightness.blank=true;updateMessagePopup();assert(!messagePopup.active()&&!homeScreen.redraw&&!messagePopup.offers);
 brightness.blank=false;updateMessagePopup();assert(messagePopup.active()&&homeScreen.redraw==1);
 screenMode=ScreenMode::Ringing;assert(!handleMessagePopupTap(160,120));updateMessagePopup();assert(messagePopup.active()&&homeScreen.redraw==1&&!details);
 screenMode=ScreenMode::LocalUpload;assert(!handleMessagePopupTap(10,10));updateMessagePopup();assert(messagePopup.active()&&homeScreen.redraw==1);
 screenMode=ScreenMode::OtaTransfer;assert(!handleMessagePopupTap(160,120));updateMessagePopup();assert(messagePopup.active()&&homeScreen.redraw==1&&!details);
 screenMode=ScreenMode::Home;volumeOverlayVisible=volumeOverlayDirty=true;assert(handleMessagePopupTap(14,14)&&!messagePopup.active()&&!volumeOverlayVisible&&!volumeOverlayDirty&&!details&&homeScreen.redraw==2);
 assert(!handleMessagePopupTap(14,14));updateMessagePopup();assert(!messagePopup.active()&&homeScreen.redraw==2);
 messagePopup.pending=true;updateMessagePopup();assert(messagePopup.active());assert(handleMessagePopupTap(160,120)&&details==1&&screenMode==ScreenMode::MessageDetail);
 screenMode=ScreenMode::Home;messagePopup.pending=true;updateMessagePopup();messagePopup.invalid=true;updateMessagePopup();assert(!messagePopup.active()&&homeScreen.redraw==5);
}
''')
    exe=tmp_path/'modal';subprocess.run(['g++','-std=c++17','-Wall','-Werror',str(test),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)

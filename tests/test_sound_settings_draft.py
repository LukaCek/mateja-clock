"""Actual touch dispatcher for paginated draft-only sound choices and live catalog."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_sound_draft_preview_and_catalog(tmp_path):
    main=(ROOT/"src/main.cpp").read_text()
    block=main[main.index("  if(screenMode==ScreenMode::LocalSound) {"):main.index("  if (monthlySyncActive()",main.index("  if(screenMode==ScreenMode::LocalSound) {"))]
    preview=block[block.index("if(action==SoundAction::Preview)"):block.index("else if(action==SoundAction::Save)")]
    save=block[block.index("else if(action==SoundAction::Save)"):block.index("else if(action==SoundAction::FetchCatalog)")]
    assert "requestSoundPreview" in preview and "selectSound(" not in preview
    assert "cancelSoundPreview();" in save and "alarmAudio.selectSound(" in save
    assert "testRing" not in block and "setConfig" not in block
    assert "otaService->requestCatalog()" in block
    header=(ROOT/"include/SoundSettingsScreen.h").read_text().replace("#pragma once","").replace("#include <Adafruit_GFX.h>","struct Adafruit_GFX{};").replace("#include <U8g2_for_Adafruit_GFX.h>","struct U8G2_FOR_ADAFRUIT_GFX{};")
    src=(ROOT/"src/SoundSettingsScreen.cpp").read_text()
    methods=src[src.index("void SoundSettingsScreen::reset"):src.index("void SoundSettingsScreen::draw(")]
    methods+=src[src.index("SoundSettingsScreen::Action SoundSettingsScreen::tap"):]
    file=tmp_path/"draft.cpp"
    file.write_text("#include <cassert>\n#include <cstring>\n#include <cstdio>\n#include \"SoundCatalog.h\"\n"+header+r'''
class OtaService{
 public:
  soundlogic::CatalogEntry entries[4]{};
  size_t catalogCount()const{return 4;}
  const soundlogic::CatalogEntry* catalogEntry(size_t i)const{return i<4?&entries[i]:nullptr;}
  soundlogic::CatalogFreshness catalogFreshness()const{return freshness;}
  soundlogic::CatalogFreshness freshness=soundlogic::CatalogFreshness::Cached;
};
bool hit(int x,int y,int l,int t,int w,int h){return x>=l&&x<l+w&&y>=t&&y<t+h;}
'''+methods+r'''
soundlogic::Choice choice(const char* id,const char* version){
 soundlogic::Choice c{};snprintf(c.id,sizeof(c.id),"%s",id);snprintf(c.version,sizeof(c.version),"%s",version);return c;
}
int main(){
 Adafruit_GFX d;U8G2_FOR_ADAFRUIT_GFX t;OtaService ota;
 snprintf(ota.entries[0].id,sizeof(ota.entries[0].id),"future_song");
 SoundSettingsScreen ui(d,t);
 auto original=choice("default","");
 ui.reset(original,&ota);
 ui.choices()[0]=original;ui.choices()[1]=choice("morning_dew","1.1.7");ui.choices()[2]=choice("forest_dawn","1.1.7");
 ui.setChoices(3,5,false);
 assert(ui.tap(100,105,true)==SoundSettingsScreen::Action::Preview);
 assert(!strcmp(ui.choice().id,"morning_dew")); // draft only
 assert(ui.tap(65,216,true)==SoundSettingsScreen::Action::RefreshInstalled&&ui.pageOffset()==3);
 ui.choices()[0]=choice("future_song","2.0.0");ui.choices()[1]=choice("gentle_stream","1.1.7");ui.setChoices(2,5,false);
 assert(ui.tap(100,62,true)==SoundSettingsScreen::Action::Preview);
 assert(!strcmp(ui.choice().id,"future_song"));
 assert(ui.tap(255,215,true)==SoundSettingsScreen::Action::Save);
 assert(ui.tap(20,20,true)==SoundSettingsScreen::Action::Back);
 ui.reset(original,&ota);
 assert(!strcmp(ui.choice().id,"default"));
 ui.setChoices(3,5,false);
 assert(ui.tap(145,215,true)==SoundSettingsScreen::Action::FetchCatalog&&ui.catalogVisible());
 assert(ui.tap(100,62,true)==SoundSettingsScreen::Action::None); // cached index cannot download
 ota.freshness=soundlogic::CatalogFreshness::Live;
 assert(ui.tap(100,62,true)==SoundSettingsScreen::Action::Download);
 assert(!strcmp(ui.downloadId(),"future_song"));
 ui.setCatalogInstalled(0,true);
 assert(ui.tap(100,62,true)==SoundSettingsScreen::Action::None); // installed version not rewritten
 assert(ui.tap(65,215,true)==SoundSettingsScreen::Action::CatalogPage&&ui.pageOffset()==3);
 assert(ui.tap(145,215,true)==SoundSettingsScreen::Action::RefreshInstalled&&!ui.catalogVisible());
 assert(ui.pageOffset()==0&&!strcmp(ui.choice().id,"default"));
}
''')
    binary=tmp_path/"draft"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(ROOT/"include"),str(file),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)

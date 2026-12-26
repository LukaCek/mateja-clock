"""Exercise the actual AlarmAudio selection journal with a fault-injected SD."""
from pathlib import Path
import subprocess
ROOT = Path(__file__).resolve().parents[1]

def test_sound_selection_atomic_recovery(tmp_path):
    source=(ROOT/"src/AlarmAudio.cpp").read_text()
    start=source.index("namespace {\nconstexpr char kSoundSelection")
    end=source.index("size_t AlarmAudio::listSounds",start)
    production=source[start:end]
    harness=tmp_path/"sound.cpp"
    harness.write_text(r'''
#include "SoundLogic.h"
#include <cassert>
#include <map>
#include <string>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <cstdint>
enum {FILE_READ,FILE_WRITE};
struct File {
    std::string* data{};size_t pos=0;
    operator bool() const { return data!=nullptr; }
    bool isDirectory() const {return false;}
    size_t size() const {return data?data->size():0;}
    size_t read(uint8_t* out,size_t n){if(!data)return 0;n=std::min(n,data->size()-pos);memcpy(out,data->data()+pos,n);pos+=n;return n;}
    size_t write(const uint8_t* in,size_t n){if(!data)return 0;data->append(reinterpret_cast<const char*>(in),n);return n;}
    void flush() {}
    void close() {}
};
struct Card {
    std::map<std::string,std::string> files;
    bool failTempPublish=false;
    bool exists(const char* x){return files.count(x)!=0;}
    bool remove(const char* x){return files.erase(x)!=0;}
    File open(const char* x,int mode){return {mode==FILE_WRITE||exists(x)?&files[x]:nullptr,0};}
    bool rename(const char* from,const char* to){
        if(failTempPublish && std::string(from).find(".tmp")!=std::string::npos){failTempPublish=false;return false;}
        if(!exists(from)||exists(to))return false;
        files[to]=files.at(from);remove(from);return true;
    }
} SD;
struct SdArbiter {struct Guard{bool acquired(){return true;}};};
struct AlarmAudio {
    bool mediaAvailable_=false,playing_=false,preview_=false;
    bool isPlaying() const {return playing_||preview_;}
    void stopPreview(){preview_=false;}
    soundlogic::Choice selectedChoice_{};
    char selectedSoundPath_[96]{};
    void setMediaAvailable(bool);
    void loadSoundSelection();
    bool selectSound(const char*,const char*);
};
''' + production + r'''
int main(int argc,char** argv){
    assert(argc==2);
    std::ifstream input(argv[1],std::ios::binary);
    std::string wav((std::istreambuf_iterator<char>(input)),{});
    assert(wav.size()>44);
    const char* first="/clock/audio/morning_dew-1.1.7.wav";
    const char* second="/clock/audio/forest_dawn-1.1.7.wav";
    SD.files[first]=wav; SD.files[second]=wav;
    AlarmAudio audio;audio.setMediaAvailable(true);
    assert(!strcmp(audio.selectedChoice_.id,"default")&&!audio.selectedSoundPath_[0]);
    assert(audio.selectSound("morning_dew","1.1.7"));
    assert(!strcmp(audio.selectedSoundPath_,first));
    audio.preview_=true;assert(!audio.selectSound("forest_dawn","1.1.7"));assert(!strcmp(audio.selectedSoundPath_,first));audio.stopPreview();
    AlarmAudio reboot;reboot.setMediaAvailable(true);
    assert(!strcmp(reboot.selectedSoundPath_,first)); // real journal readback
    assert(reboot.selectSound("forest_dawn","1.1.7"));
    assert(!strcmp(reboot.selectedSoundPath_,second));
    assert(SD.exists(kSoundPrevious));
    SD.failTempPublish=true;
    assert(!reboot.selectSound("morning_dew","1.1.7")); // power interruption at commit
    AlarmAudio afterFailure;afterFailure.setMediaAvailable(true);
    assert(!strcmp(afterFailure.selectedSoundPath_,second));
    // Current corrupt and previous intact: boot must recover the previous choice.
    SD.files[kSoundSelection]="corrupt";
    SD.files[kSoundPrevious]="morning_dew 1.1.7\n";
    afterFailure.loadSoundSelection();
    assert(!strcmp(afterFailure.selectedSoundPath_,first));
    SD.files.erase(first);
    afterFailure.loadSoundSelection();
    assert(!strcmp(afterFailure.selectedChoice_.id,"default")&&!afterFailure.selectedSoundPath_[0]);
    SD.files[first]="not a WAV";
    assert(!afterFailure.selectSound("morning_dew","1.1.7"));
    assert(afterFailure.selectSound("default",nullptr));
    AlarmAudio afterDefault;afterDefault.setMediaAvailable(true);
    assert(!strcmp(afterDefault.selectedChoice_.id,"default")&&!afterDefault.selectedSoundPath_[0]);
    assert(!afterDefault.selectSound("../alarm","1.1.7"));
    assert(SD.files[kSoundSelection]=="default -\n");
}
''')
    binary=tmp_path/"sound"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(ROOT/"include"),str(harness),str(ROOT/"src/OtaLogic.cpp"),"-o",str(binary)],check=True)
    subprocess.run([str(binary),str(ROOT/"assets/sd/audio/melodies/morning_dew.wav")],check=True)

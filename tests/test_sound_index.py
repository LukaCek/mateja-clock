from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_incremental_slow_sound_directory(tmp_path):
 src=(ROOT/'src/AlarmAudio.cpp').read_text();methods=src[src.index('size_t AlarmAudio::listSounds('):src.index('bool AlarmAudio::soundInstalled')]
 unit=tmp_path/'index.cpp'
 unit.write_text(r'''
#include "SoundIndex.h"
#include <cassert>
#include <string>
#include <vector>
using soundlogic::Choice;
uint32_t t=0;uint32_t millis(){return t;}
bool locked=false;unsigned opens=0,nexts=0,validates=0;
struct SdArbiter{struct Guard{bool ok;Guard():ok(!locked){if(ok)locked=true;}~Guard(){if(ok)locked=false;}bool acquired(){return ok;}};};
std::vector<std::string> paths;
struct File{int idx=-1;unsigned cursor=0;bool live=false;
 explicit operator bool()const{return live;}
 bool isDirectory()const{return idx==-1;}
 void close(){live=false;}
 File openNextFile(){assert(locked);++nexts;t+=70;if(cursor>=paths.size())return {};return {int(cursor++),0,true};}
 const char* name(){return paths[idx].c_str();}
};
struct SDT{File open(const char*,int){assert(locked);++opens;t+=70;return {-1,0,true};}} SD;
constexpr int FILE_READ=0;
bool validSoundFile(File& f){assert(locked);++validates;t+=60;return f.idx!=7;}
struct AlarmAudio{soundlogic::SoundIndex soundIndex_;File soundDirectory_;uint32_t soundScanAt_=0;bool mediaAvailable_=true,playing=false;
 bool isPlaying()const{return playing;}
 size_t listSounds(Choice*,size_t,bool&)const;size_t listSoundsPage(Choice*,size_t,size_t,size_t&,bool&)const;
 void pauseSoundIndex(bool=false);void serviceSoundIndex(bool);void noteSavedSound(const char*,const char*);
};
'''+methods+r'''
int main(){
 for(int i=0;i<30;++i)paths.push_back("tone_"+std::to_string(i)+"-1.0.0.wav");
 paths.push_back("own_son_i_moj_01234567-1.0.0.wav");
 AlarmAudio a;Choice rows[12];size_t total=0;bool limited=false;
 for(int i=0;i<40;++i){t+=100;auto before=nexts;a.serviceSoundIndex(true);assert(nexts-before<=1&&!locked);}
 assert(a.soundIndex_.complete&&a.listSoundsPage(rows,12,24,total,limited)==7&&total==31&&!limited);
 bool found=false;for(auto& r:rows)if(!strcmp(r.id,"own_son_i_moj_01234567"))found=true;assert(found);
 a.noteSavedSound("own_new_01234567","1.0.0");assert(a.listSoundsPage(rows,12,0,total,limited)==12&&!strcmp(rows[1].id,"own_new_01234567"));
 a.pauseSoundIndex(true);t+=100;a.serviceSoundIndex(true);assert(a.soundDirectory_);a.playing=true;a.serviceSoundIndex(false);assert(!a.soundDirectory_&&!locked);
 auto before=nexts;t+=100;a.serviceSoundIndex(true);assert(nexts==before);a.playing=false;
 for(int i=0;i<100;++i){t+=100;a.serviceSoundIndex(true);}assert(a.soundIndex_.complete&&a.soundIndex_.count==31);
 for(int i=30;i<100;++i)paths.push_back("extra_"+std::to_string(i)+"-1.0.0.wav");a.pauseSoundIndex(true);
 for(int i=0;i<150;++i){t+=100;a.serviceSoundIndex(true);}assert(a.soundIndex_.complete&&a.soundIndex_.capped&&a.soundIndex_.count==63);
 a.noteSavedSound("own_latest_01234567","1.0.0");assert(a.listSoundsPage(rows,12,0,total,limited)==12&&total==64&&limited&&!strcmp(rows[1].id,"own_latest_01234567"));
 assert(a.soundIndex_.remove(rows[1])&&!a.soundIndex_.complete&&!a.soundIndex_.capped&&a.soundIndex_.count==62);
 for(int i=0;i<150;++i){t+=100;a.serviceSoundIndex(true);}assert(a.soundIndex_.complete&&a.soundIndex_.count==63&&a.soundIndex_.capped);
 for(auto& row:a.soundIndex_.rows)assert(strcmp(row.id,"own_latest_01234567"));
}
''')
 exe=tmp_path/'index';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(unit),str(ROOT/'src/OtaLogic.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)

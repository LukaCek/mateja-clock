"""Actual bounded album list parser allocates results only for discovery."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_lazy_album_result_allocation(tmp_path):
    src=(ROOT/'src/PortalServices.cpp').read_text();logic=src[src.index('bool readAlbums('):src.index('bool validate(Job&')];assert 'std::unique_ptr<char[]> albums;' in src and 'char albums[pageBytes]' not in src
    unit=tmp_path/'lazy.cpp';unit.write_text(r"""
#include <ArduinoJson.h>
#include <cassert>
#include <cstring>
#include <memory>
#include <string>
#include "ImmichConfig.h"
namespace immichsync{constexpr unsigned kMaxAssets=128;}
constexpr size_t pageBytes=2048;constexpr unsigned pageSize=6;
struct Body{std::string s;size_t p=0;int read(){return p<s.size()?uint8_t(s[p++]):-1;}size_t readBytes(char* out,size_t n){size_t i=0;for(;i<n;++i){int c=read();if(c<0)break;out[i]=char(c);}return i;}int next(){int c;do{c=read();}while(c>=0&&c<=32);return c;}};
struct Job{bool list=false;unsigned page=0;immichconfig::Config photos;std::unique_ptr<char[]> albums;};
template<size_t N> bool copyField(char(&out)[N],const char* v){if(!v||strlen(v)>=N)return false;strcpy(out,v);return true;}
"""+logic+r"""
int main(){const char id[]="11111111-2222-3333-4444-555555555555";const std::string rec=std::string("{\"id\":\"")+id+"\",\"albumName\":\"Synthetic album\",\"assetCount\":3}";
 Job j;strcpy(j.photos.albumId,id);Body probe{rec};assert(readAlbums(j,probe)&&!j.albums&&!strcmp(j.photos.album,"Synthetic album"));
 j.list=true;Body list{"["+rec+"]"};assert(readAlbums(j,list)&&j.albums);StaticJsonDocument<512> doc;assert(!deserializeJson(doc,j.albums.get())&&doc["rows"].size()==1&&!strcmp(doc["rows"][0][0],id));auto ptr=j.albums.release();assert(!j.albums&&strlen(ptr)<pageBytes);delete[] ptr;
 Body failed{"[{\"id\":\"partial"};assert(!readAlbums(j,failed)&&!j.albums);
}
""");exe=tmp_path/'lazy';json=ROOT/'.pio/libdeps/cyd_tiny_wav_development/ArduinoJson/src';subprocess.run(['g++','-std=c++17','-I',str(json),'-I',str(ROOT/'include'),str(unit),str(ROOT/'src/ImmichConfig.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)

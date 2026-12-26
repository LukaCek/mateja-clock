#include "SoundPublish.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
struct FakeSd {
  std::vector<uint8_t> bytes;
  bool existing=false, allowRename=true;
  unsigned attempts=0;
  bool readHeader(const char* path,uint8_t* header,uint32_t& actual){
    assert(!strcmp(path,soundlogic::kPartPath)||(!strcmp(path,"/clock/audio/morning_dew-1.1.6.wav")&&existing));
    actual=bytes.size();
    if(bytes.size()<44) return false;
    memcpy(header,bytes.data(),44);return true;
  }
  bool exists(const char*){return existing;}
  bool rename(const char* from,const char* to){
    assert(!strcmp(from,soundlogic::kPartPath));
    assert(!strcmp(to,"/clock/audio/morning_dew-1.1.6.wav"));
    ++attempts;
    if(!allowRename) return false;
    existing=true;return true;
  }
};
int main(int argc,char** argv){
  assert(argc==3);
  std::ifstream file(argv[1],std::ios::binary);
  FakeSd sd;
  sd.bytes.assign(std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>());
  otalogic::Manifest m;
  m.size=sd.bytes.size();
  strncpy(m.sha256,argv[2],64);
  uint8_t digest[32];
  for(unsigned i=0;i<32;++i) {
    std::string hex=std::string(argv[2]+2*i,2);
    digest[i]=std::stoul(hex,nullptr,16);
  }
  const char* dest="/clock/audio/morning_dew-1.1.6.wav";
  using soundlogic::PublishResult;
  auto apply=[&](uint32_t received){return soundlogic::publish(sd,m,received,digest,dest);};
  using soundlogic::ExistingResult;
  assert(soundlogic::existing(sd,m,dest)==ExistingResult::Absent);
  sd.existing=true;
  assert(soundlogic::existing(sd,m,dest)==ExistingResult::Installed && sd.attempts==0);
  sd.bytes[0]='X';
  assert(soundlogic::existing(sd,m,dest)==ExistingResult::Invalid && sd.attempts==0);
  sd.bytes[0]='R';
  sd.bytes.pop_back();
  assert(soundlogic::existing(sd,m,dest)==ExistingResult::Invalid && sd.attempts==0);
  file.clear();file.seekg(0);sd.bytes.assign(std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>());
  sd.existing=false;
  assert(apply(m.size-1)==PublishResult::Length && sd.attempts==0);
  digest[0]^=1;
  assert(apply(m.size)==PublishResult::Hash && sd.attempts==0);
  digest[0]^=1;
  auto original=sd.bytes;
  sd.bytes.pop_back();
  assert(apply(m.size)==PublishResult::Header && sd.attempts==0);
  sd.bytes=original;
  sd.bytes[0]='X';
  assert(apply(m.size)==PublishResult::Header && sd.attempts==0);
  sd.bytes=original;
  sd.existing=true;
  assert(apply(m.size)==PublishResult::Exists && sd.attempts==0);
  sd.existing=false;sd.allowRename=false;
  assert(apply(m.size)==PublishResult::Rename && sd.attempts==1 && !sd.existing);
  sd.allowRename=true;
  assert(apply(m.size)==PublishResult::Ok && sd.attempts==2 && sd.existing && sd.bytes==original);
}

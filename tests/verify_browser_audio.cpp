// Run on the actual synthetic WAV returned by the real Chromium converter.
#include "SoundLogic.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
#include <algorithm>
#include <cstdio>
int main(int argc,char** argv){assert(argc==2);std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> v((std::istreambuf_iterator<char>(f)),{});assert(v.size()<=soundlogic::kMaxBytes&&soundlogic::canonicalWav(v.data(),v.size()));unsigned peak=0;for(size_t i=44;i<v.size();i+=2){int sample=int16_t(uint16_t(v[i])|(uint16_t(v[i+1])<<8));peak=std::max(peak,unsigned(sample<0?-sample:sample));}assert((v.size()-44)/2>=5512&&(v.size()-44)/2<=5514&&peak>4000&&peak<5200);printf("canonical WAV: %zu bytes, %zu samples, peak %u\n",v.size(),(v.size()-44)/2,peak);}

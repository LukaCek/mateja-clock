#pragma once
#include "SoundLogic.h"
namespace soundlogic {
// Fixed catalogue, no filesystem access in UI rendering. Default is virtual.
struct SoundIndex {
  static constexpr size_t kCapacity=63;
  Choice rows[kCapacity]{};
  size_t count=0;
  bool complete=false,capped=false;
  uint32_t generation=0;
  void clear(){count=0;complete=capped=false;++generation;}
  bool add(const Choice& c,bool first=false){
    size_t i=0;for(;i<count;++i)if(!strcmp(rows[i].id,c.id)&&!strcmp(rows[i].version,c.version))break;
    if(i<count){if(!first||!i)return false;for(;i>0;--i)rows[i]=rows[i-1];rows[0]=c;++generation;return true;}
    if(count==kCapacity){capped=true;if(!first)return false;}
    else ++count;
    if(first){for(i=count-1;i>0;--i)rows[i]=rows[i-1];rows[0]=c;}else rows[count-1]=c;
    ++generation;return true;
  }
  bool remove(const Choice& c){
    for(size_t i=0;i<count;++i)if(!strcmp(rows[i].id,c.id)&&!strcmp(rows[i].version,c.version)){
      for(size_t n=i;n+1<count;++n)rows[n]=rows[n+1];
      rows[--count]=Choice{};
      if(capped){capped=false;complete=false;}++generation;return true;
    }return false;
  }
  void finish(){if(!complete){complete=true;++generation;}}
  size_t page(Choice* out,size_t cap,size_t offset,size_t& total,bool& limited)const{
    total=count+1;limited=!complete||capped;if(!out||!cap)return 0;
    size_t n=0;for(size_t at=offset;at<total&&n<cap;++at){if(!at){out[n]=Choice{};snprintf(out[n].id,sizeof(out[n].id),"default");}else out[n]=rows[at-1];++n;}return n;
  }
};
}

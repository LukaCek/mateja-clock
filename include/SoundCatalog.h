#pragma once
#include "SoundLogic.h"
namespace soundlogic {
constexpr size_t kCatalogLimit=24;
constexpr size_t kCatalogBytes=8192;
enum class CatalogFreshness { None,Cached,Live };
struct CatalogEntry {
  char id[32]{},title[64]{},version[24]{},sha256[65]{};
  uint32_t size=0;
};
struct Catalog {
  char version[24]{};
  CatalogEntry entries[kCatalogLimit]{};
  size_t count=0;
  const CatalogEntry* find(const char* id) const {
    if(!id)return nullptr;
    for(size_t i=0;i<count;++i)if(!strcmp(entries[i].id,id))return &entries[i];
    return nullptr;
  }
};
bool parseCatalog(const char* json,Catalog& out);
bool matchesCatalog(const otalogic::Manifest& m,const CatalogEntry& e);
// Accept only sane UTF-8 text that can safely be displayed as a literal label.
bool validTitle(const char* title);
// Storage policy shared by production and host fault injection. Stage is
// already validated and read back; never delete the last valid cache.
template<class Storage>
bool publishCatalogCache(Storage& sd,const char* stage,const char* active,
                         const char* previous,bool activeValid) {
  if(sd.exists(active)){
    if(activeValid){
      if(sd.exists(previous)&&!sd.remove(previous))return false;
      if(!sd.rename(active,previous))return false;
    }else if(!sd.remove(active))return false;
  }
  // If publish fails, previous remains the valid recovery record.
  return sd.rename(stage,active);
}
}

#pragma once
#include "SoundCatalog.h"
// Test double for network/cache state only. The actual firmware sound screen
// consumes the same catalog types, titles, freshness and installed markers.
class OtaService {
 public:
 soundlogic::Catalog catalog{};
 const char* errorText="";
 const char* soundResultText="";
 bool soundRequest=false;
 bool soundRequestActive() const { return soundRequest; }
 const char* error() const { return errorText; }
 const char* soundResult() const { return soundResultText; }
 soundlogic::CatalogFreshness freshness=soundlogic::CatalogFreshness::None;
 size_t catalogCount() const { return catalog.count; }
 const soundlogic::CatalogEntry* catalogEntry(size_t i) const {
   return i<catalog.count ? &catalog.entries[i] : nullptr;
 }
 const char* catalogTitle(const char* id) const {
   const auto* e=catalog.find(id);return e?e->title:nullptr;
 }
 soundlogic::CatalogFreshness catalogFreshness() const {return freshness;}
};

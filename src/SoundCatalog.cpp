#include "SoundCatalog.h"
namespace soundlogic {
namespace {
struct Parser {
  const char* p;
  void ws(){while(*p==' '||*p=='\n'||*p=='\r'||*p=='\t')++p;}
  bool c(char v){ws();if(*p!=v)return false;++p;return true;}
  bool str(char* o,size_t cap){
    if(!c('"'))return false;
    size_t n=0;
    while(*p && *p!='"') {
      unsigned char x=*p++;
      if(x<32||x==127||x=='\\'||n+1>=cap)return false;
      o[n++]=char(x);
    }
    o[n]=0;
    return c('"');
  }
  bool key(const char* k){char v[32];return str(v,sizeof(v))&&!strcmp(v,k)&&c(':');}
  bool number(uint32_t& v){
    ws(); if(*p<'0'||*p>'9')return false;
    if(*p=='0'&&p[1]>='0'&&p[1]<='9')return false;
    uint64_t n=0;
    while(*p>='0'&&*p<='9'){n=n*10+unsigned(*p++-'0');if(n>UINT32_MAX)return false;}
    v=n;return true;
  }
};
}
bool validTitle(const char* s) {
  if(!s||!*s||strlen(s)>=64)return false;
  const auto* p=reinterpret_cast<const unsigned char*>(s);
  while(*p){
    unsigned c=*p++;
    if(c<32||c==127||c=='"'||c=='\\')return false;
    if(c<128)continue;
    unsigned n,code,min;
    if(c>=0xc2&&c<=0xdf){n=1;code=c&31;min=128;}
    else if(c>=0xe0&&c<=0xef){n=2;code=c&15;min=2048;}
    else if(c>=0xf0&&c<=0xf4){n=3;code=c&7;min=65536;}
    else return false;
    while(n--){if((*p&0xc0)!=0x80)return false;code=(code<<6)|(*p++&63);}
    if(code<min||code>0x10ffff||(code>=0xd800&&code<=0xdfff)||
       (code>=0x80&&code<=0x9f)||(code>=0x202a&&code<=0x202e)||
       (code>=0x2066&&code<=0x2069))return false;
  }
  return true;
}
bool matchesCatalog(const otalogic::Manifest& m,const CatalogEntry& e){
  return manifest(m,e.id)&&!strcmp(m.version,e.version)&&
    m.size==e.size&&!strcmp(m.sha256,e.sha256);
}
bool parseCatalog(const char* json,Catalog& out){
  if(!json||strlen(json)>kCatalogBytes)return false;
  // Caller passes a separate scratch object; only its fully validated
  // result is committed to active catalog storage.
  out.count=0;
  Parser p{json};char product[32];otalogic::SemVer v;
  if(!p.c('{')||!p.key("product")||!p.str(product,sizeof(product))||
     strcmp(product,"mateja-sound-index")||!p.c(',')||!p.key("version")||
     !p.str(out.version,sizeof(out.version))||!otalogic::parseSemVer(out.version,v)||
     !p.c(',')||!p.key("sounds")||!p.c('['))return false;
  p.ws();
  while(*p.p!=']'){
    if(out.count>=kCatalogLimit)return false;
    CatalogEntry e;char asset[64],expected[64];
    if(!p.c('{')||!p.key("id")||!p.str(e.id,sizeof(e.id))||
       !validId(e.id)||out.find(e.id)||!p.c(',')||!p.key("title")||
       !p.str(e.title,sizeof(e.title))||!validTitle(e.title)||!p.c(',')||
       !p.key("version")||!p.str(e.version,sizeof(e.version))||
       !otalogic::parseSemVer(e.version,v)||!p.c(',')||!p.key("asset")||
       !p.str(asset,sizeof(asset))||!p.c(',')||!p.key("size")||
       !p.number(e.size)||e.size<46||e.size>kMaxBytes||(e.size&1)||
       !p.c(',')||!p.key("sha256")||!p.str(e.sha256,sizeof(e.sha256))||
       strlen(e.sha256)!=64||!p.c('}'))return false;
    snprintf(expected,sizeof(expected),"sound-%s.wav",e.id);
    if(strcmp(asset,expected))return false;
    for(char c:e.sha256){if(!c)break;if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;}
    out.entries[out.count++]=e;
    p.ws();if(*p.p==']')break;
    if(!p.c(','))return false;
    p.ws();if(*p.p==']')return false;
  }
  if(!p.c(']')||!p.c('}'))return false;
  p.ws();return !*p.p;
}
}

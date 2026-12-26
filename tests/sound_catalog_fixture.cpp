#include "SoundCatalog.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
struct FakeCache {
 std::map<std::string,std::string> files;
 std::string failFrom;
 bool exists(const char* p){return files.count(p);}
 bool remove(const char* p){return files.erase(p);}
 bool rename(const char* a,const char* b){
  if(failFrom==a||!exists(a)||exists(b))return false;
  files[b]=files[a];files.erase(a);return true;
 }
};
int main(int argc,char** argv){
 assert(argc==2);
 std::ifstream file(argv[1]);
 std::string json((std::istreambuf_iterator<char>(file)),{});
 soundlogic::Catalog parsed;
 assert(soundlogic::parseCatalog(json.c_str(),parsed)&&parsed.count==5);
 auto entry=parsed.find("gentle_stream");assert(entry&&!strcmp(entry->title,"Ob potočku"));
 otalogic::Manifest m;
 strcpy(m.product,"mateja-sound");strcpy(m.version,entry->version);
 strcpy(m.firmware,"sound-gentle_stream.wav");strcpy(m.sha256,entry->sha256);m.size=entry->size;
 assert(soundlogic::matchesCatalog(m,*entry));++m.size;assert(!soundlogic::matchesCatalog(m,*entry));
 auto invalid=[&](const std::string&a,const std::string&b){
   auto bad=json;auto i=bad.find(a);assert(i!=std::string::npos);bad.replace(i,a.size(),b);
   soundlogic::Catalog scratch;assert(!soundlogic::parseCatalog(bad.c_str(),scratch));
 };
 invalid("sound-gentle_stream.wav","https://evil.invalid/x");
 invalid("gentle_stream","../bad");
 invalid("Ob potočku","a\\n");
 invalid("705644","999999999");
 invalid("Jutranja rosa","\xC0\x80");
 invalid("forest_dawn","morning_dew");
 invalid("1.1.6","01.1.6");
 invalid("300600ed","300600EZ");
 auto future=json;
 for(size_t at=0;(at=future.find("gentle_stream",at))!=std::string::npos;at+=12)
   future.replace(at,13,"future_sound");
 assert(soundlogic::parseCatalog(future.c_str(),parsed)&&parsed.find("future_sound"));
 FakeCache sd;
 sd.files={{"active","old"},{"stage","new"},{"prev","older"}};
 sd.failFrom="stage";
 assert(!soundlogic::publishCatalogCache(sd,"stage","active","prev",true));
 assert(!sd.exists("active")&&sd.files["prev"]=="old");
 sd.failFrom="";
 assert(soundlogic::publishCatalogCache(sd,"stage","active","prev",false));
 assert(sd.files["active"]=="new"&&sd.files["prev"]=="old");
 sd.files["stage"]="next";sd.failFrom="active";
 assert(!soundlogic::publishCatalogCache(sd,"stage","active","prev",true));
 assert(sd.files["active"]=="new");
 sd.files={{"active","broken"},{"prev","valid"},{"stage","next"}};sd.failFrom="stage";
 assert(!soundlogic::publishCatalogCache(sd,"stage","active","prev",false));
 assert(sd.files["prev"]=="valid");
}

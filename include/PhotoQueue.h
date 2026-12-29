#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
namespace photoqueue {
constexpr unsigned kSlots=5,kAttempts=3;
constexpr uint32_t kMaxFile=12U*1024U*1024U,kMaxTotal=36U*1024U*1024U,kReserve=16U*1024U*1024U;
enum class State:uint8_t { Empty,Queued,Uncertain,AssetConfirmed,Done,Blocked,Staging };
struct Item {uint32_t bytes; State state;uint8_t attempts,kind,reserved;char sha1[41],sha256[65],asset[37];};
struct Manifest {uint32_t magic,version,generation;char destination[65];Item items[kSlots];uint32_t crc;};
inline uint32_t crc32(const void* ptr,size_t n){uint32_t c=~0U;auto p=static_cast<const uint8_t*>(ptr);while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^((0U-(c&1U))&0xedb88320U);}return ~c;}
inline bool hex(const char* x,size_t len){if(x[len])return false;for(size_t i=0;i<len;i++)if(!((x[i]>='0'&&x[i]<='9')||(x[i]>='a'&&x[i]<='f')))return false;return true;}
inline bool uuid(const char* x){if(x[36])return false;for(unsigned i=0;i<36;i++){const char c=x[i];if(i==8||i==13||i==18||i==23){if(c!='-')return false;}else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;}return true;}
inline bool retained(const Item& i){return i.state!=State::Empty&&i.state!=State::Done;}
inline uint32_t bytes(const Manifest& m){uint32_t sum=0;for(auto& i:m.items)if(retained(i))sum+=i.bytes;return sum;}
inline unsigned count(const Manifest& m){unsigned n=0;for(auto& i:m.items)if(retained(i))++n;return n;}
inline bool valid(const Manifest& m){if(m.magic!=0x4d505131U||m.version!=1||!m.generation||m.crc!=crc32(&m,offsetof(Manifest,crc)))return false;uint32_t total=0;bool any=false;for(auto& i:m.items){if(unsigned(i.state)>unsigned(State::Staging))return false;if(i.state==State::Empty)continue;any=true;if(i.bytes<46||i.bytes>kMaxFile||i.attempts>kAttempts||(i.kind!=1&&i.kind!=2)||!hex(i.sha1,40)||!hex(i.sha256,64)||((i.state==State::AssetConfirmed||i.state==State::Done)&&!uuid(i.asset)))return false;if(retained(i)){total+=i.bytes;if(total>kMaxTotal)return false;}}return !any||hex(m.destination,64);}
inline void seal(Manifest& m,uint32_t generation){m.magic=0x4d505131U;m.version=1;m.generation=generation;m.crc=crc32(&m,offsetof(Manifest,crc));}
inline int newest(const Manifest& a,bool av,const Manifest& b,bool bv){return av&&bv?(a.generation>b.generation?0:1):av?0:bv?1:-1;}
inline int freeSlot(const Manifest& m){for(unsigned i=0;i<kSlots;i++)if(m.items[i].state==State::Empty||m.items[i].state==State::Done)return int(i);return -1;}
inline bool admit(const Manifest& m,uint32_t n,uint64_t free){return n>=46&&n<=kMaxFile&&freeSlot(m)>=0&&uint64_t(bytes(m))+n<=kMaxTotal&&free>=uint64_t(bytes(m))+n+kReserve;}
inline bool mayAttempt(const Item& i){return retained(i)&&i.state!=State::Blocked&&i.attempts<kAttempts;}
inline const char* label(State s){switch(s){case State::Queued:return "Čaka";case State::Staging:return "Shranjevanje ni potrjeno";case State::Uncertain:return "Potrditev manjka";case State::AssetConfirmed:return "V Immichu, čaka album";case State::Done:return "V albumu";case State::Blocked:return "Potrebna pomoč";default:return "";}}
}

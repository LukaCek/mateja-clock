#include "DiagnosticLog.h"
#include <cstdarg>
#include <cstdio>
namespace diaglog {
Queue& queue(){static Queue q;return q;}
__attribute__((noinline)) void mirrorFormatted(const char* fmt,...){
  if(!queue().enabled())return;
  char line[rtcdiag::kMaxLine+1];va_list args;va_start(args,fmt);const int n=vsnprintf(line,sizeof(line),fmt,args);va_end(args);
  if(n<=0||n>rtcdiag::kMaxLine){queue().drop();return;}queue().push(line,uint16_t(n));
}
}

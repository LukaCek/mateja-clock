#pragma once
#include "AnniversaryLogic.h"
#include <algorithm>
namespace localsettings {
inline int monthDays(int year,int month) {
  static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
  if(month<1||month>12)return 0;
  return days[month-1]+(month==2 && (year%4==0 && (year%100!=0 || year%400==0)));
}
inline anniversary::RelationshipDate adjust(anniversary::RelationshipDate d,int field,int delta) {
  if(field==0)d.day=std::max(1,std::min(monthDays(d.year,d.month),d.day+delta));
  if(field==1)d.month=std::max(1,std::min(12,d.month+delta));
  if(field==2)d.year=std::max(2000,std::min(2099,d.year+delta));
  d.day=std::max(1,std::min(monthDays(d.year,d.month),d.day));return d;
}
inline bool canSave(const anniversary::RelationshipDate& d,const anniversary::Date& today) {
  return anniversary::validRelationshipDate(d) && today.valid && anniversary::completedCalendarMonths(d,today)>=0;
}
}

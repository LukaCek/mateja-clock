#pragma once
#include "MessageLogic.h"
#include "StatusProviders.h"
#include <vector>
#include <cstdio>
class MessageService : public MessageStatusProvider {
 public:
 struct Summary {
  uint32_t channel=0;char id[messagelogic::kMaxIdBytes]{};
  int64_t time=0;char sender[48]{},preview[64]{};bool read=false,seenAckSent=false;
 };
 struct Fixture {Summary summary; std::string body; bool detailAvailable=true;};
 std::vector<Fixture> rows;
 MessageStatus status() const override {
   uint16_t n=0;for(auto& r:rows)if(!r.summary.read)++n;return MessageStatus{n};
 }
 size_t count()const{return rows.size();}
 const Summary& at(size_t i)const{return rows.at(i).summary;}
 bool markReadAtIndex(size_t i){if(i>=rows.size())return false;rows[i].summary.read=true;return true;}
 bool openDetail(size_t i,char* sender,size_t sn,char* text,size_t tn,int64_t* timeOut=nullptr)const{
   if(i>=rows.size()||!rows[i].detailAvailable)return false;
   snprintf(sender,sn,"%s",rows[i].summary.sender);snprintf(text,tn,"%s",rows[i].body.c_str());
   if(timeOut)*timeOut=rows[i].summary.time;return true;
 }
};

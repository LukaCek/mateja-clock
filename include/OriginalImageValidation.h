#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace originalimage {
// This validates the *container structure*, not pixels. Browser decoding and
// the existing strictly decoded baseline 320x240 frame validate displayability.
// A complete primary JPEG may have opaque trailing Motion Photo/MPF metadata;
// don't interpret it or modify any of the original bytes.
class Validator {
 public:
  enum class Kind:uint8_t { Jpeg, Png };
  void reset(Kind kind){*this=Validator{};kind_=kind;}
  void consume(const uint8_t* p,size_t n){while(n--&&!bad_){if(done_){if(kind_==Kind::Png)bad_=true;return;}if(kind_==Kind::Jpeg)jpeg(*p++);else png(*p++);}}
  bool valid()const{return done_&&!bad_;}
 private:
  enum class J:uint8_t{Soi0,Soi1,Prefix,Marker,Len0,Len1,Segment,Scan,ScanMarker};
  enum class P:uint8_t{Signature,Length,Type,Data,Crc};
  Kind kind_=Kind::Jpeg;J j_=J::Soi0;P p_=P::Signature;
  bool done_=false,bad_=false,sof_=false,sos_=false,dqt_=false,dht_=false,entropy_=false;
  bool ihdr_=false,idat_=false,idatEnded_=false;
  uint8_t marker_=0,count_=0,components_=0,ids_[4]{},small_[16]{};
  uint16_t segment_=0;uint32_t remaining_=0,index_=0,length_=0,crc_=0,gotCrc_=0;char type_[4]{};
  static bool dimensions(uint32_t w,uint32_t h){return w&&h&&w<=8192&&h<=8192&&uint64_t(w)*h<=32000000;}
  static uint32_t be32(const uint8_t* p){return (uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|(uint32_t(p[2])<<8)|p[3];}
  static uint32_t crcByte(uint32_t c,uint8_t v){static constexpr uint32_t t[16]={0x00000000,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c};c^=v;c=(c>>4)^t[c&15];return(c>>4)^t[c&15];}
  void jpegMarker(uint8_t v,bool scan){
    if(v==0xff)return;
    if(scan&&v==0){entropy_=true;j_=J::Scan;return;}
    if(scan&&v>=0xd0&&v<=0xd7){j_=J::Scan;return;}
    if(scan&&!entropy_){bad_=true;return;}
    if(v==0xd9){done_=sof_&&sos_&&dqt_&&dht_&&entropy_;bad_=!done_;return;}
    if(v==0xd8||v==0||v==1||(v>=0xd0&&v<=0xd7)){bad_=true;return;}
    if(!(v==0xc0||v==0xc1||v==0xc2||v==0xc4||v==0xda||v==0xdb||v==0xdd||v==0xfe||(v>=0xe0&&v<=0xef))){bad_=true;return;}
    marker_=v;segment_=0;j_=J::Len0;
  }
  void jpegSegment(){
    const auto m=marker_;
    if(m==0xc0||m==0xc1||m==0xc2){const auto n=small_[5];
      if(sof_||segment_<11||small_[0]!=8||n<1||n>4||segment_!=8+3*n||!dimensions(uint32_t(small_[3])*256+small_[4],uint32_t(small_[1])*256+small_[2])){bad_=true;return;}
      // Each component ID and sampling byte is captured as it arrives.
      sof_=true;components_=n;
    }else if(m==0xda){const auto n=small_[0];if(!sof_||!dqt_||!dht_||n<1||n>components_||segment_!=6+2*n){bad_=true;return;}
      for(unsigned a=0;a<n;a++){bool found=false;for(unsigned b=0;b<components_;b++)if(small_[1+2*a]==ids_[b])found=true;for(unsigned b=0;b<a;b++)if(small_[1+2*a]==small_[1+2*b])found=false;if(!found){bad_=true;return;}}
      sos_=true;entropy_=false;j_=J::Scan;return;
    }else if(m==0xdb){if(segment_<67){bad_=true;return;}dqt_=true;}
    else if(m==0xc4){if(segment_<19){bad_=true;return;}dht_=true;}
    else if(m==0xdd&&segment_!=4){bad_=true;return;}
    j_=J::Prefix;
  }
  void jpeg(uint8_t v){switch(j_){
    case J::Soi0:if(v!=0xff)bad_=true;else j_=J::Soi1;break;
    case J::Soi1:if(v!=0xd8)bad_=true;else j_=J::Prefix;break;
    case J::Prefix:if(v!=0xff)bad_=true;else j_=J::Marker;break;
    case J::Marker:jpegMarker(v,false);break;
    case J::Len0:segment_=uint16_t(v)<<8;j_=J::Len1;break;
    case J::Len1:segment_|=v;if(segment_<2){bad_=true;break;}remaining_=segment_-2;index_=0;memset(small_,0,sizeof(small_));if(!remaining_)jpegSegment();else j_=J::Segment;break;
    case J::Segment:if(index_<sizeof(small_))small_[index_]=v;
      if((marker_==0xc0||marker_==0xc1||marker_==0xc2)&&index_>=6){unsigned c=(index_-6)/3,field=(index_-6)%3;if(c>=4){bad_=true;break;}if(!field){for(unsigned b=0;b<c;b++)if(ids_[b]==v)bad_=true;ids_[c]=v;}else if(field==1){if(!(v>>4)||!(v&15)||(v>>4)>4||(v&15)>4)bad_=true;}else if(v>3)bad_=true;}
      ++index_;if(!--remaining_)jpegSegment();break;
    case J::Scan:if(v==0xff)j_=J::ScanMarker;else entropy_=true;break;
    case J::ScanMarker:jpegMarker(v,true);break;
  }}
  bool type(const char* x)const{return !memcmp(type_,x,4);}
  void pngChunk(){
    if(type("IHDR")){if(ihdr_||length_!=13||!dimensions(be32(small_),be32(small_+4))||small_[10]||small_[11]||small_[12]>1){bad_=true;return;}const auto depth=small_[8],color=small_[9];bool validDepth=(color==0&&(depth==1||depth==2||depth==4||depth==8||depth==16))||(color==3&&(depth==1||depth==2||depth==4||depth==8))||((color==2||color==4||color==6)&&(depth==8||depth==16));if(!validDepth){bad_=true;return;}ihdr_=true;}
    else if(type("IDAT")){if(idatEnded_){bad_=true;return;}if(length_)idat_=true;}
    else if(type("IEND")){done_=ihdr_&&idat_&&length_==0;bad_=!done_;return;}
    else if(idat_)idatEnded_=true;
    count_=0;length_=0;p_=P::Length;
  }
  void png(uint8_t v){static constexpr uint8_t signature[]={137,80,78,71,13,10,26,10};switch(p_){
    case P::Signature:if(v!=signature[count_++])bad_=true;else if(count_==8){count_=0;p_=P::Length;}break;
    case P::Length:length_=(length_<<8)|v;if(++count_==4){if(length_>12U*1024U*1024U){bad_=true;break;}count_=0;crc_=~uint32_t(0);p_=P::Type;}break;
    case P::Type:if(!((v>='A'&&v<='Z')||(v>='a'&&v<='z'))){bad_=true;break;}type_[count_++]=char(v);crc_=crcByte(crc_,v);if(count_==4){if((!ihdr_&&!type("IHDR"))||(ihdr_&&type("IHDR"))||(type_[2]&32)||(!(type_[0]&32)&&!type("IHDR")&&!type("PLTE")&&!type("IDAT")&&!type("IEND"))){bad_=true;break;}remaining_=length_;index_=0;count_=0;gotCrc_=0;p_=remaining_?P::Data:P::Crc;}break;
    case P::Data:if(index_<sizeof(small_))small_[index_]=v;++index_;crc_=crcByte(crc_,v);if(!--remaining_)p_=P::Crc;break;
    case P::Crc:gotCrc_=(gotCrc_<<8)|v;if(++count_==4){if(gotCrc_!=~crc_){bad_=true;break;}pngChunk();}break;
  }}
};
} // namespace originalimage

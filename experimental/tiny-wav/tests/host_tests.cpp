#include "../TinyPcmWav.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

using namespace tinywav;

namespace {
void put16(std::vector<uint8_t>& v, uint16_t n) {
  v.push_back(n & 255); v.push_back((n >> 8) & 255);
}
void put32(std::vector<uint8_t>& v, uint32_t n) {
  for (int i = 0; i < 4; ++i) v.push_back((n >> (8 * i)) & 255);
}
void chunk(std::vector<uint8_t>& v, const char* name,
           const std::vector<uint8_t>& data) {
  v.insert(v.end(), name, name+4);
  put32(v, static_cast<uint32_t>(data.size()));
  v.insert(v.end(), data.begin(), data.end());
  if (data.size() % 2) v.push_back(0);
}
void set32(std::vector<uint8_t>& v, size_t index, uint32_t n) {
  for (int i = 0; i < 4; ++i) v[index+i] = (n >> (8*i)) & 255;
}
std::vector<uint8_t> goodWav(bool dataFirst=false, bool metadata=false) {
  std::vector<uint8_t> v{'R','I','F','F',0,0,0,0,'W','A','V','E'};
  std::vector<uint8_t> fmt;
  put16(fmt,1); put16(fmt,1); put32(fmt,22050); put32(fmt,44100);
  put16(fmt,2); put16(fmt,16);
  std::vector<uint8_t> data;
  put16(data,0); put16(data,0x7fff); put16(data,0x8000); put16(data,0x1200);
  if (metadata) chunk(v,"JUNK",{1,2,3});
  if (dataFirst) chunk(v,"data",data);
  chunk(v,"fmt ",fmt);
  if (!dataFirst) chunk(v,"data",data);
  set32(v,4,static_cast<uint32_t>(v.size()-8));
  return v;
}
class MemoryReader : public Reader {
 public:
  explicit MemoryReader(std::vector<uint8_t> data) : data_(data) {}
  uint32_t size() const override { return static_cast<uint32_t>(data_.size()); }
  bool seek(uint32_t offset) override {
    if (seekFails_ || offset > data_.size()) return false;
    at_ = offset; return true;
  }
  size_t read(uint8_t* output, size_t length) override {
    if (failAfter_ && reads_++ >= failAfter_) return 0;
    size_t n = data_.size() - at_;
    if (n > length) n = length;
    if (n > readLimit_) n = readLimit_;
    if (n) memcpy(output, data_.data() + at_, n);
    at_ += n; return n;
  }
  std::vector<uint8_t>& bytes() { return data_; }
  void maxRead(size_t n) { readLimit_=n; }
  void failReadAfter(size_t n) { reads_=0; failAfter_=n; }
  void failSeek() { seekFails_=true; }
 private:
  std::vector<uint8_t> data_;
  size_t at_ = 0;
  size_t readLimit_ = static_cast<size_t>(-1);
  size_t reads_ = 0, failAfter_ = 0;
  bool seekFails_ = false;
};
class FakeSink : public Sink {
 public:
  bool begin(uint32_t rate) override { ++begins; sampleRate=rate; return startOk; }
  size_t write(const uint16_t* data, size_t count) override {
    if (writeFault) { healthy_=false; return 0; }
    if (overreport) return count+1;
    if (stalled) return 0;
    size_t n = count < maxFrames ? count : maxFrames;
    received.insert(received.end(), data, data+n);
    return n;
  }
  bool healthy() const override { return healthy_; }
  void end() override { ++ends; }
  std::vector<uint16_t> received;
  size_t maxFrames = static_cast<size_t>(-1);
  uint32_t sampleRate = 0;
  int begins = 0, ends = 0;
  bool startOk=true, healthy_=true, stalled=false, writeFault=false, overreport=false;
};
int tests = 0;
#define check(value) do { if (!(value)) { std::fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#value); std::abort(); } ++tests; } while (0)
void inspectValid() {
  for (int i=0;i<4;i++) {
    MemoryReader r(goodWav(i&1,i&2)); Header h; Error e;
    check(inspect(r,h,e)); check(e==Error::None);
    check(h.sampleRate==22050); check(h.dataBytes==8);
    check(h.dataOffset>=20);
  }
  MemoryReader fragmented(goodWav()); fragmented.maxRead(1);
  Header h; Error e;
  check(inspect(fragmented,h,e));
  check(h.dataBytes == 8);
}
void inspectInvalid() {
  auto reject = [](std::vector<uint8_t> wav) {
    MemoryReader r(wav); Header h; Error e;
    check(!inspect(r,h,e)); check(e!=Error::None);
  };
  auto v=goodWav(); v[0]='X'; reject(v);
  v=goodWav(); v[8]='x'; reject(v);
  v=goodWav(); v.resize(7); reject(v);
  v=goodWav(); set32(v,4,0xFFFFFFFFu); reject(v);
  v=goodWav(); set32(v,40,0xFFFFFFFEu); reject(v);
  v=goodWav(); v[22]=2; reject(v); // stereo
  v=goodWav(); v[34]=8; reject(v); // bits/sample
  v=goodWav(); v[24]=0; reject(v); // rate
  v=goodWav(); v[28]=0; reject(v); // byteRate
  v=goodWav(); v[32]=0; reject(v); // block align
  v=goodWav(); v[20]=3; reject(v); // float
  v=goodWav(); v[36]='J'; reject(v); // no data
  v=goodWav(); v[12]='J'; reject(v); // no fmt
  v=goodWav(); v[40]=0; v[41]=0; reject(v); // data length zero
  v=goodWav(); v[40]=7; v[41]=0; reject(v); // odd data length
  v=goodWav(); v[4]=0; v[5]=0; reject(v); // invalid RIFF
  v=goodWav(); v.push_back(0); v[40]=255; reject(v); // too-large chunk
  MemoryReader seekBad(goodWav()); seekBad.failSeek(); Header h; Error e;
  check(!inspect(seekBad,h,e));
}
void samplesAndLoop() {
  check(Player::toDacSample(0,100) == 0x8000);
  check(Player::toDacSample(32767,100) == 0xff00);
  check(Player::toDacSample(-32768,100) == 0x0000);
  check(Player::toDacSample(-32768,0) == 0x8000);
  check(Player::toDacSample(32767,200) == 0xff00);
  MemoryReader r(goodWav()); FakeSink s; Player p;
  check(p.start(r,s,100)); check(p.playing()); check(s.sampleRate==22050);
  check(p.pump()); check(s.received.size()==4);
  check(s.received[0]==0x8000); check(s.received[1]==0xff00);
  check(s.received[2]==0x0000); check(s.received[3]==0x9200);
  check(p.pump()); check(s.received.size()==8); // data-only repeat
  p.stop(); check(!p.playing()); check(s.ends==1);
}
void boundedWritesAndFailures() {
  MemoryReader r(goodWav()); FakeSink s; Player p;
  s.maxFrames=1;
  check(p.start(r,s,50));
  for (int i=0;i<4;i++) check(p.pump());
  check(s.received.size()==4); check(s.received[0]==0x8000);
  check(s.received[1]==0xbf00); check(s.received[2]==0x4000);
  s.stalled=true; check(p.pump()); check(p.pendingFrames()==4);
  s.stalled=false; p.setVolume(0);
  for (int i=0;i<4;i++) check(p.pump());
  check(s.received[4]==0x8000); check(s.received[5]==0xbf00);
  for (int i=0;i<132;i++) check(p.pump());
  check(s.received[9]>0x8000); // queued block finished before the fade
  for (int i=136;i<140;i++) check(s.received[i]==0x8000);
  s.writeFault=true; check(!p.pump()); check(p.error()==Error::SinkWrite);
  check(!p.playing()); check(!p.pump());
  FakeSink bad; bad.startOk=false;
  check(!p.start(r,bad,30)); check(p.error()==Error::SinkStart);
  FakeSink s2; s2.overreport=true;
  check(p.start(r,s2,30)); check(!p.pump());
  check(p.error()==Error::SinkWrite);
  MemoryReader empty(std::vector<uint8_t>{});
  check(!p.start(empty,s2,30)); check(p.error()==Error::InvalidRiff);
}
void alarmResponse() {
  auto wav=goodWav();
  // An impulse at the end of the chunk must decay into the next loop.
  for (unsigned i=44;i<wav.size();++i) wav[i]=0;
  wav.back()=0x40;
  MemoryReader reader(wav); FakeSink sink; Player player(Player::Response::Alarm);
  check(player.start(reader,sink,100));
  check(player.pump()); check(player.pump());
  const uint16_t expected[]={0x8000,0x8000,0x8000,0x8400,
                             0x9000,0x9800,0x9000,0x8800};
  for (unsigned i=0;i<8;i++) check(sink.received[i]==expected[i]);
  // A new playback must not inherit history from the interrupted one.
  check(player.start(reader,sink,100)); check(player.pump());
  check(sink.received[8]==0x8000);
}
void gainRamp() {
  auto wav=goodWav();
  for (unsigned i=44;i<wav.size();i+=2) {
    wav[i]=0; wav[i+1]=0x60; // constant positive signal
  }
  MemoryReader reader(wav); FakeSink sink; Player player;
  check(player.start(reader,sink,100)); check(player.pump());
  check(sink.received.back()==0xe000);
  player.setVolume(0);
  for (int i=0;i<32;++i) {
    player.setVolume(0); // repeated input must not restart the fade
    check(player.pump());
  }
  for (size_t i=4;i<sink.received.size();++i) {
    const int delta=sink.received[i-1]-sink.received[i];
    check(delta>=0 && delta<=256);
  }
  check(sink.received.back()==0x8000);
  player.setVolume(100);
  check(player.pump()); check(sink.received.back()>0x8000);
  player.stop(); check(!player.playing()); check(sink.ends==1);
  check(player.start(reader,sink,0)); check(player.pump());
  check(sink.received.back()==0x8000);
}
void ioAndLargeData() {
  std::vector<uint8_t> v{'R','I','F','F',0,0,0,0,'W','A','V','E'};
  std::vector<uint8_t> fmt;
  put16(fmt,1); put16(fmt,1); put32(fmt,22050); put32(fmt,44100);
  put16(fmt,2); put16(fmt,16);
  chunk(v,"fmt ",fmt);
  std::vector<uint8_t> data(4096,0x80);
  chunk(v,"data",data);
  set32(v,4,static_cast<uint32_t>(v.size()-8));
  MemoryReader r(v); FakeSink s; Player p;
  r.maxRead(7);
  check(p.start(r,s,100));
  for (int i=0;i<20;i++) check(p.pump());
  check(s.received.size()==20*256);
  p.stop();
  MemoryReader fail(v); fail.failReadAfter(4);
  check(p.start(fail,s,100)); // inspect only uses four reads by default
  check(!p.pump()); check(p.error()==Error::Io);
}
void preservedGainAndRepeatedLifecycle() {
  // Match existing UI -> library level -> squared /21^2 amplitude mapping.
  for (unsigned ui=0; ui<=100; ++ui) {
    const unsigned level=ui ? 1 + ui*11/100 : 0;
    const uint16_t gain=static_cast<uint16_t>(level*level);
    for (int32_t sample=-32768; sample<=32767; sample+=257) {
      const int32_t scaled=sample*gain/441;
      check(Player::toDacSampleRatio(static_cast<int16_t>(sample),gain,441)
            == static_cast<uint16_t>((scaled+32768)&0xFF00));
    }
  }
  check(Player::toDacSample(-1,100)==0x7f00);
  check(Player::toDacSampleRatio(-32768,65535,65535)==0x0000);
  check(Player::toDacSampleRatio(32767,1,0)==0x8000);
  check(Player::toDacSampleRatio(32767,200,100)==0xff00);
  MemoryReader reader(goodWav()); FakeSink sink; Player player;
  for (unsigned i=0;i<20;++i) {
    check(player.start(reader,sink,100));
    player.setGain(0,441);
    check(player.pump());
    check(sink.received.back()==0x8000);
    player.stop(); player.stop();
    check(!player.playing()); check(player.pendingFrames()==0);
  }
  check(sink.begins==20); check(sink.ends==20);
}
}
int main(int argc, char** argv) {
  inspectValid(); inspectInvalid(); samplesAndLoop();
  boundedWritesAndFailures(); alarmResponse(); gainRamp(); ioAndLargeData();
  preservedGainAndRepeatedLifecycle();
  if (argc==2) {
    std::ifstream asset(argv[1],std::ios::binary);
    check(asset.good());
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(asset)),
                              std::istreambuf_iterator<char>());
    MemoryReader reader(bytes); Header h; Error e;
    check(inspect(reader,h,e)); check(h.sampleRate==22050);
    check(h.dataBytes>0);
    std::printf("Repository WAV inspected: offset=%u pcm_bytes=%u rate=%u (not device SD)\n",
                h.dataOffset,h.dataBytes,h.sampleRate);
  }
  std::printf("TinyPcmWav host assertions passed: %d\n", tests);
  return 0;
}

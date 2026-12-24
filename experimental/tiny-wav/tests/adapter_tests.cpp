// Host behavioral model, NOT ESP32 ABI, DMA packing or acoustic verification.
#include "../AlarmWavBackend.h"
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <deque>

const uint8_t* fakeFileData = nullptr;
size_t fakeFileSize=0, fakeFree=100000, fakeLargest=80000;
bool fakeOpenOk=true;
SDClass SD;
namespace {
uint32_t nowUs=0;
int installs=0, uninstalls=0, pinChanges=0, dacChanges=0, writes=0;
bool installOk=true, dacEnableOk=true, writeOk=true;
size_t acceptedBytes=512;
uint16_t firstWord=0, lastWord=0;
i2s_config_t lastConfig;
std::deque<i2s_event_t> events;
int eventDepth=0;
int checks=0;
#define check(v) do { if (!(v)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#v); std::abort(); } ++checks; } while (0)
void reset() {
  installs=uninstalls=pinChanges=dacChanges=writes=0;
  installOk=dacEnableOk=writeOk=true; acceptedBytes=512;
  fakeFree=100000; fakeLargest=80000; nowUs=0; events.clear(); eventDepth=0;
}
}
uint32_t micros() { return nowUs; }
uint32_t millis() { return nowUs / 1000; }
void dacDisable(uint8_t) { ++pinChanges; }
void pinMode(uint8_t,int) { ++pinChanges; }
void digitalWrite(uint8_t,int) { ++pinChanges; }
esp_err_t i2s_driver_install(i2s_port_t,const i2s_config_t* c,int depth,void* queue) {
  ++installs; lastConfig=*c; eventDepth=depth;
  if (installOk && queue) *static_cast<QueueHandle_t*>(queue)=&events;
  return installOk ? ESP_OK : -1;
}
int xQueueReceive(QueueHandle_t q, void* event, unsigned ticks) {
  check(q==&events); check(ticks==0);
  if (events.empty()) return 0;
  *static_cast<i2s_event_t*>(event)=events.front(); events.pop_front(); return pdTRUE;
}
esp_err_t i2s_set_pin(i2s_port_t,const void*) { check(false); return -1; }
esp_err_t i2s_set_dac_mode(int mode) {
  ++dacChanges;
  check(mode==I2S_DAC_CHANNEL_LEFT_EN || mode==I2S_DAC_CHANNEL_DISABLE);
  return mode==I2S_DAC_CHANNEL_DISABLE || dacEnableOk ? ESP_OK : -1;
}
esp_err_t i2s_zero_dma_buffer(i2s_port_t) { return ESP_OK; }
esp_err_t i2s_start(i2s_port_t) { return ESP_OK; }
esp_err_t i2s_stop(i2s_port_t) { return ESP_OK; }
esp_err_t i2s_driver_uninstall(i2s_port_t) { ++uninstalls; return ESP_OK; }
esp_err_t i2s_write(i2s_port_t,const void* bytes,size_t n,size_t* written,unsigned ticks) {
  check(ticks==0); ++writes; *written=acceptedBytes<n ? acceptedBytes : n;
  if (*written>=2) {
    firstWord=static_cast<const uint16_t*>(bytes)[0];
    lastWord=static_cast<const uint16_t*>(bytes)[*written/2-1];
  }
  return writeOk ? ESP_OK : -1;
}
int main() {
  static_assert(!std::is_copy_constructible<tinywav::BuiltInDacSink>::value,"single owner");
  static_assert(!std::is_copy_constructible<tinywav::SdReader>::value,"single owner");
  uint16_t data[256]{};
  reset();
  {
    tinywav::BuiltInDacSink sink;
    check(!sink.begin(44100)); check(installs==0);
    installOk=false; check(!sink.begin(22050)); sink.end();
    check(uninstalls==0); check(pinChanges==0); check(dacChanges==0);
  }
  reset(); dacEnableOk=false;
  {
    tinywav::BuiltInDacSink sink; check(!sink.begin(22050));
    check(installs==1); check(uninstalls==1); check(!sink.healthy());
    sink.end(); check(uninstalls==1);
  }
  reset();
  {
    tinywav::BuiltInDacSink sink; check(sink.begin(22050));
    check(lastConfig.dma_buf_count==6); check(lastConfig.dma_buf_len==256);
    check(lastConfig.channel_format==I2S_CHANNEL_FMT_ONLY_LEFT);
    check(lastConfig.communication_format==I2S_COMM_FORMAT_STAND_MSB);
    acceptedBytes=2; check(sink.write(data,256)==1); check(sink.acceptedFrames()==1);
    nowUs=100000; acceptedBytes=0; check(sink.write(data,256)==0);
    check(sink.healthy()); check(sink.maxServiceGapUs()==100000);
    acceptedBytes=3; check(sink.write(data,256)==0); check(!sink.healthy());
  }
  check(uninstalls==1);
  reset();
  {
    tinywav::BuiltInDacSink sink; check(sink.begin(22050));
    check(sink.write(data,257)==0); check(!sink.healthy()); check(writes==0);
  }
  // Tiny valid data-only loop fixture; full RIFF malformed cases are tested
  // separately in host_tests.cpp against the real core.
  const uint8_t wav[]={
    'R','I','F','F',40,0,0,0,'W','A','V','E',
    'f','m','t',' ',16,0,0,0,1,0,1,0,0x22,0x56,0,0,0x44,0xac,0,0,2,0,16,0,
    'd','a','t','a',4,0,0,0,0,0,0xff,0x7f};
  // Three frames straddle a FIFO word on alternate loops. Accept one
  // halfword at a time, including a stalled retry at the seam.
  const uint8_t odd[]={
    'R','I','F','F',42,0,0,0,'W','A','V','E',
    'f','m','t',' ',16,0,0,0,1,0,1,0,0x22,0x56,0,0,0x44,0xac,0,0,2,0,16,0,
    'd','a','t','a',6,0,0,0,0,1,0,2,0,3};
  fakeFileData=odd; fakeFileSize=sizeof(odd);
  reset();
  {
    tinywav::SdReader reader;
    tinywav::BuiltInDacSink sink;
    tinywav::Player player;
    check(reader.open("/clock/audio/alarm.wav"));
    check(player.start(reader,sink,100));
    const uint16_t dma[]={0x8200,0x8100,0x8100,0x8300,0x8300,0x8200};
    for (unsigned i=0;i<12;++i) {
      acceptedBytes=0; check(player.pump());
      acceptedBytes=2; check(player.pump()); check(lastWord==dma[i%6]);
    }
    player.stop();
  }
  fakeFileData=wav; fakeFileSize=sizeof(wav);
  reset();
  {
    tinywav::AlarmWavBackend backend(true,I2S_DAC_CHANNEL_LEFT_EN, tinywav::Player::Output::Stock);
    check(installs==0); backend.setVolume(8);
    for (unsigned i=0;i<20;++i) {
      check(backend.connecttoFS(SD,"/clock/audio/alarm.wav"));
      check(backend.isRunning()); check(backend.getFilePos()==24);
      // Alternating zero/full scale settles to DC after treble filtering.
      check(firstWord==tinywav::Player::toDacSampleRatio(16383,64,441));
      check(lastWord==firstWord);
      backend.loop(); backend.stopSong(); backend.stopSong();
      check(!backend.isRunning());
    }
    check(installs==20); check(uninstalls==20);
    check(backend.connecttoFS(SD,"/clock/audio/alarm.wav"));
    backend.setVolume(0);
    for (unsigned i=0;i<11;++i) backend.loop(); // 132 frames
    check(firstWord==0x8000);
    acceptedBytes=0;
    nowUs=249000; backend.loop(); check(backend.isRunning());
    nowUs=250000; backend.loop(); check(!backend.isRunning());
    check(uninstalls==21);
    backend.stopSong();
    fakeFree=16000; check(!backend.connecttoFS(SD,"/clock/audio/alarm.wav"));
    check(installs==21);
    fakeFree=100000; fakeLargest=4096;
    check(!backend.connecttoFS(SD,"/clock/audio/alarm.wav")); check(installs==21);
  }
  reset();
  {
    tinywav::BuiltInDacSink sink; check(sink.begin(88200));
    check(lastConfig.sample_rate==88200); check(lastConfig.dma_buf_count==8);
    check(lastConfig.dma_buf_len==512); check(eventDepth==16);
    uint16_t oversampled[1024]{};
    events.push_back({I2S_EVENT_TX_DONE, 1024});
    events.push_back({I2S_EVENT_TX_Q_OVF, 0});
    events.push_back({I2S_EVENT_DMA_ERROR, 0});
    acceptedBytes=2; check(sink.write(oversampled,1024)==1);
    check(sink.dmaDoneEvents()==1); check(sink.txQueueOverflowEvents()==1);
    check(sink.dmaErrorEvents()==1);
    nowUs=47000; check(sink.write(oversampled,1024)==1);
    check(sink.coverageOverruns()==1);
    sink.end(); check(uninstalls==1);
  }
  reset(); fakeFileData=wav; fakeFileSize=sizeof(wav);
  {
    tinywav::AlarmWavBackend backend(true,I2S_DAC_CHANNEL_LEFT_EN);
    backend.setVolume(8); backend.setUiVolume(57);
    check(backend.connecttoFS(SD,"/clock/audio/alarm.wav"));
    check(backend.isRunning()); check(backend.outputRate()==88200);
    check(backend.outputFramesAccepted()==48); check(backend.getFilePos()==24);
    check(backend.beforeStart().free==100000);
    fakeFree=70000; fakeLargest=40000; nowUs=250000;
    backend.loop(); check(backend.minHeap().free==70000); check(backend.minHeap().largest==40000);
    backend.setUiVolume(0);
    for (unsigned i=0;i<30;++i) backend.loop();
    check(lastWord==0x8000);
    fakeFree=100000; fakeLargest=80000; backend.stopSong();
    check(backend.afterStop().free==100000);
    check(installs==1); check(uninstalls==1);
  }
  for (unsigned ui=0;ui<=100;++ui)
    check(tinywav::pdmGainNumerator(ui)==144U*ui);
  check(tinywav::pdmGainNumerator(255)==14400U);
  check(tinywav::kPdmGainDenominator==44100U);
  std::printf("TinyWav adapter/facade model assertions passed: %d\n",checks);
}

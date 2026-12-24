#pragma once

// Portable, allocation-free PCM WAV parser and stream state machine.
// Hardware/SD implementation is deliberately separate from this core.
#include <stddef.h>
#include <stdint.h>

namespace tinywav {

class Reader {
 public:
  virtual ~Reader() = default;
  virtual uint32_t size() const = 0;
  virtual bool seek(uint32_t offset) = 0;
  virtual size_t read(uint8_t* output, size_t count) = 0;
};

// PCM samples here are DAC-packed: unsigned eight-bit mono in bits 15..8.
// write() returns number of complete frames accepted, potentially zero
// when the sink is temporarily full. healthy() distinguishes failure.
class Sink {
 public:
  virtual ~Sink() = default;
  virtual bool begin(uint32_t sampleRate) = 0;
  // Called once on an even number of frames, before any partial writes.
  virtual void prepare(uint16_t*, size_t) {}
  virtual size_t write(const uint16_t* packedDac, size_t frames) = 0;
  virtual bool healthy() const = 0;
  virtual void end() = 0;
};

struct Header {
  uint32_t dataOffset = 0;
  uint32_t dataBytes = 0;
  uint32_t sampleRate = 0;
};

enum class Error : uint8_t {
  None,
  InvalidRiff,
  InvalidFormat,
  InvalidChunk,
  UnsupportedPcm,
  Io,
  SinkStart,
  SinkWrite,
};

// Supported: RIFF/WAVE, PCM format 1, mono 16-bit little-endian, 22050 Hz.
// No dynamic allocation. Does not read any PCM data beyond the data chunk.
bool inspect(Reader& reader, Header& result, Error& error);

class Player {
 public:
  enum class Response { Flat, Alarm };
  // Stock remains the default; the actual alarm WAV facade opts in to Pdm4.
  enum class Output { Stock, Pdm4 };
  explicit Player(Response response = Response::Flat, Output output = Output::Stock)
      : response_(response), output_(output) {}
  static constexpr size_t kFrames = 256;
  static constexpr size_t kPdmFactor = 4;
  static constexpr size_t kMaxOutputFrames = kFrames * kPdmFactor;
  static constexpr size_t kWorkingBytes = kFrames * 2 + kMaxOutputFrames * 2;
  size_t outputFactor() const { return output_ == Output::Pdm4 ? kPdmFactor : 1; }

  bool start(Reader& reader, Sink& sink, uint8_t volumePercent);
  // Call frequently, or in a properly synchronized dedicated audio task.
  // Does at most one DMA write attempt per call; never waits on the sink.
  // True if still playing. False if stopped or in error.
  bool pump();
  void stop();
  void setVolume(uint8_t volumePercent);
  // Exact steady-state ratio. Live changes ramp over 128 frames; initial
  // gain applies immediately. Invalid denominator mutes; clamp at unity.
  void setGain(uint16_t numerator, uint16_t denominator);
  bool playing() const { return playing_; }
  Error error() const { return error_; }
  size_t pendingFrames() const { return pending_ - submitted_; }
  static uint16_t toDacSample(int16_t input, uint8_t volumePercent);
  static uint16_t toDacSampleRatio(int16_t input, uint16_t numerator,
                                   uint16_t denominator);

 private:
  bool loadNext();
  bool fail(Error error);
  int32_t scale(int16_t sample);
  uint16_t quantizePdm(int32_t scaled);
  static uint16_t packStock(int32_t scaled) {
    return static_cast<uint16_t>((scaled + 32768) & 0xFF00);
  }

  Reader* reader_ = nullptr;
  Sink* sink_ = nullptr;
  Header header_{};
  uint32_t bytesRemaining_ = 0;
  size_t pending_ = 0;
  size_t submitted_ = 0;
  uint16_t gainNumerator_ = 100;
  uint16_t gainDenominator_ = 100;
  const Response response_;
  const Output output_;
  int32_t pdmPrevious_ = 0, pdmError_ = 0;
  uint8_t pdmZeroRun_ = 0;
  int16_t history_[4]{};
  bool rendered_ = false;
  uint16_t rampLeft_ = 0;
  int32_t gainQ16_ = 0, targetQ16_ = 0;
  bool playing_ = false;
  Error error_ = Error::None;
  uint8_t pcm_[kFrames * 2]{};
  uint16_t dac_[kMaxOutputFrames]{};
};

}  // namespace tinywav

#include "TinyPcmWav.h"

#include <string.h>

namespace tinywav {
namespace {
constexpr uint32_t kExpectedRate = 22050;
constexpr uint32_t kHeaderBytes = 12;
constexpr uint32_t kMaxChunks = 256;
constexpr uint16_t kRampFrames = 128;  // 5.8 ms at 22.05 kHz

uint16_t le16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) |
         (static_cast<uint16_t>(p[1]) << 8);
}
uint32_t le32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}
bool readExactly(Reader& reader, uint8_t* output, size_t count) {
  size_t total = 0;
  while (total < count) {
    const size_t n = reader.read(output + total, count - total);
    if (n == 0 || n > count - total) return false;
    total += n;
  }
  return true;
}
}  // namespace

bool inspect(Reader& reader, Header& result, Error& error) {
  result = Header{};
  error = Error::None;
  const uint32_t fileBytes = reader.size();
  uint8_t riff[kHeaderBytes];
  if (fileBytes < kHeaderBytes || !reader.seek(0) ||
      !readExactly(reader, riff, sizeof(riff))) {
    error = Error::InvalidRiff;
    return false;
  }
  if (memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
    error = Error::InvalidRiff;
    return false;
  }
  const uint32_t riffSize = le32(riff + 4);
  // RIFF length includes the four-byte WAVE identifier.
  if (riffSize < 4 || static_cast<uint64_t>(riffSize) + 8ULL > fileBytes) {
    error = Error::InvalidRiff;
    return false;
  }
  const uint32_t end = riffSize + 8;
  bool formatSeen = false;
  bool dataSeen = false;
  uint32_t offset = kHeaderBytes;
  for (uint32_t n = 0; n < kMaxChunks && offset < end; ++n) {
    if (end - offset < 8 || !reader.seek(offset)) {
      error = Error::InvalidChunk;
      return false;
    }
    uint8_t ch[8];
    if (!readExactly(reader, ch, sizeof(ch))) {
      error = Error::Io;
      return false;
    }
    const uint32_t length = le32(ch + 4);
    const uint64_t payload = static_cast<uint64_t>(offset) + 8ULL;
    const uint64_t next = payload + length + (length & 1U);
    if (next > end || next > fileBytes) {
      error = Error::InvalidChunk;
      return false;
    }
    if (!formatSeen && memcmp(ch, "fmt ", 4) == 0) {
      if (length < 16) {
        error = Error::InvalidFormat;
        return false;
      }
      uint8_t fmt[16];
      if (!readExactly(reader, fmt, sizeof(fmt))) {
        error = Error::Io;
        return false;
      }
      const uint16_t encoding = le16(fmt);
      const uint16_t channels = le16(fmt + 2);
      const uint32_t rate = le32(fmt + 4);
      const uint32_t byteRate = le32(fmt + 8);
      const uint16_t align = le16(fmt + 12);
      const uint16_t bits = le16(fmt + 14);
      if (encoding != 1 || channels != 1 || rate != kExpectedRate ||
          byteRate != kExpectedRate * 2 || align != 2 || bits != 16) {
        error = Error::UnsupportedPcm;
        return false;
      }
      formatSeen = true;
      result.sampleRate = rate;
    } else if (!dataSeen && memcmp(ch, "data", 4) == 0) {
      if (length == 0 || (length & 1U) != 0) {
        error = Error::InvalidFormat;
        return false;
      }
      dataSeen = true;
      result.dataOffset = static_cast<uint32_t>(payload);
      result.dataBytes = length;
    }
    offset = static_cast<uint32_t>(next);
  }
  if (offset != end) {
    error = Error::InvalidChunk;
    return false;
  }
  if (!formatSeen || !dataSeen) {
    error = Error::InvalidFormat;
    return false;
  }
  return true;
}

uint16_t Player::toDacSample(int16_t sample, uint8_t volumePercent) {
  return toDacSampleRatio(sample, volumePercent, 100);
}

uint16_t Player::toDacSampleRatio(int16_t sample, uint16_t numerator,
                                 uint16_t denominator) {
  if (!denominator) return 0x8000;
  if (numerator > denominator) numerator = denominator;
  const int32_t scaled = static_cast<int32_t>(sample) * numerator / denominator;
  // Offset BEFORE quantizing: signed division by 256 would round negative
  // samples towards zero and introduce a one-DAC-step bias around silence.
  return static_cast<uint16_t>((scaled + 32768) & 0xFF00);
}

bool Player::start(Reader& reader, Sink& sink, uint8_t volumePercent) {
  stop();
  error_ = Error::None;
  if (!inspect(reader, header_, error_)) return false;
  if (!reader.seek(header_.dataOffset)) {
    error_ = Error::Io;
    return false;
  }
  if (!sink.begin(header_.sampleRate * outputFactor())) {
    sink.end();
    error_ = Error::SinkStart;
    return false;
  }
  reader_ = &reader;
  sink_ = &sink;
  bytesRemaining_ = header_.dataBytes;
  setVolume(volumePercent);
  playing_ = true;
  return true;
}

void Player::setVolume(uint8_t volumePercent) {
  setGain(volumePercent, 100);
}

void Player::setGain(uint16_t numerator, uint16_t denominator) {
  gainDenominator_ = denominator ? denominator : 1;
  gainNumerator_ = !denominator ? 0 :
      numerator > denominator ? denominator : numerator;
  const int32_t target = (uint32_t(gainNumerator_) << 16) / gainDenominator_;
  if (!rendered_) {
    gainQ16_ = target;
    rampLeft_ = 0;
  } else if (target != targetQ16_) {
    rampLeft_ = kRampFrames;
  }
  targetQ16_ = target;
}

int32_t Player::scale(int16_t sample) {
  if (response_ == Response::Alarm) {
    // Unity-DC binomial low-pass before quantization. Tame the measured
    // treble peaks without changing the level curve or delaying controls.
    const int32_t sum = sample + 4 * history_[0] + 6 * history_[1] +
                        4 * history_[2] + history_[3];
    history_[3] = history_[2];
    history_[2] = history_[1];
    history_[1] = history_[0];
    history_[0] = sample;
    sample = static_cast<int16_t>(sum / 16);
  }
  if (!rampLeft_) {
    return static_cast<int32_t>(sample) * gainNumerator_ / gainDenominator_;
  }
  // Advance only for new PCM, never on a retry of an already packed buffer.
  gainQ16_ += (targetQ16_ - gainQ16_) / rampLeft_;
  --rampLeft_;
  return sample * gainQ16_ / 65536;
}

uint16_t Player::quantizePdm(int32_t scaled) {
  // Identical to qualified mode 9: full first-order residual feedback,
  // symmetric nearest-code rounding and hard clipping. Preserve residual
  // across isolated zeroes, but true silence must not create an idle cycle.
  if (scaled == 0) {
    if (pdmZeroRun_ < 64) ++pdmZeroRun_;
    if (pdmZeroRun_ >= 64) {
      pdmError_ = 0;
      return 0x8000;
    }
  } else {
    pdmZeroRun_ = 0;
  }
  const int32_t adjusted = scaled + pdmError_;
  int32_t q = adjusted >= 0 ? (adjusted + 128) / 256 : -((-adjusted + 128) / 256);
  if (q < -128) q = -128;
  if (q > 127) q = 127;
  pdmError_ = adjusted - q * 256;
  if (pdmError_ < -256) pdmError_ = -256;
  if (pdmError_ > 256) pdmError_ = 256;
  return static_cast<uint16_t>((q + 128) * 256);
}

bool Player::fail(Error code) {
  stop();
  error_ = code;
  return false;
}

bool Player::loadNext() {
  if (bytesRemaining_ == 0) {
    // Loop only the PCM payload; don't feed RIFF headers into DAC.
    if (!reader_->seek(header_.dataOffset)) return fail(Error::Io);
    bytesRemaining_ = header_.dataBytes;
  }
  const size_t request = bytesRemaining_ < sizeof(pcm_)
                             ? static_cast<size_t>(bytesRemaining_)
                             : sizeof(pcm_);
  if (!readExactly(*reader_, pcm_, request)) return fail(Error::Io);
  bytesRemaining_ -= static_cast<uint32_t>(request);
  pending_ = request / 2;
  // DMA consumes pairs. The alarm has 824951 frames: pair the last sample
  // with the next loop's first, without padding or dropping either sample.
  static_assert(kFrames % 2 == 0, "DMA blocks must contain whole pairs");
  if (pending_ % 2 != 0) {
    if (!reader_->seek(header_.dataOffset) ||
        !readExactly(*reader_, pcm_ + request, 2)) return fail(Error::Io);
    bytesRemaining_ = header_.dataBytes - 2;
    ++pending_;
  }
  submitted_ = 0;
  const size_t inputFrames = pending_;
  for (size_t i = 0; i < inputFrames; ++i) {
    const int32_t scaled = scale(static_cast<int16_t>(
        static_cast<uint16_t>(pcm_[2 * i]) |
        (static_cast<uint16_t>(pcm_[2 * i + 1]) << 8)));
    if (output_ == Output::Pdm4) {
      // Four linearly interpolated output samples per source sample. State
      // crosses SD blocks and the loop seam, not a fresh playback.
      for (int32_t j = 1; j <= 4; ++j) {
        const int32_t value = (pdmPrevious_ * (4 - j) + scaled * j) / 4;
        dac_[kPdmFactor * i + static_cast<size_t>(j - 1)] = quantizePdm(value);
      }
      pdmPrevious_ = scaled;
    } else {
      dac_[i] = packStock(scaled);
    }
  }
  pending_ = inputFrames * outputFactor();
  rendered_ = true;
  sink_->prepare(dac_, pending_);
  return true;
}

bool Player::pump() {
  if (!playing_) return false;
  if (submitted_ == pending_ && !loadNext()) return false;
  const size_t needed = pending_ - submitted_;
  const size_t wrote = sink_->write(dac_ + submitted_, needed);
  if (wrote > needed || !sink_->healthy()) return fail(Error::SinkWrite);
  submitted_ += wrote;
  return true;
}

void Player::stop() {
  if (sink_) sink_->end();
  reader_ = nullptr;
  sink_ = nullptr;
  playing_ = false;
  rendered_ = false;
  pdmPrevious_ = pdmError_ = 0;
  pdmZeroRun_ = 0;
  memset(history_, 0, sizeof(history_));
  rampLeft_ = 0;
  bytesRemaining_ = 0;
  pending_ = 0;
  submitted_ = 0;
  header_ = Header{};
}
}  // namespace tinywav

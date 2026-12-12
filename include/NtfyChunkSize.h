#pragma once
#include <cstdint>

// Separate tiny framing state: never use the JSON record buffer for a chunk
// size, because a JSON line may span multiple HTTP chunks/TCP fragments.
class NtfyChunkSize {
 public:
  enum class Result { More, Complete, Invalid };
  void reset() { value_=0; length_=0; digits_=extension_=cr_=false; }
  Result feed(uint8_t c, uint32_t& size) {
    if (++length_>1536) return Result::Invalid;
    if (c=='\n') {
      if (!digits_) return Result::Invalid;
      size=value_; reset(); return Result::Complete;
    }
    if (cr_) return Result::Invalid;
    if (c=='\r') { cr_=true; return Result::More; }
    if (extension_) return c>=32 && c<127 ? Result::More : Result::Invalid;
    if (c==';') {
      if (!digits_) return Result::Invalid;
      extension_=true; return Result::More;
    }
    uint32_t digit;
    if (c>='0' && c<='9') digit=c-'0';
    else if (c>='a' && c<='f') digit=c-'a'+10;
    else if (c>='A' && c<='F') digit=c-'A'+10;
    else return Result::Invalid;
    if (value_>(0xFFFFFFF0UL-digit)/16) return Result::Invalid;
    value_=value_*16+digit; digits_=true; return Result::More;
  }
 private:
  uint32_t value_=0;
  uint16_t length_=0;
  bool digits_=false, extension_=false, cr_=false;
};

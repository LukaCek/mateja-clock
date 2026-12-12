#pragma once
struct SdArbiter {
  struct Guard {
    explicit Guard(int) {}
    operator bool() const { return true; }
  };
};

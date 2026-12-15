#pragma once
struct SdArbiter {
  struct Guard {
    explicit Guard(int = 0) {}
    operator bool() const { return true; }
  };
};

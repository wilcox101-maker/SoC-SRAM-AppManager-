// AppArena.h: a private heap for the app on top of the stack (design Part C).
//
// One fixed block of SRAM, set aside once at boot, becomes a fresh o1heap for
// each app and is dropped whole when the app exits, so one app's fragments or
// leaks can't reach the next. o1heap (MIT, pinned in third_party/o1heap):
// an instance "can be discarded without any de-initialization procedures"
// (o1heap.h, o1heapInit docs). Its README gives the worst-case memory needed
// for peak use M and largest request n as H = 2*M*(1 + ceil(log2 n)),
// which worstCaseBytes() computes so a manifest can be checked by maths.
//
// Only memory the app takes from the arena is isolated. Plain malloc/new in
// libraries still use the global heap; LeakMonitor watches that.
#pragma once

#include <cstddef>
#include <cstdint>

struct O1HeapInstance;

namespace appmgr {

struct ArenaStats {
  size_t capacity = 0;      // usable bytes after o1heap's own header
  size_t allocated = 0;     // bytes in use now (incl. o1heap rounding)
  size_t peakAllocated = 0;
  size_t peakRequest = 0;
  uint64_t oomCount = 0;
};

struct ArenaEndReport {
  const char* app = nullptr;
  ArenaStats stats;
  bool leftAllocated = false;  // app exited still holding arena memory
  bool corrupt = false;        // o1heap invariants failed
};

class AppArena {
 public:
  // `base` must stay valid for the program's life and be aligned to
  // 2*sizeof(void*). Typically a static buffer (see design Part A).
  AppArena(void* base, size_t bytes);

  bool begin(const char* appName);  // fresh heap; false if already in use
  ArenaEndReport end();             // drop the heap whatever it holds

  void* allocate(size_t bytes);
  void free(void* p);

  bool active() const { return heap_ != nullptr; }
  size_t bytes() const { return bytes_; }
  ArenaStats stats() const;

  // H = 2*M*(1 + ceil(log2 n)) from the o1heap README.
  static size_t worstCaseBytes(size_t peakUse, size_t largestRequest);

 private:
  void* base_;
  size_t bytes_;
  O1HeapInstance* heap_ = nullptr;
  const char* app_ = nullptr;
};

}  // namespace appmgr

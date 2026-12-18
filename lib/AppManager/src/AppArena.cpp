#include "AppArena.h"

#include "third_party/o1heap/o1heap.h"

namespace appmgr {

AppArena::AppArena(void* base, size_t bytes) : base_(base), bytes_(bytes) {}

bool AppArena::begin(const char* appName) {
  if (heap_ != nullptr) return false;
  heap_ = o1heapInit(base_, bytes_);
  app_ = appName;
  return heap_ != nullptr;
}

ArenaEndReport AppArena::end() {
  ArenaEndReport r;
  r.app = app_;
  if (heap_ == nullptr) return r;
  r.stats = stats();
  r.leftAllocated = r.stats.allocated != 0;
  r.corrupt = !o1heapDoInvariantsHold(heap_);
  heap_ = nullptr;  // discarded whole; o1heap needs no teardown
  app_ = nullptr;
  return r;
}

void* AppArena::allocate(size_t bytes) {
  return heap_ != nullptr ? o1heapAllocate(heap_, bytes) : nullptr;
}

void AppArena::free(void* p) {
  if (heap_ != nullptr && p != nullptr) o1heapFree(heap_, p);
}

ArenaStats AppArena::stats() const {
  ArenaStats s;
  if (heap_ == nullptr) return s;
  const O1HeapDiagnostics d = o1heapGetDiagnostics(heap_);
  s.capacity = d.capacity;
  s.allocated = d.allocated;
  s.peakAllocated = d.peak_allocated;
  s.peakRequest = d.peak_request_size;
  s.oomCount = d.oom_count;
  return s;
}

size_t AppArena::worstCaseBytes(size_t peakUse, size_t largestRequest) {
  size_t log2n = 0;  // ceil(log2 n)
  while ((static_cast<size_t>(1) << log2n) < largestRequest) ++log2n;
  return 2 * peakUse * (1 + log2n);
}

}  // namespace appmgr

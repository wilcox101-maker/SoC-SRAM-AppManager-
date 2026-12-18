#include "Telemetry.h"

#include <cstring>

namespace appmgr {

namespace {
constexpr uint32_t kMagic = 0x414D5445u;  // "AMTE"
constexpr uint32_t kVersion = 1;
}  // namespace

const char* toString(EventKind k) {
  switch (k) {
    case EventKind::None: return "none";
    case EventKind::AllocFailed: return "alloc-failed";
    case EventKind::Session: return "session";
    case EventKind::Refused: return "refused";
    case EventKind::Boot: return "boot";
  }
  return "?";
}

size_t Telemetry::onBoot(ResetCause cause, BootMode mode, uint8_t badBoots) {
  size_t kept = 0;
  const bool fresh = cause == ResetCause::PowerOn || cause == ResetCause::External ||
                     ring_.magic != kMagic || ring_.version != kVersion;
  if (fresh) {
    std::memset(&ring_, 0, sizeof ring_);
    ring_.magic = kMagic;
    ring_.version = kVersion;
  } else {
    forEachSince(0, [&](const TelemetryEvent&) { ++kept; });
  }
  depth_ = 0;
  monitorDepth_ = 0;
  current_ = nullptr;
  bootSeq_ = ring_.nextSeq;
  locked(EventKind::Boot, static_cast<uint32_t>(cause), static_cast<uint32_t>(mode), badBoots, nullptr);
  return kept;
}

void Telemetry::refused(const App* app, LaunchResult r, Rung rung) {
  locked(EventKind::Refused, static_cast<uint32_t>(r), static_cast<uint32_t>(rung), 0,
       app != nullptr ? app->name() : nullptr);
}

void Telemetry::beforeStart(const App& app) {
  if (depth_ >= kMaxDepth) return;
  char* n = names_[depth_];
  std::strncpy(n, app.name(), TelemetryEvent::kNameBytes - 1);
  n[TelemetryEvent::kNameBytes - 1] = '\0';
  startMs_[depth_] = probe_.nowMs();
  ++depth_;
  // Home (depth 1) runs forever, so its low-water mark is the boot one; the
  // monitor goes to the first app above it.
  if (depth_ > 1 && monitorDepth_ == 0 && probe_.startLowWater()) monitorDepth_ = depth_;
  current_ = n;
}

void Telemetry::afterStop(const App&) {
  if (depth_ == 0) return;
  const size_t level = depth_;
  uint32_t low = 0;
  if (monitorDepth_ == level) {
    low = static_cast<uint32_t>(probe_.lowWater());
    probe_.stopLowWater();
    monitorDepth_ = 0;
  }
  locked(EventKind::Session, low, probe_.stackHighWater(), probe_.nowMs() - startMs_[level - 1], names_[level - 1]);
  --depth_;
  current_ = depth_ > 0 ? names_[depth_ - 1] : nullptr;
}

}  // namespace appmgr

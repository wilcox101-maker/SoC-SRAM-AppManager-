#include "Recovery.h"

#include <cstring>

namespace appmgr {

namespace {

constexpr uint32_t kMagic = 0x414D5246u;  // "AMRF"
constexpr uint8_t kVersion = 1;

// FNV-1a over everything before `check`.
uint32_t checkValue(const RecoveryRecord& r) {
  const auto* p = reinterpret_cast<const uint8_t*>(&r);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(RecoveryRecord, check); ++i) {
    h ^= p[i];
    h *= 16777619u;
  }
  return h;
}

bool copyName(char (&dst)[RecoveryRecord::kNameBytes], const char* src) {
  if (src == nullptr) {
    dst[0] = '\0';
    return true;
  }
  const size_t n = std::strlen(src);
  if (n >= RecoveryRecord::kNameBytes) return false;
  std::memcpy(dst, src, n + 1);
  return true;
}

bool badCause(ResetCause c) {
  switch (c) {
    case ResetCause::Panic:
    case ResetCause::Watchdog:
    case ResetCause::Brownout:
    case ResetCause::Other:
      return true;
    default:
      return false;
  }
}

}  // namespace

const char* toString(ResetCause c) {
  switch (c) {
    case ResetCause::PowerOn: return "power-on";
    case ResetCause::External: return "external";
    case ResetCause::Software: return "software";
    case ResetCause::DeepSleep: return "deep-sleep";
    case ResetCause::Panic: return "panic";
    case ResetCause::Watchdog: return "watchdog";
    case ResetCause::Brownout: return "brownout";
    case ResetCause::Other: return "other";
  }
  return "?";
}

const char* toString(RestartReason r) {
  switch (r) {
    case RestartReason::None: return "none";
    case RestartReason::LaunchNeedsRestart: return "launch-needs-restart";
    case RestartReason::LeakSlack: return "leak-slack";
    case RestartReason::User: return "user";
  }
  return "?";
}

const char* toString(BootMode m) {
  switch (m) {
    case BootMode::Normal: return "normal";
    case BootMode::Resumed: return "resumed";
    case BootMode::SafeMode: return "safe-mode";
  }
  return "?";
}

const char* toString(Rung r) {
  switch (r) {
    case Rung::Launched: return "launched";
    case Rung::ReleasedBanks: return "released-banks";
    case Rung::UnwoundToHome: return "unwound-to-home";
    case Rung::RestartRequested: return "restart-requested";
    case Rung::Refused: return "refused";
  }
  return "?";
}

Recovery::Recovery(RecoveryRecord& record, Restarter& restarter, RecoveryConfig c)
    : rec_(record), restarter_(restarter), cfg_(c) {}

bool Recovery::valid(const RecoveryRecord& r) {
  return r.magic == kMagic && r.version == kVersion && r.check == checkValue(r) &&
         r.reason <= static_cast<uint8_t>(RestartReason::User) &&
         std::memchr(r.pendingApp, '\0', RecoveryRecord::kNameBytes) != nullptr;
}

void Recovery::save() {
  rec_.magic = kMagic;
  rec_.version = kVersion;
  rec_.reserved = 0;
  rec_.check = checkValue(rec_);
}

BootMode Recovery::onBoot(ResetCause cause) {
  cause_ = cause;
  // RTC memory is garbage after power-on; after an external reset a person
  // wants a clean start (and a stale pending app could survive a reflash).
  if (cause == ResetCause::PowerOn || cause == ResetCause::External || !valid(rec_)) {
    std::memset(&rec_, 0, sizeof rec_);
  }
  reason_ = static_cast<RestartReason>(rec_.reason);
  std::memcpy(pending_, rec_.pendingApp, sizeof pending_);
  pending_[sizeof pending_ - 1] = '\0';
  badBoots_ = rec_.badBoots;

  const bool ours = cause == ResetCause::Software && reason_ != RestartReason::None;
  if (!ours) {
    // Not a restart we asked for: drop any stale request.
    reason_ = RestartReason::None;
    pending_[0] = '\0';
  }
  if (badCause(cause) || (cause == ResetCause::Software && !ours)) {
    if (badBoots_ < 255) ++badBoots_;
  }

  if (badBoots_ >= cfg_.safeModeAfter) {
    mode_ = BootMode::SafeMode;
    pending_[0] = '\0';
  } else {
    mode_ = ours ? BootMode::Resumed : BootMode::Normal;
  }
  if (mode_ == BootMode::Resumed && reason_ == RestartReason::LaunchNeedsRestart) {
    std::memcpy(resumedFor_, pending_, sizeof resumedFor_);
  } else {
    resumedFor_[0] = '\0';
  }

  // The request is used up; the count stays until this boot is stable.
  rec_.badBoots = badBoots_;
  rec_.reason = 0;
  std::memset(rec_.pendingApp, 0, sizeof rec_.pendingApp);
  save();
  stable_ = false;
  return mode_;
}

void Recovery::tick(uint32_t uptimeMs) {
  if (stable_ || uptimeMs < cfg_.stableAfterMs) return;
  stable_ = true;
  badBoots_ = 0;
  rec_.badBoots = 0;
  save();
}

bool Recovery::resumedFor(const char* app) const {
  return app != nullptr && resumedFor_[0] != '\0' && std::strcmp(resumedFor_, app) == 0;
}

bool Recovery::requestRestart(RestartReason reason, const char* app) {
  if (reason == RestartReason::None) return false;
  if (reason == RestartReason::LaunchNeedsRestart && resumedFor(app)) return false;  // no loops
  char name[RecoveryRecord::kNameBytes] = {};
  if (!copyName(name, app)) return false;
  rec_.reason = static_cast<uint8_t>(reason);
  std::memcpy(rec_.pendingApp, name, sizeof name);
  save();
  restarter_.restart();
  return true;
}

LadderOutcome RecoveryLadder::launch(App* app) {
  LadderOutcome out;
  LaunchResult r = apps_.push(app);
  out.first = out.last = r;
  if (r == LaunchResult::Ok) return out;
  out.rung = Rung::Refused;
  if (r == LaunchResult::NullApp) return out;

  // Some refusals no rung can fix: say so now instead of restarting for nothing.
  const AppManifest m = app->manifest();
  if (m.arenaBytes > apps_.arenaCapacity()) return out;  // rung 6 territory
  if ((m.needsWifi || m.needsBle) && !apps_.hasRadios()) return out;

  // Rung 2: give reservable banks back to the heap. One way until restart, so
  // only for a refusal that more heap can fix: the guard said no, or a radio
  // would not come up. A full stack or an arena held by a suspended app is
  // rung 3's job; spending the bank on it would lose it for nothing.
  const bool heapCanFix = r == LaunchResult::Refused || r == LaunchResult::RadioUnavailable;
  if (heapCanFix && banks_ != nullptr && banks_->releaseBanks()) {
    out.last = r = apps_.push(app);
    if (r == LaunchResult::Ok) {
      out.rung = Rung::ReleasedBanks;
      return out;
    }
  }

  // Rung 3: stop everything above home. Popping releases each app's radios
  // and arena, in AppManager::pop order.
  if (apps_.depth() > 1) {
    while (apps_.depth() > 1) apps_.pop();
    out.last = r = apps_.push(app);
    if (r == LaunchResult::Ok) {
      out.rung = Rung::UnwoundToHome;
      return out;
    }
  }

  // Rung 4: restart clean and try once more. Never from safe mode, never twice
  // for the same app (requestRestart checks).
  if (recovery_.mode() != BootMode::SafeMode &&
      recovery_.requestRestart(RestartReason::LaunchNeedsRestart, app->name())) {
    out.rung = Rung::RestartRequested;
  }
  return out;
}

}  // namespace appmgr

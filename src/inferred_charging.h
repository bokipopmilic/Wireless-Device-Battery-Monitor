#pragma once
// Pure, portable heuristic tracker for devices (such as generic Bluetooth headsets)
// that expose a battery percentage but no hardware charging flag.
// No HID access, Windows dependencies, timers or disk/network writes.
#include "devices.h"

#include <algorithm>
#include <cstdint>

namespace inferred_charging {

constexpr int kWindowOptions[] = { 60, 120, 180 };
constexpr int kWindowOptionCount = sizeof(kWindowOptions) / sizeof(kWindowOptions[0]);
constexpr int kDefaultWindowSec = 120;
constexpr int kMinWindowSec = 60;
constexpr int kMaxWindowSec = 600;
constexpr int kDefaultMinRises = 2;
constexpr int kDefaultStaleTimeoutSec = 900;
constexpr int kDefaultNotifyCooldownSec = 180;

struct Config {
    bool enabled = true;
    int windowSec = kDefaultWindowSec;
    int minConsecutiveRises = kDefaultMinRises;
    int staleTimeoutSec = kDefaultStaleTimeoutSec;
    int notifyCooldownSec = kDefaultNotifyCooldownSec;
};

enum class Event { None, StartedCharging, DisconnectedWhileCharging };

struct State {
    bool inferredCharging = false;
    int lastPercent = -1;
    int64_t lastSampleAt = 0;
    int baselinePercent = -1;
    int64_t firstRiseAt = 0;
    int64_t lastRiseAt = 0;
    int consecutiveRises = 0;
    bool startedNotified = false;
    int64_t lastStartNotifyAt = 0;
    int64_t lastDisconnectNotifyAt = 0;
};

inline int ClampWindowSec(int sec) {
    return std::clamp(sec, kMinWindowSec, kMaxWindowSec);
}

inline void ResetCandidate(State& st) {
    st.inferredCharging = false;
    st.startedNotified = false;
    st.baselinePercent = -1;
    st.firstRiseAt = 0;
    st.lastRiseAt = 0;
    st.consecutiveRises = 0;
}

inline Event ObserveDisconnect(State& st, int64_t nowSec, const Config& cfg) {
    const bool wasCharging = cfg.enabled && st.inferredCharging && st.lastPercent >= 0 && st.lastPercent < 100;
    ResetCandidate(st);
    st.lastPercent = -1;
    st.lastSampleAt = nowSec;
    if (wasCharging &&
        (cfg.notifyCooldownSec <= 0 || st.lastDisconnectNotifyAt <= 0 ||
         (nowSec - st.lastDisconnectNotifyAt) >= cfg.notifyCooldownSec)) {
        st.lastDisconnectNotifyAt = nowSec;
        return Event::DisconnectedWhileCharging;
    }
    return Event::None;
}

inline Event Observe(State& st, const DeviceStatus& s, int64_t nowSec, const Config& cfg) {
    if (!cfg.enabled) {
        ResetCandidate(st);
        return Event::None;
    }
    if (!s.connected) {
        return ObserveDisconnect(st, nowSec, cfg);
    }
    if (s.asleep || s.percent < 0 || s.percent > 100) {
        return Event::None;
    }
    if (s.charging || s.full) {
        ResetCandidate(st);
        st.lastPercent = s.percent;
        st.lastSampleAt = nowSec;
        return Event::None;
    }
    if (st.lastPercent < 0) {
        st.lastPercent = s.percent;
        st.lastSampleAt = nowSec;
        return Event::None;
    }
    if (!st.inferredCharging && st.lastSampleAt > 0 && cfg.staleTimeoutSec > 0 &&
        (nowSec - st.lastSampleAt) > cfg.staleTimeoutSec) {
        ResetCandidate(st);
    }
    if (s.percent < st.lastPercent) {
        ResetCandidate(st);
        st.lastPercent = s.percent;
        st.lastSampleAt = nowSec;
        return Event::None;
    }

    auto enterCharging = [&]() -> Event {
        st.inferredCharging = true;
        if (!st.startedNotified &&
            (cfg.notifyCooldownSec <= 0 || st.lastStartNotifyAt <= 0 ||
             (nowSec - st.lastStartNotifyAt) >= cfg.notifyCooldownSec)) {
            st.startedNotified = true;
            st.lastStartNotifyAt = nowSec;
            return Event::StartedCharging;
        }
        return Event::None;
    };

    const int minRises = std::max(1, cfg.minConsecutiveRises);
    const int win = ClampWindowSec(cfg.windowSec);

    if (s.percent > st.lastPercent) {
        if (st.consecutiveRises == 0) {
            st.baselinePercent = st.lastPercent;
            st.firstRiseAt = nowSec;
        }
        ++st.consecutiveRises;
        st.lastRiseAt = nowSec;
        st.lastPercent = s.percent;
        st.lastSampleAt = nowSec;
        if (!st.inferredCharging &&
            (st.consecutiveRises >= minRises ||
             (st.firstRiseAt > 0 && (nowSec - st.firstRiseAt) >= win))) {
            return enterCharging();
        }
        return Event::None;
    }

    // Flat reading (s.percent == st.lastPercent)
    st.lastSampleAt = nowSec;
    if (st.inferredCharging) {
        if (s.percent < 100 && cfg.staleTimeoutSec > 0 && st.lastRiseAt > 0 &&
            (nowSec - st.lastRiseAt) >= cfg.staleTimeoutSec) {
            ResetCandidate(st);
        }
        return Event::None;
    }
    if (st.consecutiveRises > 0 && st.firstRiseAt > 0 && (nowSec - st.firstRiseAt) >= win) {
        return enterCharging();
    }
    return Event::None;
}

}  // namespace inferred_charging

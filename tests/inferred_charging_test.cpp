// Standalone portable unit tests for inferred_charging.h; no real hardware or Win32 needed.
#include "../src/inferred_charging.h"

#include <cassert>
#include <cstdio>

int main() {
    using namespace inferred_charging;

    auto make = [](int pct, bool connected = true, bool charging = false, bool full = false) {
        DeviceStatus s;
        s.key = L"bt:ls220";
        s.name = L"LS-220";
        s.kind = DeviceKind::Headset;
        s.percent = pct;
        s.connected = connected;
        s.charging = charging;
        s.full = full;
        return s;
    };

    // 1. Single bounce/jitter followed by drop must NOT trigger charging.
    {
        State st;
        Config cfg;
        assert(Observe(st, make(50), 1000, cfg) == Event::None);
        assert(Observe(st, make(51), 1030, cfg) == Event::None);  // 1st rise only
        assert(!st.inferredCharging);
        assert(Observe(st, make(50), 1060, cfg) == Event::None);  // drop resets candidate
        assert(!st.inferredCharging);
        assert(st.consecutiveRises == 0);
    }

    // 2. Two consecutive rises (>= minConsecutiveRises) confirm charging and emit StartedCharging once.
    {
        State st;
        Config cfg;
        assert(Observe(st, make(40), 1000, cfg) == Event::None);
        assert(Observe(st, make(42), 1030, cfg) == Event::None);
        assert(Observe(st, make(45), 1060, cfg) == Event::StartedCharging);
        assert(st.inferredCharging);
        // Further rises while already charging do not re-notify.
        assert(Observe(st, make(50), 1090, cfg) == Event::None);
        assert(st.inferredCharging);
    }

    // 3. Single sustained rise held for configured windowSec (60, 120, 180) confirms charging.
    for (int win : kWindowOptions) {
        State st;
        Config cfg;
        cfg.windowSec = win;
        assert(Observe(st, make(30), 1000, cfg) == Event::None);
        assert(Observe(st, make(35), 1010, cfg) == Event::None);  // rise begins at 1010
        assert(!st.inferredCharging);
        assert(Observe(st, make(35), 1010 + win - 1, cfg) == Event::None);
        assert(!st.inferredCharging);
        assert(Observe(st, make(35), 1010 + win, cfg) == Event::StartedCharging);
        assert(st.inferredCharging);
    }

    // 4. Drop resets active inferred charging without emitting a cable disconnect warning.
    {
        State st;
        Config cfg;
        Observe(st, make(40), 1000, cfg);
        Observe(st, make(42), 1030, cfg);
        assert(Observe(st, make(45), 1060, cfg) == Event::StartedCharging);
        assert(Observe(st, make(44), 1120, cfg) == Event::None);
        assert(!st.inferredCharging);
    }

    // 5. Disconnect (connected=false) while inferred charging < 100% emits DisconnectedWhileCharging.
    {
        State st;
        Config cfg;
        Observe(st, make(40), 1000, cfg);
        Observe(st, make(45), 1030, cfg);
        assert(Observe(st, make(50), 1060, cfg) == Event::StartedCharging);
        assert(Observe(st, make(50, false), 1090, cfg) == Event::DisconnectedWhileCharging);
        assert(!st.inferredCharging);
        assert(st.lastPercent == -1);
    }

    // 6. ObserveDisconnect for disappeared device + cooldown against spam on loose cable.
    {
        State st;
        Config cfg;
        cfg.notifyCooldownSec = 180;
        Observe(st, make(20), 1000, cfg);
        Observe(st, make(25), 1030, cfg);
        assert(Observe(st, make(30), 1060, cfg) == Event::StartedCharging);
        assert(ObserveDisconnect(st, 1100, cfg) == Event::DisconnectedWhileCharging);
        // Reconnect and quickly infer charging again, then disconnect within cooldown (180 s).
        Observe(st, make(30), 1120, cfg);
        Observe(st, make(35), 1140, cfg);
        // Start notification is also still in cooldown (1140 - 1060 < 180), but state enters charging.
        assert(Observe(st, make(40), 1160, cfg) == Event::None);
        assert(st.inferredCharging);
        // Disconnect at 1200 (only 100 s since 1100): suppressed by cooldown.
        assert(ObserveDisconnect(st, 1200, cfg) == Event::None);
        // Reconnect, infer charging again, disconnect after cooldown (1300 - 1100 >= 180): fires!
        Observe(st, make(40), 1220, cfg);
        Observe(st, make(45), 1240, cfg);
        assert(Observe(st, make(50), 1260, cfg) == Event::StartedCharging);
        assert(ObserveDisconnect(st, 1300, cfg) == Event::DisconnectedWhileCharging);
    }

    // 7. Disconnect at 100% does NOT warn about cable.
    {
        State st;
        Config cfg;
        Observe(st, make(90), 1000, cfg);
        Observe(st, make(95), 1030, cfg);
        assert(Observe(st, make(100), 1060, cfg) == Event::StartedCharging);
        assert(ObserveDisconnect(st, 1090, cfg) == Event::None);
    }

    // 8. Hardware charging flag overrides and resets inferred state.
    {
        State st;
        Config cfg;
        Observe(st, make(40), 1000, cfg);
        Observe(st, make(45), 1030, cfg);
        assert(Observe(st, make(50), 1060, cfg) == Event::StartedCharging);
        assert(Observe(st, make(55, true, true), 1090, cfg) == Event::None);
        assert(!st.inferredCharging);
        // Disconnecting after hardware flag took over does not emit inferred cable alert.
        assert(ObserveDisconnect(st, 1120, cfg) == Event::None);
    }

    // 9. Disabled config never infers charging or emits events.
    {
        State st;
        Config cfg;
        cfg.enabled = false;
        assert(Observe(st, make(40), 1000, cfg) == Event::None);
        assert(Observe(st, make(45), 1030, cfg) == Event::None);
        assert(Observe(st, make(50), 1060, cfg) == Event::None);
        assert(!st.inferredCharging);
        assert(ObserveDisconnect(st, 1090, cfg) == Event::None);
    }

    // 10. ClampWindowSec bounds check.
    assert(ClampWindowSec(10) == kMinWindowSec);
    assert(ClampWindowSec(120) == 120);
    assert(ClampWindowSec(9999) == kMaxWindowSec);

    std::puts("Inferred charging tracker tests passed");
    return 0;
}

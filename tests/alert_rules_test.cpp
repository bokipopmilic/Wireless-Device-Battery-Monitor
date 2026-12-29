// Standalone portable policy tests; no real wireless device required.
#include "../src/alert_rules.h"

#include <cassert>
#include <cstdio>
#include <map>

int main() {
    using namespace alerts;
    std::map<std::wstring, int> prefs;
    const std::wstring mouse = L"mouse:key";
    const std::wstring headset = L"headset:key";
    assert(EffectiveThreshold(prefs, mouse) == 15);
    assert(OverrideFor(prefs, mouse) == kUseDefault);
    prefs[mouse] = 30;
    prefs[headset] = kDisabled;
    assert(EffectiveThreshold(prefs, mouse) == 30);
    assert(EffectiveThreshold(prefs, headset) == kDisabled);
    assert(EffectiveThreshold(prefs, L"other:key") == 15);
    // The global default only applies without an override.
    assert(EffectiveThreshold(prefs, L"other:key", 25) == 25);
    assert(EffectiveThreshold(prefs, L"other:key", kDisabled) == kDisabled);
    assert(EffectiveThreshold(prefs, mouse, 25) == 30);
    assert(EffectiveThreshold(prefs, headset, 25) == kDisabled);
    assert(ValidOverride(kDisabled));
    for (int n : kThresholds) assert(ValidOverride(n));
    assert(!ValidOverride(0) && !ValidOverride(51) && !ValidOverride(kUseDefault));

    DeviceStatus s;
    s.key = mouse;
    s.percent = 21;
    bool warned = false;
    assert(!ShouldNotify(s, 20, warned));
    s.percent = 20;
    assert(ShouldNotify(s, 20, warned));
    assert(warned);
    assert(!ShouldNotify(s, 20, warned));  // same reading must not notify again
    s.percent = 25;
    assert(!ShouldNotify(s, 20, warned));  // hysteresis prevents flapping
    s.percent = -1;
    assert(!ShouldNotify(s, 20, warned));
    assert(warned);                        // unknown reading preserves latch
    s.percent = 10;
    assert(!ShouldNotify(s, 20, warned));  // returning from unknown is not a new alert
    s.asleep = true;
    assert(!ShouldNotify(s, 20, warned));
    s.asleep = false;
    s.connected = false;
    assert(!ShouldNotify(s, 20, warned));
    s.connected = true;
    assert(!ShouldNotify(s, 20, warned));
    s.percent = 31;
    assert(!ShouldNotify(s, 20, warned));  // armed again only > threshold + 10
    assert(!warned);
    s.percent = 19;
    assert(ShouldNotify(s, 20, warned));

    s.charging = true;
    assert(!ShouldNotify(s, 20, warned));
    assert(!warned);
    s.charging = false;
    assert(ShouldNotify(s, 20, warned));

    assert(!ShouldNotify(s, kDisabled, warned));
    assert(!warned);
    assert(ShouldNotify(s, 20, warned));   // re-enabled: new low battery alert
    s.percent = 105;
    warned = false;
    assert(!ShouldNotify(s, 20, warned));  // invalid data never alerts
    s.percent = 0;
    assert(ShouldNotify(s, 20, warned));   // 0% is a valid critical reading
    DeviceStatus headphones;
    headphones.key = headset;
    headphones.percent = 9;
    bool secondWarned = false;
    assert(ShouldNotify(headphones, 15, secondWarned));
    assert(!ShouldNotify(headphones, 15, secondWarned));
    assert(warned);                        // the mouse and headphones have independent latches

    // charge limit ("unplug at 80%")
    {
        DeviceStatus c;
        c.key = L"logi:mouse";
        c.charging = true;
        bool limitWarned = false;
        c.percent = 81;
        assert(ShouldNotifyChargeLimit(c, 80, 78, limitWarned) && limitWarned);   // crossed while seen
        c.percent = 83;
        assert(!ShouldNotifyChargeLimit(c, 80, 81, limitWarned));                 // once per charge
        c.charging = false;
        assert(!ShouldNotifyChargeLimit(c, 80, 83, limitWarned) && !limitWarned); // unplugged: re-armed
        c.charging = true;
        c.percent = 90;
        assert(!ShouldNotifyChargeLimit(c, 80, -1, limitWarned));                 // no earlier reading: silent
        assert(!ShouldNotifyChargeLimit(c, 80, 85, limitWarned));                 // already above when seen
        c.percent = 100;
        assert(!ShouldNotifyChargeLimit(c, 80, 75, limitWarned));                 // straight to full
        c.percent = 86;
        assert(!ShouldNotifyChargeLimit(c, 0, 84, limitWarned));                  // off
        assert(ShouldNotifyChargeLimit(c, 85, 84, limitWarned));                  // other limit
        c.asleep = true;
        limitWarned = false;
        assert(!ShouldNotifyChargeLimit(c, 85, 84, limitWarned));                 // stale reading
    }

    {   // Tiered low-battery alerts (PR #3946)
        DeviceStatus d;
        LowLatch l;
        auto at = [&](int pct, int threshold = 20, bool tiers = true) { d.percent = pct; return EvaluateLow(d, threshold, l, tiers); };
        assert(at(50) == LowAlert::None);
        assert(at(20) == LowAlert::Low);
        assert(at(19) == LowAlert::None);
        assert(at(10) == LowAlert::Critical);
        assert(at(9) == LowAlert::None);
        assert(at(5) == LowAlert::Emergency);
        assert(at(4) == LowAlert::None);
        assert(at(31) == LowAlert::None);   // recovered past threshold + 10: re-armed
        assert(at(3) == LowAlert::Emergency);  // a drop straight to 3% says the most urgent thing once
        assert(at(10) == LowAlert::None && at(20) == LowAlert::None);
        l = {};
        assert(at(10, 10) == LowAlert::Low);   // threshold 10: no separate critical step
        assert(at(5, 10) == LowAlert::Emergency);
        l = {};
        assert(at(5, 20, false) == LowAlert::Low && at(4, 20, false) == LowAlert::None);  // tiers off
        l = {};
        d.charging = true;
        assert(at(5) == LowAlert::None);
        d.charging = false;
        d.asleep = true;
        assert(at(5) == LowAlert::None);
        d.asleep = false;
        assert(at(5, kDisabled) == LowAlert::None);
    }
    {   // "Fully charged" (PR #3946)
        DeviceStatus d;
        d.charging = true;
        bool warned = false;
        d.percent = 100;
        assert(!ShouldNotifyCharged(d, -1, warned) && warned);   // already full when first seen
        d.charging = false; d.percent = 99;
        assert(!ShouldNotifyCharged(d, 100, warned) && !warned);  // unplugged: re-armed
        d.charging = true; d.percent = 98;
        assert(!ShouldNotifyCharged(d, 99, warned));
        d.percent = 100;
        assert(ShouldNotifyCharged(d, 98, warned));
        assert(!ShouldNotifyCharged(d, 100, warned));             // once per charge
        d.charging = false; d.percent = 95;
        ShouldNotifyCharged(d, 100, warned);
        d.charging = true; d.full = true; d.percent = 96;
        assert(ShouldNotifyCharged(d, 95, warned));               // the device's own full flag counts
        d.full = false; d.charging = false; d.percent = 90;
        ShouldNotifyCharged(d, 96, warned);
        d.charging = true; d.percent = 100; d.asleep = true;
        assert(!ShouldNotifyCharged(d, 99, warned));              // stale reading
    }
    {   // Cooldowns: 15% low alert (600 s) and independent 5% emergency alert (180 s)
        DeviceStatus d;
        LowLatch l;
        int64_t t = 1000;
        // First 15% alert fires and records lastLowNotifyAt
        d.percent = 15;
        assert(EvaluateLow(d, 15, l, true, t, 600, 180) == LowAlert::Low);
        // Re-arm by bouncing above threshold + 10 (e.g. 26%) within cooldown: must NOT spam
        d.percent = 26;
        assert(EvaluateLow(d, 15, l, true, t + 60, 600, 180) == LowAlert::None);
        d.percent = 15;
        assert(EvaluateLow(d, 15, l, true, t + 120, 600, 180) == LowAlert::None);
        // 5% emergency alert MUST NOT be blocked by the recent 15% cooldown
        d.percent = 5;
        assert(EvaluateLow(d, 15, l, true, t + 130, 600, 180) == LowAlert::Emergency);
        // Bounce + drop back to 5% within 180 s emergency cooldown: suppressed
        d.percent = 30;
        assert(EvaluateLow(d, 15, l, true, t + 150, 600, 180) == LowAlert::None);
        d.percent = 5;
        assert(EvaluateLow(d, 15, l, true, t + 200, 600, 180) == LowAlert::None);
        // After 180 s emergency cooldown elapses, 5% fires again (without latching earlier)
        assert(EvaluateLow(d, 15, l, true, t + 130 + 180, 600, 180) == LowAlert::Emergency);
        // After 600 s low cooldown elapses and re-armed, 15% fires again
        d.percent = 30;
        assert(EvaluateLow(d, 15, l, true, t + 600, 600, 180) == LowAlert::None);
        d.percent = 15;
        assert(EvaluateLow(d, 15, l, true, t + 601, 600, 180) == LowAlert::Low);
    }
    {   // 10% threshold + 5% emergency with independent cooldowns
        DeviceStatus d;
        LowLatch l;
        int64_t t = 2000;
        d.percent = 11;
        assert(EvaluateLow(d, 10, l, true, t, 600, 180) == LowAlert::None);
        d.percent = 10;
        assert(EvaluateLow(d, 10, l, true, t, 600, 180) == LowAlert::Low);
        // Bounce above threshold + 10 (21%) and drop back to 10% within 600 s: suppressed
        d.percent = 21;
        assert(EvaluateLow(d, 10, l, true, t + 60, 600, 180) == LowAlert::None);
        d.percent = 10;
        assert(EvaluateLow(d, 10, l, true, t + 120, 600, 180) == LowAlert::None);
        // 5% emergency fires immediately despite 10% cooldown
        d.percent = 5;
        assert(EvaluateLow(d, 10, l, true, t + 130, 600, 180) == LowAlert::Emergency);
        d.percent = 25;
        assert(EvaluateLow(d, 10, l, true, t + 150, 600, 180) == LowAlert::None);
        d.percent = 5;
        assert(EvaluateLow(d, 10, l, true, t + 200, 600, 180) == LowAlert::None);
        assert(EvaluateLow(d, 10, l, true, t + 130 + 180, 600, 180) == LowAlert::Emergency);
        d.percent = 25;
        assert(EvaluateLow(d, 10, l, true, t + 599, 600, 180) == LowAlert::None);
        d.percent = 10;
        assert(EvaluateLow(d, 10, l, true, t + 600, 600, 180) == LowAlert::Low);

        // Threshold 15%: 15% (Low) -> 10% (Critical, NOT blocked by 15% cooldown) -> 5% (Emergency)
        LowLatch l2;
        d.percent = 15;
        assert(EvaluateLow(d, 15, l2, true, t, 600, 180) == LowAlert::Low);
        d.percent = 10;
        assert(EvaluateLow(d, 15, l2, true, t + 60, 600, 180) == LowAlert::Critical);
        d.percent = 5;
        assert(EvaluateLow(d, 15, l2, true, t + 120, 600, 180) == LowAlert::Emergency);
    }
    {   // Battery percentage scaling and ValidScaleFloor
        assert(ValidScaleFloor(0));
        assert(ValidScaleFloor(20));
        assert(ValidScaleFloor(30));
        assert(!ValidScaleFloor(-1) && !ValidScaleFloor(10) && !ValidScaleFloor(25) && !ValidScaleFloor(100));

        // floorPct = 0 (off)
        assert(ScaleBatteryPercent(0, 0) == 0);
        assert(ScaleBatteryPercent(55, 0) == 55);
        assert(ScaleBatteryPercent(100, 0) == 100);
        assert(ScaleBatteryPercent(-10, 0) == 0);
        assert(ScaleBatteryPercent(120, 0) == 100);

        // floorPct = 20
        assert(ScaleBatteryPercent(100, 20) == 100);
        assert(ScaleBatteryPercent(60, 20) == 50);
        assert(ScaleBatteryPercent(28, 20) == 10);
        assert(ScaleBatteryPercent(24, 20) == 5);
        assert(ScaleBatteryPercent(20, 20) == 0);
        assert(ScaleBatteryPercent(15, 20) == 0);
        assert(ScaleBatteryPercent(-1, 20) == 0);
        assert(ScaleBatteryPercent(105, 20) == 100);

        // floorPct = 30
        assert(ScaleBatteryPercent(100, 30) == 100);
        assert(ScaleBatteryPercent(65, 30) == 50);
        assert(ScaleBatteryPercent(37, 30) == 10);
        assert(ScaleBatteryPercent(30, 30) == 0);
        assert(ScaleBatteryPercent(5, 30) == 0);
        assert(ScaleBatteryPercent(110, 30) == 100);

        // Degenerate floors
        assert(ScaleBatteryPercent(50, -5) == 50);
        assert(ScaleBatteryPercent(-3, -5) == 0);
        assert(ScaleBatteryPercent(105, -5) == 100);
        assert(ScaleBatteryPercent(99, 100) == 0);
        assert(ScaleBatteryPercent(100, 100) == 100);
    }
    {   // Scaled percent integration with 10% and 5% alerts (floor 20)
        DeviceStatus d;
        LowLatch l;
        d.percent = ScaleBatteryPercent(28, 20);  // raw 28% -> scaled 10%
        assert(d.percent == 10);
        assert(EvaluateLow(d, 10, l, true, 3000, 600, 180) == LowAlert::Low);
        d.percent = ScaleBatteryPercent(24, 20);  // raw 24% -> scaled 5%
        assert(d.percent == 5);
        assert(EvaluateLow(d, 10, l, true, 3060, 600, 180) == LowAlert::Emergency);
    }

    std::puts("Smart Battery Alerts policy tests passed");
}

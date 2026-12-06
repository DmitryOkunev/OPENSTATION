#include "system/startup_volume_policy.hpp"

#include <cassert>

int main() {
    using namespace openstation;

    // Cold boot: daemon starts ~20 s after power-on; a mid-session restart (OTA) is not a power-on.
    assert(is_cold_boot(22.0));
    assert(is_cold_boot(200.0));
    assert(!is_cold_boot(kColdBootWindowSec));
    assert(!is_cold_boot(3600.0));
    assert(!is_cold_boot(-1.0));  // uptime unknown -> no cap (old behaviour)

    // Cap only on power-on, clamped to 1..100.
    assert(startup_cap_pct(true, 30) == 30);
    assert(startup_cap_pct(false, 30) == 100);
    assert(startup_cap_pct(true, 0) == 1);
    assert(startup_cap_pct(true, 250) == 100);

    // The reported case: last volume 79% -> the station comes up at 30%, not 79%.
    assert(startup_boot_target(79, startup_cap_pct(true, 30)) == 30);
    // Quiet listeners keep their own volume; a mid-session restart keeps 79%.
    assert(startup_boot_target(7, 30) == 7);
    assert(startup_boot_target(79, startup_cap_pct(false, 30)) == 79);
    assert(startup_boot_target(0, 30) == 0);  // muted stays muted

    // First background sync from Android during power-on: a louder restored value is rejected...
    assert(reject_android_boot_volume(true, false, 79, 30));
    // ...but not a quiet one, not a user action with OSD, not later syncs, and never without a cap.
    assert(!reject_android_boot_volume(true, false, 20, 30));
    assert(!reject_android_boot_volume(true, true, 79, 30));
    assert(!reject_android_boot_volume(false, false, 79, 30));
    assert(!reject_android_boot_volume(true, false, 79, 100));

    return 0;
}

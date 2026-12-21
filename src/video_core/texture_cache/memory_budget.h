// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstdlib>
#include <limits>
#include "common/common_types.h"

namespace VideoCommon {

[[nodiscard]] inline bool NativeTextureCacheBudgetEnabled() {
    static constexpr bool enabled = false;
    return enabled;
}

[[nodiscard]] constexpr u64 NativeTextureCacheCriticalLimit(u64 critical_budget, u64 heap_budget,
                                                           u64 legacy_limit) {
    constexpr u64 small_card_budget = u64{8} << 30;
    const u64 limit = heap_budget <= small_card_budget ? legacy_limit
                                                       : (std::max)(legacy_limit, critical_budget);
    return (std::min)(critical_budget, limit);
}

[[nodiscard]] constexpr u64 HostCommitCriticalLimit(u64 device_usage, u64 available_commit) {
    constexpr u64 reserve = u64{2} << 30;
    constexpr u64 minimum = u64{3} << 30;
    const u64 maximum = (std::numeric_limits<u64>::max)();
    const u64 total = available_commit > maximum - device_usage ? maximum
                                                                : device_usage + available_commit;
    return (std::max)(total - (std::min)(total, reserve), minimum);
}

[[nodiscard]] constexpr u64 TextureCacheCollectionAge(bool high_priority, bool aggressive,
                                                      u64 idle_age) {
    return aggressive ? 10 : high_priority ? 25 : (std::clamp<u64>)(idle_age, 50, 3600);
}

[[nodiscard]] inline u64 NativeTextureCacheIdleAge() {
    static constexpr u64 age = 50;
    return age;
}

}

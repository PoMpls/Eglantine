// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <optional>
#include <span>

#include "common/common_types.h"

namespace Common {

struct CpuCacheDomain {
    u64 mask;
    u64 bytes;
};

struct CpuThreadLayout {
    u64 foreground;
    u64 backend;
    u64 support;
    u64 front{};
};

inline std::optional<CpuThreadLayout> MakePinnedGpuLayout(u64 allowed,
                                                         std::span<const u64> cores,
                                                         u64 performance_mask) {
    if (allowed == 0 || performance_mask == 0 || (performance_mask & ~allowed) != 0) {
        return std::nullopt;
    }
    u64 covered{};
    u64 backend{};
    u64 front{};
    size_t performance_cores{};
    for (const u64 mask : cores) {
        if (mask == 0 || (mask & covered) != 0 || (mask & ~allowed) != 0) {
            return std::nullopt;
        }
        covered |= mask;
        if ((mask & performance_mask) == mask) {
            ++performance_cores;
            if (mask > backend) {
                front = backend;
                backend = mask;
            } else if (mask > front) {
                front = mask;
            }
        } else if ((mask & performance_mask) != 0) {
            return std::nullopt;
        }
    }
    if (covered != allowed || performance_cores < 6) {
        return std::nullopt;
    }
    return CpuThreadLayout{allowed & ~backend, backend, allowed & ~(backend | front), front};
}

inline std::optional<CpuThreadLayout> MakeCpuThreadLayout(u64 allowed,
                                                          std::span<const CpuCacheDomain> caches,
                                                          std::span<const u64> cores,
                                                          bool pin_symmetric = false) {
    if (caches.size() != 2 || allowed == 0 || caches[0].mask == 0 || caches[1].mask == 0 ||
        caches[0].bytes == 0 || caches[1].bytes == 0 ||
        (caches[0].mask & caches[1].mask) != 0 || (caches[0].mask | caches[1].mask) != allowed) {
        return std::nullopt;
    }
    const bool symmetric = caches[0].bytes == caches[1].bytes;
    if (symmetric && !pin_symmetric) {
        return std::nullopt;
    }
    const size_t primary = symmetric ? (caches[0].mask < caches[1].mask ? 0 : 1)
                                     : (caches[0].bytes > caches[1].bytes ? 0 : 1);
    const u64 foreground = caches[primary].mask;
    const u64 support = caches[1 - primary].mask;
    u64 covered{};
    u64 backend{};
    u64 front{};
    size_t foreground_cores{};
    size_t support_cores{};
    for (const u64 mask : cores) {
        if (mask == 0 || (mask & covered) != 0 || (mask & ~allowed) != 0) {
            return std::nullopt;
        }
        covered |= mask;
        if ((mask & ~foreground) == 0) {
            ++foreground_cores;
            if (mask > backend) {
                front = backend;
                backend = mask;
            } else if (mask > front) {
                front = mask;
            }
        } else if ((mask & ~support) == 0) {
            ++support_cores;
        } else {
            return std::nullopt;
        }
    }
    const size_t minimum_cores = symmetric ? 6 : 8;
    if (covered != allowed || foreground_cores < minimum_cores || support_cores < 2) {
        return std::nullopt;
    }
    if (symmetric) {
        return CpuThreadLayout{allowed & ~backend, backend, support, front};
    }
    return CpuThreadLayout{foreground & ~backend, backend, support, front};
}

}

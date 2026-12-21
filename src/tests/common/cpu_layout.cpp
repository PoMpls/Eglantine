// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "common/cpu_layout.h"

namespace {
constexpr u64 Allowed = 0xffffffff;
constexpr std::array<Common::CpuCacheDomain, 2> Caches{{{0xffff, 96}, {0xffff0000, 32}}};

std::vector<u64> CoreMasks() {
    std::vector<u64> cores;
    for (u32 i = 0; i < 16; ++i) {
        cores.push_back(u64{3} << (2 * i));
    }
    return cores;
}
}

TEST_CASE("CPU layout preserves complete cores and partitions allowed processors", "[cpu_layout]") {
    const auto cores = CoreMasks();
    const auto layout = Common::MakeCpuThreadLayout(Allowed, Caches, cores);
    REQUIRE(layout);
    CHECK(layout->foreground == 0x3fff);
    CHECK(layout->backend == 0xc000);
    CHECK(layout->support == 0xffff0000);
    CHECK(layout->front == 0x3000);
    CHECK((layout->front & ~layout->foreground) == 0);
    CHECK((layout->foreground | layout->backend | layout->support) == Allowed);
    CHECK((layout->foreground & layout->backend) == 0);
    CHECK((layout->support & (layout->foreground | layout->backend)) == 0);
    CHECK(std::count(cores.begin(), cores.end(), layout->backend) == 1);
}

TEST_CASE("CPU layout selection is independent of topology enumeration order", "[cpu_layout]") {
    auto cores = CoreMasks();
    auto caches = Caches;
    std::reverse(cores.begin(), cores.end());
    std::reverse(caches.begin(), caches.end());
    const auto layout = Common::MakeCpuThreadLayout(Allowed, caches, cores);
    REQUIRE(layout);
    CHECK(layout->backend == 0xc000);
    CHECK(layout->foreground == 0x3fff);
    CHECK(layout->support == 0xffff0000);
}

TEST_CASE("CPU layout can reserve two GPU cores on symmetric six-core CCDs", "[cpu_layout]") {
    constexpr u64 allowed = 0xffffff;
    constexpr std::array<Common::CpuCacheDomain, 2> caches{{{0xfff, 32}, {0xfff000, 32}}};
    std::array<u64, 12> cores{};
    for (size_t i = 0; i < cores.size(); ++i) {
        cores[i] = u64{3} << (2 * i);
    }
    CHECK_FALSE(Common::MakeCpuThreadLayout(allowed, caches, cores));
    const auto layout = Common::MakeCpuThreadLayout(allowed, caches, cores, true);
    REQUIRE(layout);
    CHECK(layout->backend == 0xc00);
    CHECK(layout->front == 0x300);
    CHECK(layout->support == 0xfff000);
    const u64 guest = layout->foreground & ~layout->front;
    CHECK((guest & (layout->front | layout->backend)) == 0);
    CHECK((guest | layout->front | layout->backend) == allowed);
    CHECK((layout->support & (layout->front | layout->backend)) == 0);
    auto reversed = caches;
    std::reverse(reversed.begin(), reversed.end());
    const auto reversed_layout = Common::MakeCpuThreadLayout(allowed, reversed, cores, true);
    REQUIRE(reversed_layout);
    CHECK(reversed_layout->backend == layout->backend);
    CHECK(reversed_layout->front == layout->front);
}

TEST_CASE("Optional GPU pinning leaves other cores available on single-CCD and hybrid CPUs",
          "[cpu_layout]") {
    const std::array<u64, 8> amd_cores{3, 12, 48, 192, 768, 3072, 12288, 49152};
    const auto amd = Common::MakePinnedGpuLayout(0xffff, amd_cores, 0xffff);
    REQUIRE(amd);
    CHECK(amd->backend == 0xc000);
    CHECK(amd->front == 0x3000);
    CHECK(amd->support == 0x0fff);

    const std::array<u64, 14> intel_cores{3, 12, 48, 192, 768, 3072, 4096,
                                          8192, 16384, 32768, 65536, 131072, 262144, 524288};
    const auto intel = Common::MakePinnedGpuLayout(0xfffff, intel_cores, 0xfff);
    REQUIRE(intel);
    CHECK(intel->backend == 0xc00);
    CHECK(intel->front == 0x300);
    CHECK(intel->support == 0xff0ff);
    CHECK_FALSE(Common::MakePinnedGpuLayout(0xfffff, intel_cores, 0xff));
    CHECK_FALSE(Common::MakePinnedGpuLayout(0xfffff, intel_cores, 0xffe));
}

TEST_CASE("CPU layout rejects unsupported domains and partial affinity", "[cpu_layout]") {
    const auto cores = CoreMasks();
    CHECK_FALSE(Common::MakeCpuThreadLayout(0xffff, Caches, cores));
    CHECK_FALSE(Common::MakeCpuThreadLayout(0, Caches, cores));
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, {}, cores));
    auto caches = Caches;
    caches[1].bytes = caches[0].bytes;
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, caches, cores));
    caches = Caches;
    caches[0].bytes = 0;
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, caches, cores));
    caches = Caches;
    caches[0].mask |= 0x10000;
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, caches, cores));
    caches = Caches;
    caches[0].mask &= ~u64{1};
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, caches, cores));
}

TEST_CASE("CPU layout rejects incomplete overlapping and cross-domain physical cores",
          "[cpu_layout]") {
    auto cores = CoreMasks();
    cores.pop_back();
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, Caches, cores));
    cores = CoreMasks();
    cores.push_back(cores[0]);
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, Caches, cores));
    cores = CoreMasks();
    cores[0] = 0;
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, Caches, cores));
    cores = CoreMasks();
    cores[0] |= u64{1} << 32;
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, Caches, cores));
    cores = CoreMasks();
    std::swap(cores[0], cores[8]);
    cores[0] = 0x10001;
    cores[8] = 0x20002;
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, Caches, cores));
    cores = CoreMasks();
    cores[0] |= cores[1];
    cores.erase(cores.begin() + 1);
    CHECK_FALSE(Common::MakeCpuThreadLayout(Allowed, Caches, cores));
}

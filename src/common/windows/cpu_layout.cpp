// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <windows.h>

#include <tlhelp32.h>

#include "common/cpu_layout.h"
#include "common/logging.h"
#include "common/windows/cpu_layout.h"

namespace Common::Windows {
namespace {

std::optional<CpuThreadLayout> ReadLayout() {
    if (GetActiveProcessorGroupCount() != 1) {
        return std::nullopt;
    }
    DWORD_PTR allowed{}, system{};
    if (!GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system)) {
        return std::nullopt;
    }
    DWORD size{};
    GetLogicalProcessorInformationEx(RelationAll, nullptr, &size);
    if (size == 0) {
        return std::nullopt;
    }
    std::vector<u8> buffer(size);
    if (!GetLogicalProcessorInformationEx(
            RelationAll, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()),
            &size)) {
        return std::nullopt;
    }
    std::vector<CpuCacheDomain> caches;
    std::vector<u64> cores;
    std::vector<std::pair<u64, BYTE>> core_classes;
    for (size_t offset = 0; offset < size;) {
        const auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
            buffer.data() + offset);
        if (size - offset < 8 || info->Size < 8 || info->Size > size - offset) {
            return std::nullopt;
        }
        if (info->Relationship == RelationCache && info->Cache.Level == 3) {
            if (info->Cache.GroupMask.Group != 0) {
                return std::nullopt;
            }
            caches.push_back({static_cast<u64>(info->Cache.GroupMask.Mask), info->Cache.CacheSize});
        } else if (info->Relationship == RelationProcessorCore) {
            if (info->Processor.GroupCount != 1 || info->Processor.GroupMask[0].Group != 0) {
                return std::nullopt;
            }
            const u64 mask = static_cast<u64>(info->Processor.GroupMask[0].Mask);
            cores.push_back(mask);
            core_classes.emplace_back(mask, info->Processor.EfficiencyClass);
        }
        offset += info->Size;
    }
    const char* pin = std::getenv("EDEN_NX2_PIN_GPU_THREADS");
    const bool pin_symmetric = pin != nullptr && std::string_view{pin} == "1";
    if (auto layout = MakeCpuThreadLayout(static_cast<u64>(allowed), caches, cores, pin_symmetric)) {
        return layout;
    }
    if (!pin_symmetric || core_classes.empty()) {
        return std::nullopt;
    }
    BYTE best_class{};
    for (const auto& [mask, efficiency] : core_classes) {
        best_class = (std::max)(best_class, efficiency);
    }
    u64 performance_mask{};
    for (const auto& [mask, efficiency] : core_classes) {
        if (efficiency == best_class) {
            performance_mask |= mask;
        }
    }
    return MakePinnedGpuLayout(static_cast<u64>(allowed), cores, performance_mask);
}

u64 ThreadMask(std::wstring_view name, const CpuThreadLayout& layout) {
    if (name == L"GPUBack") {
        return layout.backend;
    }
    if (name == L"GPU" && layout.front != 0) {
        return layout.front;
    }
    if (name == L"HostTiming" || name == L"DSP_AudioRenderer_Main" || name == L"audio" ||
        name == L"AudioRenderSystemManager" || name == L"CPUPlacement") {
        return layout.support;
    }
    return layout.foreground;
}

void ApplyLayout(const CpuThreadLayout& layout) {
    DWORD_PTR allowed{}, system{};
    if (!GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system) ||
        static_cast<u64>(allowed) !=
            (layout.foreground | layout.backend | layout.support | layout.front)) {
        return;
    }
    const DWORD owner = GetCurrentProcessId();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return;
    }
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL found = Thread32First(snapshot, &entry); found;
         found = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != owner) {
            continue;
        }
        const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION | THREAD_SET_INFORMATION,
                                         FALSE, entry.th32ThreadID);
        if (thread == nullptr) {
            continue;
        }
        if (GetProcessIdOfThread(thread) == owner) {
            PWSTR text{};
            GetThreadDescription(thread, &text);
            const u64 mask =
                ThreadMask(text != nullptr ? std::wstring_view{text} : std::wstring_view{}, layout);
            GROUP_AFFINITY current{};
            if (GetThreadGroupAffinity(thread, &current) && current.Group == 0 &&
                static_cast<u64>(current.Mask) != mask) {
                SetThreadAffinityMask(thread, static_cast<DWORD_PTR>(mask));
            }
            if (text != nullptr) {
                LocalFree(text);
            }
        }
        CloseHandle(thread);
    }
    CloseHandle(snapshot);
}

class CpuLayoutPolicy {
public:
    CpuLayoutPolicy() {
        auto selected = ReadLayout();
        if (selected) {
            selected->foreground &= ~selected->front;
        }
        if (!selected) {
            LOG_INFO(Common, "NX2 CPU layout: unsupported topology or restricted process affinity");
            return;
        }
        LOG_INFO(Common,
                 "NX2 CPU layout: foreground {:#x}, backend {:#x}, front {:#x}, support {:#x}",
                 selected->foreground, selected->backend, selected->front, selected->support);
        worker = std::jthread([this, layout = *selected](std::stop_token stop) {
            SetThreadDescription(GetCurrentThread(), L"CPUPlacement");
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            while (!stop.stop_requested()) {
                ApplyLayout(layout);
                std::unique_lock lock{mutex};
                condition.wait_for(lock, stop, std::chrono::seconds{1}, [] { return false; });
            }
        });
    }

private:
    std::mutex mutex;
    std::condition_variable_any condition;
    std::jthread worker;
};

}

void StartNx2CpuLayout() {
    static CpuLayoutPolicy policy;
}

}

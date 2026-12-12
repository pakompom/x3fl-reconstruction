#include "native_memory.hpp"

#include "../game/profile.hpp"
#include "game_clock.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <malloc.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif
#endif

namespace x3fl::system {
namespace {
struct Manager {
    std::atomic<std::uint32_t> allocated{};
    std::atomic<std::uint32_t> calls{};
    std::atomic<std::uint32_t> cumulative{};
    std::array<std::atomic<std::uint32_t>, 128> classes{};
    std::mutex mutex;
    std::map<void*, std::size_t> mappings;
    std::shared_ptr<std::function<void()>> handler;
    std::atomic_flag handling{};
};

Manager& manager() {
    // libxml2 can still call its installed free callback during static shutdown.
    static auto* singleton = new Manager;
    return *singleton;
}

std::size_t heapSize(void* p) {
    if (!p) {
        return 0;
    }
#ifdef _WIN32
    return _msize(p);
#elif defined(__APPLE__)
    return malloc_size(p);
#else
    return malloc_usable_size(p);
#endif
}

// S_InitMemoryPageSize. Linux 0x08160ac0 | Windows in X_InitGeneral 0x0050a380
std::size_t pages(std::size_t bytes) {
    static const std::size_t page = [] {
#ifdef _WIN32
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        return std::size_t(info.dwPageSize);
#else
        return std::size_t(sysconf(_SC_PAGESIZE));
#endif
    }();
    if (bytes > std::numeric_limits<std::size_t>::max() - (page - 1)) {
        return 0;
    }
    return (bytes + page - 1) & ~(page - 1);
}

void* mapMemory(std::size_t size, bool reserve) {
    if (!size) {
        return nullptr;
    }
#ifdef _WIN32
    return VirtualAlloc(nullptr, size, reserve ? MEM_RESERVE : (MEM_RESERVE | MEM_COMMIT),
                        reserve ? PAGE_NOACCESS : PAGE_READWRITE);
#else
    auto* block = mmap(nullptr, size, reserve ? PROT_NONE : (PROT_READ | PROT_WRITE),
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    // ORIGINAL_DEVIATION: [port] Retail Linux tests for null, as Windows does.
    // mmap returns MAP_FAILED on failure. Translate it to null.
    return block == MAP_FAILED ? nullptr : block;
#endif
}

void unmap(void* p, std::size_t size) {
#ifdef _WIN32
    (void)size;
    VirtualFree(p, 0, MEM_RELEASE);
#else
    munmap(p, size);
#endif
}

void record(std::size_t size, std::size_t oldSize, std::uint32_t flags) {
    auto& m = manager();
    auto delta = std::uint32_t(size - oldSize);
    ++m.calls;
    m.allocated += delta;
    m.cumulative += std::uint32_t(size);
    m.classes[(flags >> 24) & 127] += delta;
}
}

// X_MeasureMemoryFillSpeed. Linux 0x080cbe80 | Windows 0x0050b800
std::int16_t measureMemoryFillSpeed(GameClock& clock) {
    auto* p = allocateMemory(1040, 0);
    if (!p) {
        return 0;
    }
    clock.S_AdvanceGameFrameTimer();
    for (int i = 0; i < 1024; ++i) {
        std::memset(p, i, 1024);
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
    auto elapsed = clock.S_AdvanceGameFrameTimer();
    freeMemory(p, 1040, 0);
    return std::int16_t(elapsed ? 5000 / elapsed : 100);
}

// CL_GameMain's pre-Steam virtual-memory check. Linux omitted | Windows 0x00476c60
bool hasStartupMemory(int language) {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) {
        return true;
    }
    constexpr unsigned kLimit = 256u << 20;
    if (status.ullAvailPhys < kLimit && status.ullAvailPageFile < kLimit &&
        status.ullAvailPhys + status.ullAvailPageFile < kLimit) {
        const char* message =
            language == 49
                ? "Ihr Computer hat nicht ausreichend virtuellen Speicherplatz auf Ihrer Festplatte. Bitte stellen Sie sicher, dass etwa 300MB auf Ihrer Festplatte frei sind."
                : "Your machine is low on virtual memory. Please free about 300MB space on your harddrive and start X again!";
        MessageBoxA(nullptr, message, gameProfile().name,
                    MB_ICONWARNING | MB_TASKMODAL | MB_SETFOREGROUND | MB_TOPMOST);
        return false;
    }
#else
    (void)language;
#endif
    return true;
}

// S_SetMemoryPressureHandler. Linux 0x08161060 | Windows inline in CL_GameMain 0x00476c60
void setMemoryPressureHandler(std::function<void()> handler) {
    auto& m = manager();
    auto replacement = handler ? std::make_shared<std::function<void()>>(std::move(handler)) : nullptr;
    std::lock_guard lock(m.mutex);
    m.handler = std::move(replacement);
}

// Linux inline in Int_AllocMem 0x08160c20 | Windows Win_InvokeMemoryPressureHandler 0x004d9750
void relieveMemoryPressure() {
    auto& m = manager();
    if (m.handling.test_and_set()) {
        return;
    }

    struct Reset {
        std::atomic_flag& flag;

        ~Reset() {
            flag.clear();
        }
    } reset{m.handling};

    std::shared_ptr<std::function<void()>> handler;
    {
        std::lock_guard lock(m.mutex);
        handler = m.handler;
    }
    if (handler) {
        (*handler)();
    }
}

// Int_AllocMem. Linux 0x08160c20 | Windows 0x004d9510
void* allocateMemory(std::size_t size, std::uint32_t flags) {
    void* p = nullptr;
    bool mapped = (flags & kVirtualMemory) != 0;
    bool reserve = mapped && (flags & kReserveMemory);
    if (mapped) {
        auto extent = pages(size);
        p = mapMemory(extent, reserve);
#ifdef _WIN32
        if (!p && !reserve) {
            relieveMemoryPressure();
            p = mapMemory(extent, false);
        }
#endif
        if (!p) {
            return nullptr;
        }
        try {
            auto& m = manager();
            std::lock_guard lock(m.mutex);
            m.mappings.emplace(p, extent);
        } catch (...) {
            unmap(p, extent);
            return nullptr;
        }
        if (reserve) {
            return p;
        }
    } else {
        p = std::malloc(size);
        if (!p) {
            relieveMemoryPressure();
            p = std::malloc(size);
        }
        if (!p) {
            return nullptr;
        }
    }
    if (!(flags & 12)) {
#ifndef _WIN32
        // ORIGINAL_BUG: [port] Linux credits and zeroes the usable heap block. Windows uses the requested size.
        // Free subtracts the requested size, so Linux can leave allocator padding in the totals.
        if (!mapped) {
            size = heapSize(p);
        }
#endif
        record(size, 0, flags);
    }
    std::memset(p, 0, size);
    return p;
}

// Int_ReallocMem. Linux 0x08160b00 | Windows 0x004d9440
void* reallocateMemory(void* p, std::size_t size, std::size_t oldSize, std::uint32_t flags) {
    if (flags & kVirtualMemory) {
        if (!p) {
            return nullptr;
        }
        auto& m = manager();
        std::lock_guard lock(m.mutex);
        auto mapping = m.mappings.find(p);
        // Check the byte counts before rounding. A size near SIZE_MAX can wrap
        // the page calculation to zero while the requested zero-fill is still huge.
        if (mapping == m.mappings.end() || size > mapping->second || oldSize > mapping->second) {
            return nullptr;
        }
        auto before = pages(oldSize);
        auto after = pages(size);
        if (after > before) {
#ifdef _WIN32
            if (!VirtualAlloc(p, after, MEM_COMMIT, PAGE_READWRITE)) {
                return nullptr;
            }
#else
            if (mprotect(p, after, PROT_READ | PROT_WRITE)) {
                return nullptr;
            }
#endif
        }
#ifdef _WIN32
        if (before > after) {
            VirtualFree(static_cast<char*>(p) + after, before - after, MEM_DECOMMIT);
        }
#endif
    } else {
        if (flags & 12) {
            // ORIGINAL_BEHAVIOR: External reallocations transfer the usable-size difference to class 15.
            flags |= memoryClass(15);
            oldSize = heapSize(p);
        }
        p = std::realloc(p, size);
        if (!p) {
            return nullptr;
        }
    }
    record(size, oldSize, flags);
    if (size > oldSize) {
        std::memset(static_cast<char*>(p) + oldSize, 0, size - oldSize);
    }
    return p;
}

// Int_FreeMem. Linux 0x08160e60 | Windows 0x004d9610
void freeMemory(void* p, std::size_t size, std::uint32_t flags) {
    if (!p || (!size && !(flags & 12))) {
        return;
    }
    auto& m = manager();
    if (flags & kVirtualMemory) {
        if (!(flags & kReserveMemory)) {
            std::lock_guard lock(m.mutex);
            auto mapping = m.mappings.find(p);
            if (mapping == m.mappings.end()) {
                return;
            }
            unmap(p, mapping->second);
            m.mappings.erase(mapping);
#ifdef _WIN32
            // ORIGINAL_BUG: [port] Windows MEM_RELEASE skips both counter updates.
            // Linux falls through to accounting.
            return;
#endif
        }
#ifdef _WIN32
        else
            VirtualFree(p, size, MEM_DECOMMIT);
#else
        // ORIGINAL_BUG: [port] Linux subtracts the whole reservation after already
        // subtracting discarded track and mesh extents. Its class total can go negative.
        // Windows skips the final update.
#endif
    } else {
        std::free(p);
    }
    m.allocated -= std::uint32_t(size);
    m.classes[(flags >> 24) & 127] -= std::uint32_t(size);
}

void accountRepresentedAllocation(unsigned cls, std::uint32_t bytes, std::uint32_t blocks) {
    auto& m = manager();
    m.calls += blocks;
    m.cumulative += bytes;
    m.allocated += bytes;
    m.classes[cls & 127] += bytes;
}

void accountRepresentedReallocation(unsigned cls, std::uint32_t bytes, std::uint32_t oldBytes) {
    record(bytes, oldBytes, memoryClass(cls));
}

void accountRepresentedRelease(unsigned cls, std::uint32_t bytes) {
    auto& m = manager();
    m.allocated -= bytes;
    m.classes[cls & 127] -= bytes;
}

// S_GetAllocatedBytes, S_GetAllocationCount, S_GetCumulativeAllocatedBytes, S_GetUnclassifiedAllocatedBytes.
// Linux 0x081610a0 through 0x081610d0 | Windows in SE_DispatchNativeCommand 0x004c89e0
MemoryUsage memoryUsage() {
    auto& m = manager();
    MemoryUsage usage{m.allocated, m.calls, m.cumulative, {}};
    for (unsigned i = 0; i < usage.classes.size(); ++i) {
        usage.classes[i] = m.classes[i];
    }
    return usage;
}

// S_FormatMemoryUsage. Linux 0x081610e0 | Windows eliminated
std::string formatMemoryUsage(std::string previous) {
    auto c = memoryUsage().classes;
    auto kb = [&](unsigned i) { return std::bit_cast<std::int32_t>(c[i]) / 1000; };
    char text[256];
    std::snprintf(text, sizeof(text), "M G:%dK ST:%dK B3D:%dK/%dK/%dK/%dK S3D:%dK/%dK/%dK SFX:%dK/%dK XML:%d",
                  kb(0), kb(1), kb(2), kb(3), kb(4), kb(5), kb(6), kb(7), kb(8), kb(9), kb(10),
                  std::bit_cast<std::int32_t>(c[11]));
    // ORIGINAL_DEVIATION: [dead] The unused Linux retail formatter bounds strncat by the source length,
    // which can overrun the destination. Keep the append count using a dynamic string.
    previous.append(text, std::min(std::strlen(text), 255 - std::strlen(text)));
    return previous;
}
} // namespace x3fl::system

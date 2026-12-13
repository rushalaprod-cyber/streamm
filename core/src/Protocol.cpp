#include "streamm/Protocol.h"

#include <chrono>
#include <thread>

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <cerrno>
 #include <csignal>
 #include <sys/types.h>
 #include <unistd.h>
 #include <time.h>
#endif

namespace streamm
{
uint64_t nowNs() noexcept
{
#if defined (_WIN32)
    static const double toNs = []
    {
        LARGE_INTEGER f; QueryPerformanceFrequency (&f);
        return 1.0e9 / (double) f.QuadPart;
    }();
    LARGE_INTEGER c; QueryPerformanceCounter (&c);
    return (uint64_t) ((double) c.QuadPart * toNs);
#else
    timespec ts {};
    clock_gettime (CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000000000ull + (uint64_t) ts.tv_nsec;
#endif
}

uint64_t currentPid() noexcept
{
#if defined (_WIN32)
    return (uint64_t) GetCurrentProcessId();
#else
    return (uint64_t) getpid();
#endif
}

bool isProcessAlive (uint64_t pid) noexcept
{
    if (pid == 0) return false;
#if defined (_WIN32)
    HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD) pid);
    if (h == nullptr)
        return GetLastError() == ERROR_ACCESS_DENIED;   // exists but protected
    DWORD code = 0;
    const bool alive = GetExitCodeProcess (h, &code) && code == STILL_ACTIVE;
    CloseHandle (h);
    return alive;
#else
    if (kill ((pid_t) pid, 0) == 0) return true;
    return errno == EPERM;
#endif
}

const char* sharedMemoryName() noexcept
{
#if defined (_WIN32)
    return "Local\\streamm.v1";     // per logon session: DAW and engine run in the same user session
#else
    return "/streamm.v1";           // macOS limits POSIX shm names to 31 chars
#endif
}

Header* attachHeader (void* memory, size_t bytes, const char** error) noexcept
{
    auto fail = [error] (const char* msg) -> Header* { if (error) *error = msg; return nullptr; };
    if (memory == nullptr || bytes < kSharedBytes)
        return fail ("memoire partagee trop petite");

    auto* h = static_cast<Header*> (memory);
    uint32_t expected = 0;
    if (h->initState.compare_exchange_strong (expected, 1, std::memory_order_acq_rel))
    {
        h->magic.store (kMagic);
        h->version.store (kProtocolVersion);
        h->numSlots.store ((uint32_t) kMaxSlots);
        h->ringFrames.store (kRingFrames);
        h->maxChannels.store ((uint32_t) kMaxChannels);
        h->totalBytes.store ((uint64_t) kSharedBytes);
        h->engineActiveSlot.store (-1);
        h->requestedSlot.store (-1);
        h->requestedRate.store (48000);
        h->requestedLatencyMs.store (0);
        h->initState.store (2, std::memory_order_release);
    }
    else
    {
        // another process is initialising: wait (only happens at the very first open, never on the audio thread)
        for (int i = 0; i < 1000 && h->initState.load (std::memory_order_acquire) != 2; ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        if (h->initState.load (std::memory_order_acquire) != 2)
        {   // initialiser died between the two stores: the constants are idempotent
            h->magic.store (kMagic); h->version.store (kProtocolVersion);
            h->numSlots.store ((uint32_t) kMaxSlots); h->ringFrames.store (kRingFrames);
            h->maxChannels.store ((uint32_t) kMaxChannels); h->totalBytes.store ((uint64_t) kSharedBytes);
            h->initState.store (2, std::memory_order_release);
        }
    }

    if (h->magic.load() != kMagic || h->version.load() != kProtocolVersion
        || h->numSlots.load() != (uint32_t) kMaxSlots || h->ringFrames.load() != kRingFrames
        || h->maxChannels.load() != (uint32_t) kMaxChannels || h->totalBytes.load() != (uint64_t) kSharedBytes)
        return fail ("version de streamm differente entre le plugin et le moteur : reinstaller streamm");

    return h;
}

} // namespace streamm

#pragma once

#include <cstddef>
#include <string>

namespace streamm
{
/** Named shared memory block, created by the first process that opens it, zero-filled at creation.
    Open / close are not real-time safe (call them from the message thread or a worker). */
class SharedMemory
{
public:
    SharedMemory() = default;
    ~SharedMemory() { close(); }
    SharedMemory (const SharedMemory&) = delete;
    SharedMemory& operator= (const SharedMemory&) = delete;

    bool open (const char* name, size_t bytes, std::string& error);
    void close() noexcept;
    bool isOpen() const noexcept { return mem != nullptr; }
    void* data() const noexcept { return mem; }
    size_t size() const noexcept { return bytes; }

    /** Removes the name from the system (POSIX only; Windows frees it with the last handle). Tests only. */
    static void unlinkName (const char* name) noexcept;

private:
    void* mem = nullptr;
    size_t bytes = 0;
#if defined (_WIN32)
    void* mapping = nullptr;
#endif
};
} // namespace streamm

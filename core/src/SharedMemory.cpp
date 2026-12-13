#include "streamm/SharedMemory.h"

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <cerrno>
 #include <cstring>
 #include <fcntl.h>
 #include <sys/mman.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace streamm
{
bool SharedMemory::open (const char* name, size_t size, std::string& error)
{
    close();
#if defined (_WIN32)
    wchar_t wname[128] = {};
    MultiByteToWideChar (CP_UTF8, 0, name, -1, wname, 127);
    const unsigned long long sz = (unsigned long long) size;
    HANDLE h = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                   (DWORD) (sz >> 32), (DWORD) (sz & 0xffffffffull), wname);
    if (h == nullptr)
    {
        error = "CreateFileMapping a echoue (code " + std::to_string (GetLastError()) + ")";
        return false;
    }
    void* view = MapViewOfFile (h, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (view == nullptr)
    {
        error = "MapViewOfFile a echoue (code " + std::to_string (GetLastError()) + ")";
        CloseHandle (h);
        return false;
    }
    MEMORY_BASIC_INFORMATION info {};
    if (VirtualQuery (view, &info, sizeof (info)) == 0 || info.RegionSize < size)
    {
        error = "memoire partagee existante trop petite (ancienne version de streamm ouverte ?)";
        UnmapViewOfFile (view); CloseHandle (h);
        return false;
    }
    mapping = h;
    mem = view;
    bytes = size;
    return true;
#else
    int fd = shm_open (name, O_RDWR | O_CREAT, 0600);
    if (fd < 0)
    {
        error = std::string ("shm_open a echoue : ") + std::strerror (errno);
        return false;
    }
    struct stat st {};
    if (fstat (fd, &st) != 0)
    {
        error = std::string ("fstat a echoue : ") + std::strerror (errno);
        ::close (fd);
        return false;
    }
    if (st.st_size == 0)
    {
        if (ftruncate (fd, (off_t) size) != 0)
        {
            // another process may have sized it between fstat and ftruncate (macOS refuses a second ftruncate)
            if (fstat (fd, &st) != 0 || (size_t) st.st_size < size)
            {
                error = std::string ("ftruncate a echoue : ") + std::strerror (errno);
                ::close (fd);
                return false;
            }
        }
    }
    else if ((size_t) st.st_size < size)
    {
        error = "memoire partagee existante trop petite (ancienne version de streamm ouverte ?)";
        ::close (fd);
        return false;
    }
    void* p = mmap (nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close (fd);
    if (p == MAP_FAILED)
    {
        error = std::string ("mmap a echoue : ") + std::strerror (errno);
        return false;
    }
    mem = p;
    bytes = size;
    return true;
#endif
}

void SharedMemory::close() noexcept
{
#if defined (_WIN32)
    if (mem != nullptr) UnmapViewOfFile (mem);
    if (mapping != nullptr) CloseHandle ((HANDLE) mapping);
    mapping = nullptr;
#else
    if (mem != nullptr) munmap (mem, bytes);
#endif
    mem = nullptr;
    bytes = 0;
}

void SharedMemory::unlinkName (const char* name) noexcept
{
#if defined (_WIN32)
    (void) name;
#else
    shm_unlink (name);
#endif
}
} // namespace streamm

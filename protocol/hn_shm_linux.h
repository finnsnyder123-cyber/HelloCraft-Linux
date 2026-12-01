// hn_shm_linux.h - shared memory on Linux: a file in the runtime folder, mmapped by every process that opens the
// same mapping name. The Windows side of the protocol (hn_shm.h) uses CreateFileMappingA for the same thing; this
// header gives the rest of the code the same three operations: open (create or attach), close, and the mapping's
// base pointer. See hn_platform.h for where the files live.
#pragma once
#ifndef _WIN32

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "hn_platform.h"

namespace hn {

struct Shm {
    int fd = -1;
    uint8_t* base = nullptr;
    size_t bytes = 0;
    bool created = false;   // true if this call created the file (the other side had not started yet)

    // Opens (creating if needed) the shared file of mapping `name`. A file left by an earlier run with another size
    // is truncated to `bytes` (its old contents are of no use: the header magic no longer matches).
    bool open(const char* name, size_t bytes_) {
        bytes = bytes_;
        char path[640];
        // The folder can be pointed at another one with HNCRAFT_RUNTIME_DIR: the game runs under Proton while the
        // bridge runs on the host, and the two only share a folder the user owns on the host side.
        const char* dir = std::getenv("HNCRAFT_RUNTIME_DIR");
        if (!dir || !*dir) dir = runtimeDir();
        std::snprintf(path, sizeof(path), "%s/%s", dir, fileName(name));
        mkdir(dir, 0700);   // ours only: nothing else can create the names inside
        fd = ::open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        struct stat st{};
        if (fstat(fd, &st) != 0) { close(); return false; }
        if ((size_t)st.st_size < bytes) {   // fresh, or left half-grown by a crash
            if (ftruncate(fd, (off_t)bytes) != 0) { close(); return false; }
            created = st.st_size == 0;
        }
        void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) { close(); return false; }
        base = (uint8_t*)p;
        return true;
    }
    void close() {
        if (base) { munmap(base, bytes); base = nullptr; }
        if (fd >= 0) { ::close(fd); fd = -1; }
    }
};

}  // namespace hn

#endif  // !_WIN32

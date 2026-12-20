// hn_pipe.h - the two pipes between the Hello Neighbor side and the bridge, as byte streams of text lines.
//
// Windows: named pipes, "\\.\pipe\hnmc_to_bridge" (the Lua mod and hn_gfx open them with CreateFileA).
// Linux:   Unix stream sockets in the runtime folder (hn_platform.h), "hnmc_to_bridge" and "hnmc_from_bridge";
//          the Lua mod and hn_gfx connect to them with their own small socket helper.
//
// Either side of the bridge may read or write a given pipe; the Listener only creates/accepts it.
#pragma once

#include <cstddef>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#endif

namespace hnpipe {

#ifndef _WIN32
/** The folder the sockets live in: $HNCRAFT_RUNTIME_DIR, else runtimeDir() (see hn_platform.h). */
inline const char* socketDir() {
    const char* env = std::getenv("HNCRAFT_RUNTIME_DIR");
    return (env && *env) ? env : hn::runtimeDir();
}

/** Connects to a pipe someone is listening on (the client side of Conn). -1 / invalid on Windows: use CreateFileA. */
inline int connectUnix(const std::string& name) {
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s", socketDir(), name.c_str());
    if (::connect(fd, (sockaddr*)&addr, sizeof(addr)) != 0) { ::close(fd); return -1; }
    return fd;
}
#endif

inline unsigned long pid() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return (unsigned long)::getpid();
#endif
}

/** One end of a pipe: created by listen()/accept(), then read and written until disconnect(). */
class Conn {
public:
    bool valid() const {
#ifdef _WIN32
        return h_ != INVALID_HANDLE_VALUE;
#else
        return fd_ >= 0;
#endif
    }
    /** Reads up to n bytes; 0 or -1 = the other side closed it (or an error). */
    long read(char* buf, size_t n) {
#ifdef _WIN32
        DWORD got = 0;
        if (!ReadFile(h_, buf, (DWORD)n, &got, nullptr)) return -1;
        return (long)got;
#else
        for (;;) {
            ssize_t r = ::read(fd_, buf, n);
            if (r < 0 && errno == EINTR) continue;
            return (long)r;
        }
#endif
    }
    bool write(const char* data, size_t n) {
#ifdef _WIN32
        DWORD done = 0;
        return WriteFile(h_, data, (DWORD)n, &done, nullptr) && done == n;
#else
        size_t off = 0;
        while (off < n) {
            ssize_t w = ::send(fd_, data + off, n - off, MSG_NOSIGNAL);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) return false;
            off += (size_t)w;
        }
        return true;
#endif
    }
    /** Waits until something can be read (true), the timeout passes (false), or the other side is gone (true). */
    bool waitReadable(int timeoutMs) {
#ifdef _WIN32
        return WaitForSingleObject(h_, (DWORD)timeoutMs) == WAIT_OBJECT_0;
#else
        struct pollfd p{ fd_, POLLIN, 0 };
        int r = ::poll(&p, 1, timeoutMs);
        return r != 0;   // readable, or an error (the next read() reports it)
#endif
    }
    void disconnect() {
#ifdef _WIN32
        if (h_ != INVALID_HANDLE_VALUE) {
            FlushFileBuffers(h_);
            DisconnectNamedPipe(h_);
        }
#else
        if (fd_ >= 0) { ::shutdown(fd_, SHUT_RDWR); ::close(fd_); fd_ = -1; }
#endif
    }
    void destroy() {
#ifdef _WIN32
        if (h_ != INVALID_HANDLE_VALUE) { CloseHandle(h_); h_ = INVALID_HANDLE_VALUE; }
#else
        disconnect();
#endif
    }

#ifdef _WIN32
    HANDLE h_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

/** Creates a pipe and waits for the other side to connect. inbound = the other side writes to us. */
class Listener {
public:
    ~Listener() { close(); }

    bool listen(const std::string& name, bool inbound) {
        close();
        inbound_ = inbound;
        name_ = name;
#ifdef _WIN32
        std::string path = "\\\\.\\pipe\\" + name;
        DWORD access = inbound ? PIPE_ACCESS_INBOUND : PIPE_ACCESS_OUTBOUND;
        conn_.h_ = CreateNamedPipeA(path.c_str(), access,
                                    PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                    1, 65536, 65536, 0, nullptr);
        return conn_.valid();
#else
        char path[sizeof(sockaddr_un::sun_path)];
        std::snprintf(path, sizeof(path), "%s/%s", socketDir(), name.c_str());
        mkdir(socketDir(), 0700);
        ::unlink(path);   // a socket left by an earlier run
        fd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd_ < 0) return false;
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
        if (::bind(fd_, (sockaddr*)&addr, sizeof(addr)) != 0 || ::listen(fd_, 4) != 0) { ::close(fd_); fd_ = -1; return false; }
        std::memcpy(path_, path, sizeof(path_));
        return true;
#endif
    }

    /** Waits for the other side (Windows: ConnectNamedPipe; Linux: accept). False = try again later. */
    bool accept() {
#ifdef _WIN32
        if (!conn_.valid()) return false;
        if (ConnectNamedPipe(conn_.h_, nullptr)) return true;
        DWORD err = GetLastError();
        if (err == ERROR_PIPE_CONNECTED) return true;
        if (err == ERROR_NO_DATA || err == ERROR_BROKEN_PIPE) { DisconnectNamedPipe(conn_.h_); }
        return false;
#else
        if (fd_ < 0) return false;
        for (;;) {
            int c = ::accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC);
            if (c >= 0) { conn_.fd_ = c; return true; }
            if (errno == EINTR || errno == ECONNABORTED) continue;
            return false;
        }
#endif
    }

    Conn& conn() { return conn_; }
    bool valid() const { return conn_.valid(); }

    void disconnect() {
        conn_.disconnect();
#ifndef _WIN32
        // The listening socket stays; accept() picks up the next connection (Lua reconnects once a second).
        if (fd_ < 0) listen(name_, inbound_);
#endif
    }

    void close() {
        conn_.destroy();
#ifndef _WIN32
        if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
        if (path_[0]) { ::unlink(path_); path_[0] = 0; }
#endif
    }

private:
    Conn conn_;
    bool inbound_ = true;
    std::string name_;
#ifndef _WIN32
    int fd_ = -1;
    char path_[108] = {};
#endif
};

}  // namespace hnpipe

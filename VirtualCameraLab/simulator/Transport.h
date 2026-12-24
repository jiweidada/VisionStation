#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "Camera.h"
#include <array>
#include <stdexcept>

namespace vs {
using Bytes = unsigned char;
inline U32 read16(const Bytes *p) { return (U32(p[0]) << 8) | p[1]; }
inline U32 read32(const Bytes *p) { return read16(p) << 16 | read16(p + 2); }
inline void put16(Bytes *p, U32 v) { p[0] = v >> 8; p[1] = v; }
inline void put32(Bytes *p, U32 v) { put16(p, v >> 16); put16(p + 2, v); }

class Socket {
    SOCKET fd;
public:
    Socket(const std::string &ip, unsigned short port);
    Socket(const Socket &) = delete;
    Socket &operator=(const Socket &) = delete;
    ~Socket() { closesocket(fd); }
    int receive(Bytes *p, int size, sockaddr_in &src);
    bool send(const Bytes *p, int size, sockaddr_in dest) const {
        return sendto(fd, reinterpret_cast<const char *>(p), size, 0,
                      reinterpret_cast<sockaddr *>(&dest), sizeof dest) == size;
    }
};

struct ImageSettings {
    U32 x, y, width, height, format, sensorWidth;
    double gainDb;
    bool bigEndian;
};

class Transmitter {
    Socket socket;
    HANDLE timer;
    std::vector<Bytes> data;
    void pace(long microseconds);
public:
    explicit Transmitter(const std::string &ip);
    ~Transmitter() { if (timer) CloseHandle(timer); }
    bool send(const Sample &sample, const ImageSettings &settings, unsigned frameId,
              const sockaddr_in &dest, unsigned packetSize);
};
}

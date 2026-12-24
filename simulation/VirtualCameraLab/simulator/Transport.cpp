#include "Transport.h"
#include <arv.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace vs {
Socket::Socket(const std::string &ip, unsigned short port) {
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &local.sin_addr) != 1)
        throw std::runtime_error("Invalid local IPv4 address");
    fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == INVALID_SOCKET) throw std::runtime_error("UDP socket failed");
    BOOL exclusive = TRUE;
    if (setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<char *>(&exclusive),
                   sizeof exclusive) || bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof local)) {
        const int error = WSAGetLastError();
        closesocket(fd);
        throw std::runtime_error("Cannot bind " + ip + ":" + std::to_string(port) +
                                 ", Winsock " + std::to_string(error));
    }
}

int Socket::receive(Bytes *p, int size, sockaddr_in &src) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    timeval wait{0, 3000};
    int rc = select(0, &set, nullptr, nullptr, &wait);
    if (rc < 0) throw std::runtime_error("UDP select failed");
    if (!rc) return 0;
    int length = sizeof src;
    rc = recvfrom(fd, reinterpret_cast<char *>(p), size, 0,
                  reinterpret_cast<sockaddr *>(&src), &length);
    if (rc >= 0) return rc;
    const int e = WSAGetLastError();
    if (e == WSAEMSGSIZE || e == WSAECONNRESET) return 0;
    throw std::runtime_error("GVCP receive failed " + std::to_string(e));
}

Transmitter::Transmitter(const std::string &ip) : socket(ip, 0) {
    // A high-resolution timer avoids changing the system timer period.
    timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                   TIMER_MODIFY_STATE | SYNCHRONIZE);
}

void Transmitter::pace(long us) {
    LARGE_INTEGER delay{};
    delay.QuadPart = -10LL * us;
    if (!timer || !SetWaitableTimer(timer, &delay, 0, nullptr, nullptr, FALSE) ||
        WaitForSingleObject(timer, 10) == WAIT_FAILED) Sleep(1);
}

bool Transmitter::send(const Sample &sample, const ImageSettings &s, unsigned frameId,
                       const sockaddr_in &dest, unsigned packetSize) {
    std::array<Bytes, 256> lut{};
    const double factor = std::pow(10., s.gainDb / 20.);
    for (unsigned i = 0; i < lut.size(); ++i)
        lut[i] = static_cast<Bytes>(std::min(255L, std::lround(i * factor)));
    const bool rgb = s.format == ARV_PIXEL_FORMAT_RGB_8_PACKED;
    const bool bayer = s.format == ARV_PIXEL_FORMAT_BAYER_RG_8 ||
                       s.format == ARV_PIXEL_FORMAT_BAYER_RG_10 ||
                       s.format == ARV_PIXEL_FORMAT_BAYER_RG_12;
    const bool ten = s.format == ARV_PIXEL_FORMAT_BAYER_RG_10 || s.format == ARV_PIXEL_FORMAT_MONO_10;
    const unsigned bytes = ARV_PIXEL_FORMAT_BIT_PER_PIXEL(s.format)/8;
    data.resize(s.width * s.height * bytes);
    auto *out = data.data();
    for (unsigned y = 0; y < s.height; ++y) {
        const auto *in = &sample.bgra[((s.y + y) * s.sensorWidth + s.x) * 4];
        for (unsigned x = 0; x < s.width; ++x, in += 4) {
            const unsigned r = lut[in[2]], g = lut[in[1]], b = lut[in[0]];
            if (rgb) { *out++ = r; *out++ = g; *out++ = b; continue; }
            // Even origins keep the upper-left Bayer cell red. Unpacked 10/12 bit
            // formats use low-aligned words, with the 8-bit sensor range expanded.
            unsigned value = bayer ? ((y & 1) ? ((x & 1) ? b : g) : ((x & 1) ? g : r))
                                   : (77 * r + 150 * g + 29 * b + 128) >> 8;
            if (bytes == 2) {
                value = (value * (ten ? 1023u : 4095u) + 127u) / 255u;
                *out++ = s.bigEndian ? value >> 8 : value;
                *out++ = s.bigEndian ? value : value >> 8;
                continue;
            }
            *out++ = value;
        }
    }

    // GVSP, 16-bit block ID, 24-bit packet ID. The device clock ticks in nanoseconds.
    std::array<Bytes, 9000> p{};
    put16(&p[2], frameId);
    put32(&p[4], 1u << 24);
    put16(&p[10], 1);
    put32(&p[12], sample.timeNs >> 32);
    put32(&p[16], sample.timeNs);
    put32(&p[20], s.format);
    put32(&p[24], s.width);
    put32(&p[28], s.height);
    put32(&p[32], s.x);
    put32(&p[36], s.y);
    if (!socket.send(p.data(), 44, dest)) return false;
    // Let the receiver handle the leader before filling its UDP queue.
    pace(1200);
    unsigned packetId = 1, burst = 0;
    const auto started = Clock::now();
    const unsigned payload = packetSize - 36; // IPv4 + UDP + GVSP
    for (unsigned offset = 0; offset < data.size();) {
        const unsigned count = std::min(payload, static_cast<unsigned>(data.size() - offset));
        if (burst + count > 65536) {
            // Use a deadline per burst so late timer wakeups do not accumulate.
            const auto target = started + std::chrono::microseconds(offset / 80);
            auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(target - Clock::now());
            if (remaining.count() > 0) pace(static_cast<long>(remaining.count()));
            else SwitchToThread();
            burst = 0;
        }
        put32(&p[4], (3u << 24) | packetId++);
        std::memcpy(&p[8], &data[offset], count);
        if (!socket.send(p.data(), count + 8, dest)) return false;
        offset += count;
        burst += count;
    }
    put32(&p[4], (2u << 24) | packetId);
    put32(&p[8], 1);
    put32(&p[12], s.height);
    return socket.send(p.data(), 16, dest);
}
}

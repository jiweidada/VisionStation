#include "Transport.h"
#include <arv.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <memory>
#include <utility>

namespace vs {
namespace {
using namespace std::chrono_literals;
enum Register : U32 {
    heartbeat = 0x938, control = 0xa00, hostPort = 0xd00, packetSize = 0xd04,
    destination = 0xd18,
    width = 0x2000, height = 0x2004, left = 0x2008, top = 0x200c, format = 0x2010,
    exposure = 0x2014, gain = 0x2018, period = 0x201c, acquisition = 0x2020,
    mode = 0x2024, trigger = 0x2028, software = 0x202c, gainLimit = 0x2030
};
enum Status : U32 {
    ok = 0, unsupported = 0x8001, invalid = 0x8002, badAddress = 0x8003,
    readOnly = 0x8004, denied = 0x8006, busy = 0x8007, notReady = 0x800f
};

bool samePeer(const sockaddr_in &a, const sockaddr_in &b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

class Device {
    Sensor &sensor;
    const Profile &profile;
    Socket controlSocket;
    Transmitter stream;
    std::unique_ptr<ArvFakeCamera, decltype(&g_object_unref)> memory;
    size_t xmlSize = 0;
    sockaddr_in owner{};
    Clock::time_point lastContact{}, nextFrame{};
    U64 sequence = 0;
    unsigned frameId = 0;
    std::optional<Request> pending;
    ImageSettings image{};
    std::ofstream events, frames;
    // Only a retry of the same write from the same controller may reuse its previous ACK.
    struct LastWrite {
        sockaddr_in peer{};
        std::array<Bytes, 16> packet{};
        Clock::time_point time{};
        Status status = ok;
    } lastWrite;

    U32 get(U32 addr) const {
        guint32 value{};
        if (!arv_fake_camera_read_register(memory.get(), addr, &value))
            throw std::runtime_error("Invalid internal register read");
        return value;
    }
    void set(U32 addr, U32 value) {
        if (!arv_fake_camera_write_register(memory.get(), addr, value))
            throw std::runtime_error("Invalid internal register write");
    }
    void label(U32 addr, const std::string &value, unsigned capacity) {
        if (value.size() >= capacity) throw std::runtime_error("Camera label too long");
        std::string bytes = value;
        bytes.resize(capacity, '\0');
        if (!arv_fake_camera_write_memory(memory.get(), addr, capacity, bytes.data()))
            throw std::runtime_error("Failed to initialize camera labels");
    }
    void stop() {
        set(acquisition, 0);
        sensor.cancel();
        pending.reset();
    }
    void release(const char *reason) {
        stop();
        set(hostPort, 0);
        set(destination, 0);
        set(control, 0);
        set(heartbeat, 3000);
        lastWrite = {};
        owner = {};
        events << "RELEASE " << reason << std::endl;
    }
    void request() {
        const auto now = Clock::now();
        pending = Request{++sequence, get(exposure), now};
        image = {get(left), get(top), get(width), get(height), get(format),
                 profile.sensorWidth, double(get(gain))/profile.gainScale, (get(packetSize) & 0x20000000u)!=0};
        sensor.submit(*pending);
    }

    Status write(const sockaddr_in &peer, U32 addr, U32 value) {
        if (addr == control) {
            if (owner.sin_port && !samePeer(peer, owner)) return denied;
            if (value > 2) return invalid;
            if (!value) { release("closed"); return ok; }
            owner = peer;
            lastContact = Clock::now();
            events << "OPEN port=" << ntohs(peer.sin_port) << std::endl;
            set(control, value);
            return ok;
        }
        if (!samePeer(peer, owner) || !owner.sin_port) return denied;
        const bool running = get(acquisition) != 0;
        if (running && addr != acquisition && addr != software && addr != exposure &&
            addr != gain && addr != period && addr != heartbeat) return busy;
        switch (addr) {
        case heartbeat: if (value < 500 || value > 60000) return invalid; break;
        case hostPort: if (value > 65535) return invalid; break;
        case destination:
            if (value != 0 && value != ntohl(peer.sin_addr.s_addr)) return denied;
            break;
        case packetSize:
            if ((value & 0xffff) < 576 || (value & 0xffff) > 9000 || (value & 0x80000000)) return invalid;
            break;
        case width: if (!value || value%profile.increment || value > profile.sensorWidth - get(left)) return invalid; break;
        case height: if (!value || value%profile.increment || value > profile.sensorHeight - get(top)) return invalid; break;
        case left: if (value%profile.increment || value > profile.sensorWidth - get(width)) return invalid; break;
        case top: if (value%profile.increment || value > profile.sensorHeight - get(height)) return invalid; break;
        case format:
            if (!profile.maxGain(value) || get(gain) > profile.maxGain(value)) return invalid;
            set(gainLimit, profile.maxGain(value));
            break;
        case exposure: if (value < profile.exposureMin || value > profile.exposureMax) return invalid; break;
        case gain: if (value > get(gainLimit)) return invalid; break;
        case period: if (value < profile.minPeriod || value > 1000000) return invalid; break;
        case mode: if (value != 1 && value != 2) return invalid; break;
        case trigger: if (value > 1) return invalid; break;
        case acquisition:
            if (!value) { stop(); return ok; }
            if (value != 1) return invalid;
            if (!get(destination) || !get(hostPort)) return notReady;
            if (running) return busy;
            nextFrame = Clock::now() + 30ms;
            break;
        case software:
            if (value != 1) return invalid;
            if (!running || !get(trigger)) return notReady;
            if (pending) return busy;
            request();
            return ok;
        default: return readOnly;
        }
        set(addr, value);
        return ok;
    }

    void process(const Bytes *p, int length, const sockaddr_in &peer) {
        // GVCP header: key, flags, command, payload length, request id.
        if (length < 8 || p[0] != 0x42 || read16(p + 4) != U32(length - 8)) return;
        const U32 cmd = read16(p + 2);
        const U32 id = read16(p + 6);
        const U32 addr = length >= 12 ? read32(p + 8) : 0;
        if (samePeer(owner, peer) && cmd != 2) lastContact = Clock::now();
        std::array<Bytes, 548> reply{};
        U32 count = 0;
        Status result = ok;
        switch (cmd) {
        case 2: // discovery
            if (length != 8) return;
            count = 248;
            arv_fake_camera_read_memory(memory.get(), 0, count, &reply[8]);
            break;
        case 0x80: // READREG
            if (length < 12 || length > 520 || length % 4) { result = invalid; break; }
            for (int i = 8; i < length; i += 4) {
                U32 a = read32(p + i);
                if ((a & 3) || a > ARV_FAKE_CAMERA_MEMORY_SIZE - 4) { result = badAddress; break; }
                put32(&reply[i], get(a));
                count += 4;
            }
            break;
        case 0x84: { // READMEM (GenICam XML can end on a partial word)
            if (length != 16) { result = invalid; break; }
            U32 n = read32(p + 12);
            const U64 end = U64(ARV_FAKE_CAMERA_MEMORY_SIZE) + xmlSize;
            if (!n || n > 536 || addr >= end || U64(addr) + n > ((end + 3) & ~U64(3))) {
                result = badAddress;
                break;
            }
            put32(&reply[8], addr);
            if (!arv_fake_camera_read_memory(memory.get(), addr, n, &reply[12])) result = badAddress;
            count = n + 4;
            break;
        }
        case 0x82: // WRITEREG
        case 0x86: { // WRITEMEM, one complete 32-bit register
            if (length != 16) { result = invalid; break; }
            auto now = Clock::now();
            if (samePeer(lastWrite.peer, peer) && now - lastWrite.time < 1s &&
                std::memcmp(lastWrite.packet.data(), p, 16) == 0) {
                result = lastWrite.status;
            } else {
                result = write(peer, addr, read32(p + 12));
                if (samePeer(peer, owner)) {
                    lastWrite.peer = peer;
                    lastWrite.time = now;
                    lastWrite.status = result;
                    std::memcpy(lastWrite.packet.data(), p, 16);
                }
            }
            put32(&reply[8], cmd == 0x82 ? 1 : addr);
            count = 4;
            break;
        }
        default: result = unsupported;
        }
        if (result != ok) count = 0;
        put16(&reply[0], result);
        put16(&reply[2], cmd + 1);
        put16(&reply[4], count);
        put16(&reply[6], id);
        if (p[1] & 1) controlSocket.send(reply.data(), count + 8, peer);
    }

    void acquire() {
        if (!get(acquisition)) return;
        auto now = Clock::now();
        if (!pending && !get(trigger) && now >= nextFrame) {
            request();
            const std::chrono::microseconds interval(get(period));
            nextFrame += interval;
            if (nextFrame <= now) nextFrame = now + interval;
        }
        if (!pending) return;
        if (now - pending->issued >= 1s) {
            events << "SENSOR_TIMEOUT request=" << pending->id << std::endl;
            sensor.cancel();
            pending.reset();
            if (get(mode) == 2) stop();
            return;
        }
        auto sample = sensor.take();
        if (!sample || sample->id != pending->id || sample->captured < pending->issued) return;
        sockaddr_in target = owner;
        target.sin_port = htons(get(hostPort));
        frameId = frameId % 65535 + 1;
        bool sent = stream.send(*sample, image, frameId, target, get(packetSize) & 0xffff);
        if (!sent) events << "SEND_ERROR frame=" << frameId << std::endl;
        if (frames.is_open()) {
            auto us = std::chrono::duration_cast<std::chrono::microseconds>(sample->captured - pending->issued);
            frames << frameId << ',' << pending->id << ',' << sample->timeNs << ',' << us.count()
                   << ',' << pending->exposureUs << ',' << image.gainDb << ',' << sent << '\n';
        }
        pending.reset();
        if (get(mode) == 2) stop();
    }

public:
    Device(Sensor &sensor, const Options &opt)
        : sensor(sensor), profile(opt.profile), controlSocket(opt.address, 3956), stream(opt.address),
          memory(arv_fake_camera_new_full(opt.serial.c_str(), opt.xmlFile.c_str()), g_object_unref),
          events(opt.eventFile) {
        if (!memory || !arv_fake_camera_get_genicam_xml(memory.get(), &xmlSize) || !xmlSize)
            throw std::runtime_error("Cannot load camera.xml");
        label(0x48, Vendor, 32);
        label(0x68, profile.identity, 32);
        label(0x88, "2.0.0", 32);
        label(0xa8, "Webots simulation / " + profile.brand, 48);
        label(0x2100, profile.brand, 16);
        label(0x2110, profile.reference, 32);
        label(0xe8, "Webots", 16);
        label(0x200, "Local:camera.xml;10000;" + hexSize(), 512);
        set(0, 0x00010002);
        set(4, 0x80000000);
        set(8, 0x0200);
        set(12, g_str_hash(opt.serial.c_str()));
        set(0x10, 1);
        set(0x14, 1);
        set(0x24, ntohl(inet_addr(opt.address.c_str())));
        set(0x34, 0xff000000);
        set(width, profile.width);
        set(height, profile.height);
        set(left, (profile.sensorWidth-profile.width)/2);
        set(top, (profile.sensorHeight-profile.height)/2);
        set(format, profile.formats.front().first);
        set(gainLimit, profile.formats.front().second);
        set(exposure, 10000);
        set(period, 200000);
        // GevSCPSBigEndian is bit 2 in the big-endian GenICam register map.
        set(packetSize, 0x20000000u | 8192u);
        set(mode, 1);
        if (opt.record) {
            frames.open("../../frames.csv");
            frames << "frame,request,simulation_ns,capture_latency_us,exposure_us,gain_db,sent\n";
        }
        events << "READY " << Vendor << " " << profile.identity << " " << opt.serial << " " << opt.address << std::endl;
    }
    std::string hexSize() const {
        char size[24];
        std::snprintf(size, sizeof size, "%x", static_cast<unsigned>(xmlSize));
        return size;
    }
    void run() {
        sensor.ready = true;
        while (!sensor.quit) {
            sockaddr_in peer{};
            std::array<Bytes, 548> command{};
            int length = controlSocket.receive(command.data(), command.size(), peer);
            if (owner.sin_port && Clock::now() - lastContact >= std::chrono::milliseconds(get(heartbeat)))
                release("heartbeat timeout");
            if (length > 0 && (ntohl(peer.sin_addr.s_addr) >> 24) == 127)
                process(command.data(), length, peer);
            acquire();
        }
        stop();
        events << "STOP requests=" << sequence << " lastFrame=" << frameId << std::endl;
    }
};
}

void serve(Sensor &sensor, const Options &options) {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("Winsock unavailable");
    try { Device(sensor, options).run(); }
    catch (...) { WSACleanup(); throw; }
    WSACleanup();
}
}

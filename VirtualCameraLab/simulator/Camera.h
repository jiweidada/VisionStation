#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace vs {
using Clock = std::chrono::steady_clock;
using U32 = std::uint32_t;
using U64 = std::uint64_t;
constexpr char Vendor[] = "VisionStation";

struct Profile {
    std::string identity, brand, reference;
    U32 sensorWidth, sensorHeight, width, height, increment;
    U32 exposureMin, exposureMax, gainScale, minPeriod;
    std::vector<std::pair<U32, U32>> formats; // PFNC, maximum raw gain for this layout
    U32 maxGain(U32 format) const {
        for (auto [f, limit] : formats) if (f == format) return limit;
        return 0;
    }
};
Profile loadProfile(const char *fileName = "camera.ini");

struct Options {
    std::string address;
    std::string serial;
    bool record;
    Profile profile;
    std::string xmlFile = "camera.xml";
    std::string eventFile = "../../camera.log";
};

struct Request {
    U64 id;
    U32 exposureUs;
    Clock::time_point issued;
};

struct Sample {
    U64 id, timeNs;
    Clock::time_point captured;
    std::vector<unsigned char> bgra;
};

// Webots owns the sensor. The network thread only exchanges requests and copied frames.
// Cancelling an exposure removes both halves, including a late sample with the old id.
class Sensor {
    std::mutex lock;
    std::optional<Request> request;
    std::optional<Sample> sample;

public:
    std::atomic<bool> quit{false};
    std::atomic<bool> ready{false};

    void submit(Request r) {
        std::lock_guard guard(lock);
        sample.reset();
        request = r;
    }
    std::optional<Request> current() {
        std::lock_guard guard(lock);
        return request;
    }
    void publish(Sample s) {
        std::lock_guard guard(lock);
        if (request && request->id == s.id) {
            sample = std::move(s);
            request.reset();
        }
    }
    std::optional<Sample> take() {
        std::lock_guard guard(lock);
        auto result = std::move(sample);
        sample.reset();
        return result;
    }
    void cancel() {
        std::lock_guard guard(lock);
        request.reset();
        sample.reset();
    }
};

void serve(Sensor &sensor, const Options &options);
}

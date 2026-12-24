#include "Camera.h"
#include <arv.h>
#include <memory>
#include <stdexcept>

namespace vs {
Profile loadProfile(const char *fileName) {
    std::unique_ptr<GKeyFile, decltype(&g_key_file_free)> file(g_key_file_new(), g_key_file_free);
    if (!g_key_file_load_from_file(file.get(), fileName, G_KEY_FILE_NONE, nullptr))
        throw std::runtime_error("Cannot load camera.ini");
    auto number = [&](const char *field) -> U32 {
        int value = g_key_file_get_integer(file.get(), "camera", field, nullptr);
        if (value <= 0) throw std::runtime_error(std::string("Invalid value for ") + field);
        return U32(value);
    };
    auto text = [&](const char *field) -> std::string {
        std::unique_ptr<char, decltype(&g_free)> s(
            g_key_file_get_string(file.get(), "camera", field, nullptr), g_free);
        if (!s || !s.get()[0]) throw std::runtime_error(std::string("Missing ") + field);
        return s.get();
    };
    Profile p{text("identity"), text("brand"), text("reference"), number("sensorWidth"),
              number("sensorHeight"), number("width"), number("height"), number("increment"),
              number("exposureMin"), number("exposureMax"), number("gainScale"), number("minPeriod"), {}};
    if (p.sensorWidth > 4096 || p.sensorHeight > 4096 || p.width > p.sensorWidth ||
        p.height > p.sensorHeight || p.increment > 2 || p.width % p.increment ||
        p.height % p.increment || (p.sensorWidth-p.width) % (2*p.increment) ||
        (p.sensorHeight-p.height) % (2*p.increment) || p.exposureMin > 10000 ||
        p.exposureMax < 10000 || p.exposureMax > 10000000 || p.minPeriod > 200000 ||
        p.minPeriod < 1000 || p.gainScale > 10)
        throw std::runtime_error("Invalid profile geometry or parameter limits");
    gsize n=0, m=0;
    std::unique_ptr<gint[], decltype(&g_free)> ids(
        g_key_file_get_integer_list(file.get(),"camera","formats",&n,nullptr),g_free);
    std::unique_ptr<gint[], decltype(&g_free)> limits(
        g_key_file_get_integer_list(file.get(),"camera","gainLimits",&m,nullptr),g_free);
    if (!ids || !limits || n != m || n == 0) throw std::runtime_error("Invalid format list");
    for (gsize i=0; i<n; ++i) {
        switch (ids[i]) {
        case ARV_PIXEL_FORMAT_BAYER_RG_8:
        case ARV_PIXEL_FORMAT_BAYER_RG_10:
        case ARV_PIXEL_FORMAT_BAYER_RG_12:
            if (p.increment != 2) throw std::runtime_error("Bayer requires even offsets");
            break;
        case ARV_PIXEL_FORMAT_RGB_8_PACKED:
        case ARV_PIXEL_FORMAT_MONO_8:
        case ARV_PIXEL_FORMAT_MONO_10:
        case ARV_PIXEL_FORMAT_MONO_12: break;
        default: throw std::runtime_error("Unsupported PFNC format");
        }
        if (limits[i] < 1 || U32(limits[i]) > 60*p.gainScale || p.maxGain(ids[i]))
            throw std::runtime_error("Invalid gain or duplicate entry");
        p.formats.emplace_back(ids[i],limits[i]);
    }
    return p;
}
}

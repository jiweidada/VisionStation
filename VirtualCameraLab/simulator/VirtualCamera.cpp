#include "Camera.h"
#include <webots/camera.h>
#include <webots/keyboard.h>
#include <webots/robot.h>
#include <webots/supervisor.h>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace vs;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

void place(const char *name, double x, double y, double z) {
    const auto node = wb_supervisor_node_get_from_def(name);
    if (!node) throw std::runtime_error(name);
    const double xyz[]{x, y, z};
    wb_supervisor_field_set_sf_vec3f(wb_supervisor_node_get_field(node, "translation"), xyz);
}

void position(char **argv, int slot) {
    const double dx = -std::stod(argv[5 + 2 * (slot - 1)]) * .001;
    const double dy =  std::stod(argv[4 + 2 * (slot - 1)]) * .001;
    place("XY_X", .156 + dx, 0, 0);
    place("XY_DECK", dx, dy, 0);
    place("CARRIER_A", .156 + dx, dy, .040);
}

void run(int argc, char **argv) {
    // The launcher appends the device options after the 16 pairs of tray coordinates.
    if (argc != 40 || std::strcmp(argv[1], "soic16") || std::stoi(argv[3]) != 16)
        throw std::runtime_error("Expected SOIC-16 world with camera arguments");
    Options options{argv[36], argv[37], std::string(argv[39]) == "test", loadProfile()};
    const auto &model = options.profile;
    int slot = std::stoi(argv[38]);
    if (slot < 1 || slot > 16) throw std::runtime_error("Slot must be 1..16");
    const int dt = static_cast<int>(wb_robot_get_basic_time_step());
    const auto camera = wb_robot_get_device("camera");
    if (!camera || wb_camera_get_width(camera) != int(model.sensorWidth) ||
        wb_camera_get_height(camera) != int(model.sensorHeight))
        throw std::runtime_error("Webots resolution differs from profile " + model.identity);
    const std::size_t frameBytes = std::size_t(model.sensorWidth) * model.sensorHeight * 4;

    position(argv, slot);
    wb_keyboard_enable(dt);
    wb_camera_enable(camera, dt);
    for (int i = 0; i < 4; ++i)
        if (wb_robot_step(dt) < 0) return;
    wb_camera_save_image(camera, "../../sensor.png", 100);
    wb_supervisor_export_image("../../scene.png", 100);
    Sensor sensor;
    std::exception_ptr failure;
    std::thread network([&] {
        try { serve(sensor, options); }
        catch (...) { failure = std::current_exception(); sensor.quit = true; }
    });
    bool finish = false, announced = false;
    auto shutdown = [&] { sensor.quit = true; network.join(); };
    try {
        U64 active = 0;
        int steps = 0;
        double exposure = wb_camera_get_exposure(camera);
        while (!sensor.quit && wb_robot_step(dt) != -1) {
            if (fs::exists("../../done")) { finish = true; break; }
            if (sensor.ready && !announced) {
                std::ofstream("../../ready") << options.serial << '\n';
                std::cout << model.identity << " " << options.serial << " @ " << options.address
                          << "   Left/Right: move tray" << std::endl;
                announced = true;
            }
            // The keys move the tray in the standalone world only. No PLC link is involved.
            const int key = wb_keyboard_get_key();
            auto req = sensor.current();
            if (!req) {
                active = 0;
                if (key == WB_KEYBOARD_LEFT || key == WB_KEYBOARD_RIGHT) {
                    slot = (slot - 1 + (key == WB_KEYBOARD_RIGHT ? 1 : 15)) % 16 + 1;
                    position(argv, slot);
                    std::cout << "Slot " << slot << std::endl;
                }
                if (options.record) std::this_thread::sleep_for(10ms);
                continue;
            }
            if (active != req->id) {
                active = req->id;
                // Webots models relative brightness, not a physical integration interval.
                const double target = req->exposureUs / 10000.0;
                const bool changed = std::abs(exposure - target) > 1e-6;
                if (changed) wb_camera_set_exposure(camera, target);
                exposure = target;
                steps = changed ? 2 : 1;
                continue;
            }
            if (steps > 0 && --steps > 0) continue;
            // A controlled fault in test copies only: keep servicing GVCP without a sample.
            if (options.record && fs::exists("../../hold-sensor")) continue;
            const auto *frame = wb_camera_get_image(camera);
            if (!frame) continue;
            const U64 stamp = static_cast<U64>(std::llround(wb_robot_get_time() * 1e9));
            Sample sample{active, stamp, Clock::now(), {frame, frame + frameBytes}};
            if (options.record && fs::exists("../../save-next")) {
                const std::string file = "../../source-" + std::to_string(stamp) + ".bgra";
                std::ofstream out(file, std::ios::binary);
                out.write(reinterpret_cast<const char *>(frame), frameBytes);
                out.close();
                if (!out) throw std::runtime_error("Cannot write sensor reference");
                fs::remove("../../save-next");
            }
            sensor.publish(std::move(sample));
        }
    } catch (...) { shutdown(); throw; }
    shutdown();
    if (failure) std::rethrow_exception(failure);
    if (finish) wb_supervisor_simulation_quit(0);
}
}

int main(int argc, char **argv) {
    wb_robot_init();
    int code = 0;
    try { run(argc, argv); }
    catch (const std::exception &e) {
        std::cerr << "VirtualCamera: " << e.what() << std::endl;
        std::ofstream("../../error.txt") << e.what() << '\n';
        wb_supervisor_simulation_quit(1);
        code = 1;
    }
    wb_robot_cleanup();
    return code;
}

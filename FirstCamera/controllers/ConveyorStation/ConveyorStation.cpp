// 定位孔载盘工位：用仿真时间做等距分度，不依赖电脑帧率。
#include <webots/Camera.hpp>
#include <webots/Field.hpp>
#include <webots/Keyboard.hpp>
#include <webots/Node.hpp>
#include <webots/Supervisor.hpp>

#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

namespace {
constexpr double pitch = 0.640;  // 盘距，单位米
constexpr double beltPitch = 0.080;
constexpr double dwell = 2.4;    // 停稳供观察、拍照
constexpr double travel = 3.2;   // 走完一个盘距
constexpr double cycle = dwell + travel;
constexpr double settle = 0.16;  // 到位后再等几帧，避免拍到前一次运动的图像

webots::Field *position(webots::Supervisor &station, const char *name) {
  auto *node = station.getFromDef(name);
  return node ? node->getField("translation") : nullptr;
}

void moveTo(webots::Field *field, double y) {
  const double xyz[] = {0, y, 0};
  field->setSFVec3f(xyz);
}

// 一次只在端罩内回送，工位可见区的零件和盘始终同步。
void advance(const std::array<webots::Field *, 3> &trays, webots::Field *marks,
             int index, double phase) {
  const double t = (phase - dwell) / travel;
  const double distance = phase <= dwell ? 0.0 : pitch * t * t * (3.0 - 2.0 * t);
  for (int i = 0; i < 3; ++i) {
    const double y = std::remainder((i - index) * pitch - distance, 3 * pitch);
    moveTo(trays[i], y);
  }
  moveTo(marks, -std::fmod(distance, beltPitch));
}

void save(webots::Camera &camera, const std::string &folder, char key) {
  const std::string base = folder + "/" + key;
  std::string file = base + ".png";
  std::error_code ec;
  for (int n = 1; std::filesystem::exists(file, ec); ++n)
    file = base + "_" + std::to_string(n) + ".png";
  if (ec || camera.saveImage(file, 100) != 0)
    std::cerr << "Cannot save " << file << std::endl;
  else
    std::cout << "Saved " << file << std::endl;
}
}  // namespace

int main() {
  webots::Supervisor station;
  const int dt = static_cast<int>(station.getBasicTimeStep());
  auto *camera = station.getCamera("camera");
  auto *keys = station.getKeyboard();
  auto *marks = position(station, "BELT_MARKS");
  const std::array<webots::Field *, 3> trays = {
      position(station, "CARRIER_A"), position(station, "CARRIER_B"), position(station, "CARRIER_C")};
  if (!camera || !marks || !trays[0] || !trays[1] || !trays[2]) {
    std::cerr << "Missing camera, belt or tray. Check tray_pockets.wbt." << std::endl;
    return 1;
  }
  camera->enable(dt);
  keys->enable(dt);
  std::cout << "Conveyor | P: hold/resume belt | A/B/C: save current frame" << std::endl;

  // 暂停只冻结输送带，虚拟相机和键盘继续工作。
  std::array<bool, 128> previous{};
  bool paused = false;
  int index = 0;
  double phase = 0;
  bool captured = false;
  while (station.step(dt) != -1) {
    std::array<bool, 128> held{};
    for (int k = keys->getKey(); k != -1; k = keys->getKey()) {
      int key = k & webots::Keyboard::KEY;
      if (k & (webots::Keyboard::CONTROL | webots::Keyboard::ALT))
        continue;
      if (key >= 'a' && key <= 'z')
        key -= 'a' - 'A';
      if (key < 0 || key >= static_cast<int>(held.size()) || held[key])
        continue;
      held[key] = true;
      if (previous[key])
        continue;
      if (key == 'P') {
        paused = !paused;
        std::cout << (paused ? "Belt paused" : "Belt resumed") << std::endl;
      }
      if (key >= 'A' && key <= 'C' && camera->getImage())
        save(*camera, station.getProjectPath(), static_cast<char>(key));
    }
    previous = held;

    // 自动演示只读取到位帧，持续循环不会在磁盘上堆积图片。
    if (!captured && phase >= settle && phase < dwell && camera->getImage()) {
      captured = true;
      std::cout << "Tray " << static_cast<char>('A' + index) << " in position | "
                << camera->getWidth() << " x " << camera->getHeight() << std::endl;
    }
    if (paused)
      continue;
    phase += dt / 1000.0;
    if (phase >= cycle) {
      phase -= cycle;
      index = (index + 1) % 3;
      captured = false;
    }
    advance(trays, marks, index, phase);
  }
  return 0;
}


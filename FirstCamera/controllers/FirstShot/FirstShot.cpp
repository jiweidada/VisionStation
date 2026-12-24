#include <webots/Camera.hpp>
#include <webots/Keyboard.hpp>
#include <webots/Robot.hpp>

#include <array>
#include <filesystem>
#include <iostream>
#include <string>

using namespace webots;

// 同一组样本再次拍摄时保留旧照片，例如 B.png、B_1.png、B_2.png。
static void savePhoto(Camera &camera, const std::string &directory, char label) {
  const std::string base = directory + "/" + label;
  std::string path = base + ".png";
  std::error_code error;
  for (int i = 1; std::filesystem::exists(path, error); ++i)
    path = base + "_" + std::to_string(i) + ".png";

  if (error) {
    std::cerr << "Cannot check " << path << ": " << error.message() << std::endl;
    return;
  }

  if (camera.saveImage(path, 100) == 0)
    std::cout << "Saved " << path << std::endl;
  else
    std::cerr << "Failed to save " << path << std::endl;
}

int main() {
  Robot robot;
  const int timeStep = static_cast<int>(robot.getBasicTimeStep());
  Camera *camera = robot.getCamera("camera");
  if (!camera) {
    std::cerr << "Camera not found" << std::endl;
    return 1;
  }

  Keyboard *keyboard = robot.getKeyboard();
  keyboard->enable(timeStep);
  camera->enable(timeStep);
  const std::string directory = robot.getProjectPath();
  std::array<bool, 3> previous{};
  bool gotFrame = false;

  while (robot.step(timeStep) != -1) {
    if (!camera->getImage())
      continue;
    if (!gotFrame) {
      std::cout << "First frame: " << camera->getWidth()
                << " x " << camera->getHeight() << std::endl;
      std::cout << "Focus the 3D view. Press A, B or C to take a photo." << std::endl;
      gotFrame = true;
    }

    // 每个仿真步读完所有按键，只在按键从松开变成按下时拍照。
    std::array<bool, 3> held{};
    for (int key = keyboard->getKey(); key != -1; key = keyboard->getKey()) {
      int letter = key & Keyboard::KEY;
      if (letter >= 'a' && letter <= 'c')
        letter = letter - 'a' + 'A';
      if (letter < 'A' || letter > 'C')
        continue;

      const int index = letter - 'A';
      held[index] = true;
      if (!previous[index] && !(key & (Keyboard::CONTROL | Keyboard::ALT)))
        savePhoto(*camera, directory, static_cast<char>(letter));
    }
    previous = held;
  }

  return 0;
}

#pragma once
#include "communication/ModbusServer.h"
#include "devices/DeviceManager.h"
#include "process/BatchManager.h"
#include "process/ManualController.h"
#include <webots/Keyboard.hpp>

class MainController {
public:
  explicit MainController(WebotsContext &ctx);
  void scan();
  // 供本机演示与外部 Modbus 客户端共用同一套指令校验和状态机。
  const RegisterMap &registers() const { return registers_; }
  bool keyDown(char key) const { return previous_.at(static_cast<unsigned char>(key)); }
private:
  uint8_t command(Command req);
  void keyboard();
  void latch(const DeviceFault &fault);
  void display();
  WebotsContext &ctx_;
  DeviceManager devices_;
  InterlockManager rules_;
  ProcessEngine engine_;
  ModeManager mode_;
  BatchManager batch_;
  ManualController manual_;
  AlarmManager alarm_;
  RegisterMap registers_;
  ModbusServer server_;
  webots::Keyboard *keys_;
  std::array<bool,128> previous_{};
  std::string lastLabel_;
};

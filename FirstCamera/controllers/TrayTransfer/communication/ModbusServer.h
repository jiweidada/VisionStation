#pragma once
#include "RegisterMap.h"
#include <memory>

// 在仿真步内非阻塞轮询。网络层不调用 Webots API。
class ModbusServer {
public:
  explicit ModbusServer(uint16_t port);
  ~ModbusServer();
  void scan(const RegisterMap &registers);
private:
  struct Impl;
  std::unique_ptr<Impl> impl;
};

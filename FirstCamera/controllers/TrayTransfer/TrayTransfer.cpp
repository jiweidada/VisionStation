// Webots 控制器入口。网络、设备与流程共用同一条仿真线程。
#include "core/MainController.h"
#include <iostream>

int main() try {
  webots::Supervisor simulation;
  WebotsContext context(simulation);
  // Supervisor 发出的仿真重置可能只恢复场景，不重启 C++ 进程。
  // 时间回退时也要重建设备和批次状态，不能拿上一轮的盘号继续驱动新场景。
  for (;;) {
    MainController controller(context);
    double previous=simulation.getTime();
    for (;;) {
      if (simulation.step(context.dt)==-1) return 0;
      const double now=simulation.getTime();
      if (now<previous) break;
      previous=now;
      controller.scan();
    }
  }
} catch (const std::exception &e) {
  std::cerr<<"Station stopped: "<<e.what()<<std::endl;
  return 1;
}

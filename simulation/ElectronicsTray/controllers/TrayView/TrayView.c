// Webots 单独预览工装，不使用原分拣线的控制器或通信端口。
#include <webots/robot.h>
#include <webots/keyboard.h>
#include <webots/camera.h>
#include <webots/supervisor.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "views.h"

static const char *parts[] = {"PICO_BOARD", "CHARGER_BOARD", "SOIC_16", "LQFP_48"};
static const char *pictures[] = {"overview","pico","charger","soic16","lqfp48","overhead","empty"};
static WbFieldRef position, rotation;
static WbNodeRef view, sensor, slots[4];
static WbDeviceTag camera;
static int step, active, present[4] = {1, 1, 1, 1};

static void show(int index) {
  active = index;
  wb_supervisor_field_set_sf_vec3f(position, VIEWS[index]);
  wb_supervisor_field_set_sf_rotation(rotation, VIEWS[index]+3);
}

// 同步开关观察窗口和俯拍相机里的工件，不修改工件的实际坐标。
static void set_part(int i, int on) {
  if (present[i] == on) return;
  wb_supervisor_node_set_visibility(slots[i], view, on);
  wb_supervisor_node_set_visibility(slots[i], sensor, on);
  present[i] = on;
}

static void toggle(void) {
  if (active >= 1 && active <= 4) {
    set_part(active-1, !present[active-1]);
  } else {
    const int fill = !(present[0] || present[1] || present[2] || present[3]);
    for (int i=0;i<4;++i) set_part(i, fill);
  }
}

static int advance(int count) {
  for (int i=0;i<count;++i)
    if (wb_robot_step(step) == -1) return 0;
  return 1;
}

// 固定俯拍相机按需启用。单独保存原图，与 3D 窗口视角无关。
static int capture(const char *path) {
  wb_camera_enable(camera, step);
  if (!advance(3)) return 0;
  int ok = wb_camera_get_image(camera) && wb_camera_save_image(camera, path, 100) == 0;
  wb_camera_disable(camera);
  printf("%s %s\n",ok?"Saved":"Capture failed",path);
  return ok;
}

static int render_set(const char *dir) {
  char path[1024];
  for (int i=0;i<7;++i) {
    show(i==6 ? 0 : i);
    if (i==6) toggle();
    if (!advance(8)) return 1;
    snprintf(path,sizeof path,"%s/%s.png",dir,pictures[i]);
    wb_supervisor_export_image(path,100);
    if (!advance(4)) return 1;
    if (i==5 || i==6) {
      snprintf(path,sizeof path,"%s/aoi_%s.png",dir,i==5?"loaded":"empty");
      if (!capture(path)) return 1;
    }
  }
  toggle();
  show(0);
  return !advance(6);
}

int main(void) {
  wb_robot_init();
  step = (int)wb_robot_get_basic_time_step();
  view = wb_supervisor_node_get_from_def("INSPECTION_VIEW");
  sensor = wb_supervisor_node_get_from_def("AOI_CAMERA");
  position = wb_supervisor_node_get_field(view,"position");
  rotation = wb_supervisor_node_get_field(view,"orientation");
  for (int i=0;i<4;++i)
    slots[i] = wb_supervisor_node_get_from_def(parts[i]);
  camera = wb_robot_get_device("aoi");
  const char *dir = getenv("TRAY_RENDER_DIR");
  if (dir && *dir) {
    const int code = render_set(dir);
    wb_supervisor_simulation_quit(code);
    wb_robot_cleanup();
    return code;
  }
  puts("0 Overview   1 Pico   2 Charger   3 SOIC   4 LQFP   5 Top   E Unload/Load   S Capture");
  wb_keyboard_enable(step);
  int old = -1;
  while (advance(1)) {
    int key = wb_keyboard_get_key();
    if (key < 0) {old=-1; continue;}
    if (key & (WB_KEYBOARD_CONTROL|WB_KEYBOARD_ALT)) continue;
    key &= WB_KEYBOARD_KEY;
    if (key==old) continue;
    old=key;
    if (key>='0' && key<='5') show(key-'0');
    else if (key=='E') toggle();
    else if (key=='S') {
      char path[128];
      time_t t=time(NULL);
      strftime(path,sizeof path,"../../captures/tray_%Y%m%d_%H%M%S.png",localtime(&t));
      capture(path);
    }
  }
  wb_robot_cleanup();
  return 0;
}

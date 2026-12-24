// 四个专用盘共用一个预览控制器。每次拍照只输出一盘，照片不包含窗口文字。
#include <webots/camera.h>
#include <webots/keyboard.h>
#include <webots/robot.h>
#include <webots/supervisor.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "layout.h"

typedef struct {
  WbNodeRef node, slots[MAX_SLOTS];
  WbFieldRef translation;
  bool present[MAX_SLOTS];
  int cursor;
} Tray;

static Tray trays[N_TRAYS];
static WbNodeRef view, sensor;
static WbFieldRef view_xyz, view_rot, sensor_xyz;
static WbDeviceTag camera;
static int step, solo, selected;
static bool overhead;
static int hint_ticks;

static void clear_hint(void) {
  if (hint_ticks) wb_supervisor_set_label(0,"",.02,.02,.039,0xffffff,1,"Arial");
  hint_ticks=0;
}

static bool advance(int count) {
  while (count-- > 0)
    if (wb_robot_step(step) == -1) return false;
  return true;
}

// controllerArgs 取 0 时为四盘总览，1~4 为对应的单盘世界。
static bool load_trays(void) {
  int count = 0;
  for (int i=0; i<N_TRAYS; i++) {
    if (solo && i+1 != solo) continue;
    Tray *t = &trays[i];
    char def[24];
    snprintf(def,sizeof def,"TRAY_%d",i+1);
    t->node = wb_supervisor_node_get_from_def(def);
    if (!t->node) return false;
    t->translation = wb_supervisor_node_get_field(t->node,"translation");
    if (!t->translation) return false;
    for (int j=0; j<capacities[i]; j++) {
      snprintf(def,sizeof def,"SLOT_%02d",j+1);
      t->slots[j] = wb_supervisor_node_get_from_proto_def(t->node,def);
      if (!t->slots[j]) return false;
      t->present[j]=true;
      count++;
    }
  }
  printf("TraySet ready: %d slots. 0 overview   1-4 trays   5 top   E load/empty   Left/Right select   M missing   S capture\n",count);
  return count>0;
}

static void frame(int number, bool top) {
  if (solo) number=solo;
  clear_hint();
  // 近景只显示选中的工装。恢复总览时保留每一盘独立的缺件状态。
  if (number!=selected) {
    for (int i=0;i<N_TRAYS;i++) if (trays[i].node) {
      bool visible=!number || i+1==number;
      wb_supervisor_node_set_visibility(trays[i].node,view,visible);
      if (visible) for (int j=0;j<capacities[i];j++)
        wb_supervisor_node_set_visibility(trays[i].slots[j],view,trays[i].present[j]);
    }
  }
  selected=number;
  overhead=top;
  const double *p=poses[(top ? 2 : 0)+(selected ? 1 : 0)];
  double xyz[3]={p[0],p[1],p[2]};
  if (selected) {
    const double *center=wb_supervisor_field_get_sf_vec3f(trays[selected-1].translation);
    for (int k=0;k<3;k++) xyz[k]+=center[k];
  }
  wb_supervisor_field_set_sf_vec3f(view_xyz,xyz);
  wb_supervisor_field_set_sf_rotation(view_rot,p+3);
}

static bool in_scope(int i) {
  return trays[i].node && (!selected || i==selected-1);
}

// 同步切换主视图与相机里的单个槽位。工件坐标、其他盘和盘体保持不变。
static void set_slot(int i, int j, bool on) {
  Tray *t=&trays[i];
  if (t->present[j]==on) return;
  wb_supervisor_node_set_visibility(t->slots[j],view,on);
  wb_supervisor_node_set_visibility(t->slots[j],sensor,on);
  t->present[j]=on;
}

static void toggle_load(void) {
  clear_hint();
  bool full=true;
  for (int i=0;i<N_TRAYS;i++) if (in_scope(i))
    for (int j=0;j<capacities[i];j++) full &= trays[i].present[j];
  // 满盘时全部移除，有任何缺件时全部补回。
  for (int i=0;i<N_TRAYS;i++) if (in_scope(i))
    for (int j=0;j<capacities[i];j++) set_slot(i,j,!full);
}

static void slot_key(int key) {
  if (!selected) {
    puts("Press 1-4 to select a tray first.");
    return;
  }
  int i=selected-1;
  Tray *t=&trays[i];
  int change=key==WB_KEYBOARD_LEFT ? -1 : (key==WB_KEYBOARD_RIGHT ? 1 : 0);
  int j=t->cursor=(t->cursor+change+capacities[i])%capacities[i];
  if (key=='M') set_slot(i,j,!t->present[j]);
  char msg[80];
  snprintf(msg,sizeof msg,"%s  |  %02d / %02d  |  %s",names[i],j+1,capacities[i],t->present[j]?"loaded":"empty");
  puts(msg);
  wb_supervisor_set_label(0,msg,.02,.02,.039,0xffffff,0,"Arial");
  hint_ticks=2200/step;
}

// 拍照时将仿真相机移到载盘中心，保留 135 mm 工作距离和统一光学参数。
// 给位姿和图像留出同步时间，不依赖当前 3D 视角。
static bool shoot(int i, const char *dir, const char *suffix) {
  const double *center=wb_supervisor_field_get_sf_vec3f(trays[i].translation);
  double pos[3]={center[0],center[1],center[2]+.135};
  wb_supervisor_field_set_sf_vec3f(sensor_xyz,pos);
  if (!advance(2)) return false;
  wb_camera_enable(camera,step);
  if (!advance(3)) return false;
  char path[1024];
  snprintf(path,sizeof path,"%s/%s_%s.png",dir,names[i],suffix);
  bool ok=wb_camera_get_image(camera) && wb_camera_save_image(camera,path,100)==0;
  wb_camera_disable(camera);
  printf("%s %s\n",ok?"Saved":"Capture failed",path);
  return ok && advance(1);
}

static void take_photos(void) {
  static unsigned seq=0;
  char date[48],suffix[72];
  time_t now=time(NULL);
  strftime(date,sizeof date,"%Y%m%d_%H%M%S",localtime(&now));
  snprintf(suffix,sizeof suffix,"%s_%03u",date,++seq);
  for (int i=0;i<N_TRAYS;i++) if (in_scope(i))
    if (!shoot(i,"../../captures",suffix)) break;
}

static bool export_view(const char *dir, const char *name) {
  char path[1024];
  snprintf(path,sizeof path,"%s/%s.png",dir,name);
  if (!advance(6)) return false;
  wb_supervisor_export_image(path,100);
  return advance(3);
}

// 仅在显式设置导出目录时执行。用与按键相同的路径验证逐槽、整盘切换和拍照。
static bool render_set(const char *dir) {
  if (solo) return shoot(solo-1,dir,"solo");
  frame(0,false);
  if (!export_view(dir,"overview")) return false;
  toggle_load();
  if (!export_view(dir,"empty")) return false;
  toggle_load();
  for (int i=0;i<N_TRAYS;i++) {
    frame(i+1,false);
    if (!export_view(dir,names[i]) || !shoot(i,dir,"full")) return false;
    slot_key(WB_KEYBOARD_RIGHT);
    slot_key('M');
    if (!shoot(i,dir,"missing_02")) return false;
    slot_key('M');
    toggle_load();
    if (!shoot(i,dir,"empty")) return false;
    toggle_load();
  }
  frame(0,true);
  return export_view(dir,"top");
}

int main(int argc, char **argv) {
  wb_robot_init();
  step=(int)wb_robot_get_basic_time_step();
  solo=argc>1 ? atoi(argv[1]) : 0;
  selected=solo;
  view=wb_supervisor_node_get_from_def("INSPECTION_VIEW");
  sensor=wb_supervisor_node_get_from_def("AOI_CAMERA");
  camera=wb_robot_get_device("aoi");
  const char *dir=getenv("DEDICATED_TRAY_RENDER");
  bool valid=view && sensor && camera && load_trays();
  if (valid) {
    view_xyz=wb_supervisor_node_get_field(view,"position");
    view_rot=wb_supervisor_node_get_field(view,"orientation");
    sensor_xyz=wb_supervisor_node_get_field(sensor,"translation");
    valid=view_xyz && view_rot && sensor_xyz;
  }
  if (!valid || (dir && *dir)) {
    if (!valid) fprintf(stderr,"Missing tray, slot, viewpoint or camera in the world.\n");
    int result=valid && render_set(dir) ? 0 : 1;
    if (dir && *dir) wb_supervisor_simulation_quit(result);
    wb_robot_cleanup();
    return result;
  }
  wb_keyboard_enable(step);
  int previous=-1;
  while (advance(1)) {
    if (hint_ticks && --hint_ticks==0)
      wb_supervisor_set_label(0,"",.02,.02,.039,0xffffff,1,"Arial");
    int key=wb_keyboard_get_key();
    if (key<0) { previous=-1; continue; }
    if (key & (WB_KEYBOARD_CONTROL|WB_KEYBOARD_ALT)) continue;
    key &= WB_KEYBOARD_KEY;
    if (key==previous) continue;
    previous=key;
    if (key>='0' && key<='4') frame(key-'0',false);
    else if (key=='5') frame(selected,!overhead);
    else if (key=='E') toggle_load();
    else if (key=='M' || key==WB_KEYBOARD_LEFT || key==WB_KEYBOARD_RIGHT) slot_key(key);
    else if (key=='S') take_photos();
  }
  wb_robot_cleanup();
  return 0;
}

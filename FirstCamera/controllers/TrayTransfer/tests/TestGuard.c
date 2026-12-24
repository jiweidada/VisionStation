// 独立验收场景专用。只退出本副本，避免操作用户正在看的 Webots。
#include <webots/robot.h>
#include <webots/supervisor.h>
#include <stdio.h>
#include <time.h>

int main(void) {
  wb_robot_init();
  const time_t start=time(NULL);
  while (wb_robot_step((int)wb_robot_get_basic_time_step())!=-1) {
    // 由独立 Supervisor 读取实际载盘节点，不能只依赖 PLC 自报的 NG 统计。
    static int exported=0;
    FILE *reset=fopen("../../reset","r");
    if (reset) {
      fclose(reset);
      if (rename("../../reset","../../reset-begun")==0) {
        wb_supervisor_simulation_reset();
        continue;
      }
    }
    if (!exported) {
      FILE *existing=fopen("../../positions.txt","r");
      if (existing) { fclose(existing); exported=1; }
    }
    if (!exported) {
      FILE *request=fopen("../../snapshot","r");
      if (request) {
        fclose(request);
        FILE *out=fopen("../../positions.tmp","w");
        if (out) {
          for (char code='A';code<='F';++code) {
            char def[]="CARRIER_A";
            def[8]=code;
            WbNodeRef node=wb_supervisor_node_get_from_def(def);
            if (!node) continue;
            const double *v=wb_supervisor_field_get_sf_vec3f(wb_supervisor_node_get_field(node,"translation"));
            fprintf(out,"%c %.6f %.6f %.6f\n",code,v[0],v[1],v[2]);
          }
          fclose(out);
          wb_supervisor_export_image("../../sorted.png",100);
          rename("../../positions.tmp","../../positions.txt");
          exported=1;
        }
      }
    }
    FILE *done=fopen("../../done","r");
    if (done || difftime(time(NULL),start)>540) {
      if (done) fclose(done);
      wb_supervisor_simulation_quit(0);
      break;
    }
  }
  wb_robot_cleanup();
  return 0;
}

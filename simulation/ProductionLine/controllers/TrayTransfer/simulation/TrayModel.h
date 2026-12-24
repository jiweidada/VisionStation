#pragma once
#include "devices/DeviceSnapshot.h"
#include "WebotsContext.h"
#include <array>
#include <cmath>

// 输送方向为 -Y。载盘从 A 到 F 各经过取盘点一次，进料端没有隐藏的回送。
class TrayModel {
public:
  explicit TrayModel(WebotsContext &ctx) {
    auto *root=ctx.sim.getRoot()->getField("children");
    for (int i=0;i<root->getCount();++i) {
      auto *n=root->getMFNode(i);
      if (n && n->getType()==webots::Node::VIEWPOINT) { view_=n; break; }
    }
    camera_=ctx.sim.getFromDef("TOP_CAMERA");
    if (!view_ || !camera_) throw std::runtime_error("Missing station view or camera");
    for (size_t i=0; i<trays_.size(); ++i) {
      const auto id=std::string("CARRIER_")+char('A'+i);
      trays_[i]=ctx.field(id);
      nodes_[i]=ctx.sim.getFromDef(id);
      // 暂存台和世界坐标系对齐。直接读取模型中的定位面，按槽号依次占用。
      const auto *slot=ctx.field("NG_SLOT_0"+std::to_string(i+1))->getSFVec3f();
      slots_[i]={slot[0],slot[1],slot[2]};
      // Webots 重置仿真不会恢复被 remove 的节点。只在时间归零时补料，
      // 单独重启控制器时仍检查余料位置，防止把旧批次悄悄变成新批次。
      if (ctx.sim.getTime()<=ctx.dt/1000.0) {
        WebotsContext::move(trays_[i],0,double(i)*station::pitch,0);
        setVisible(i,true);
        continue;
      }
      const auto *p=trays_[i]->getSFVec3f();
      if (std::abs(p[1]-double(i)*station::pitch)>station::tolerance ||
          std::abs(p[0])>station::tolerance || std::abs(p[2])>station::tolerance)
        throw std::runtime_error("Check initial tray position: "+id);
    }
  }
  uint16_t ngCount() const { return ngCount_; }
  Point destination(Position pos) const {
    if (pos!=Position::Ng && pos!=Position::NgAbove) return station::point(pos);
    auto pt=slots_.at(ngCount_);
    if (pos==Position::NgAbove) pt.z=station::clearance;
    return pt;
  }
  uint16_t remaining() const { return uint16_t(trays_.size()-index_); }
  // 寄存器 25 用 1–6 表示实物盘号，0 表示已经全部送出。
  uint16_t number() const { return remaining() ? uint16_t(index_+1) : 0; }
  TrayPlace place() const {
    if (!remaining()) return TrayPlace::Transit;
    if (held_) return TrayPlace::Held;
    const double *p=trays_[index_]->getSFVec3f();
    auto at = [&](Point pt) {
      return std::abs(p[0]-pt.x)<=station::tolerance && std::abs(p[1]-pt.y)<=station::tolerance &&
             std::abs(p[2]-pt.z)<=station::tolerance;
    };
    if (at(station::point(Position::Pick))) return TrayPlace::Belt;
    if (at({station::nest+deck_.x,deck_.y,station::deck})) return TrayPlace::Nest;
    if (ngCount_<slots_.size() && at(slots_[ngCount_])) return TrayPlace::Ng;
    return TrayPlace::Transit;
  }
  void attach(bool held) {
    if (held && !remaining()) throw std::logic_error("No tray at pick point");
    held_=held;
    // 松爪后按实际落点确认。在后续输送时保留这个节点及其零件。
    if (!held && place()==TrayPlace::Ng) parked_[index_]=true;
  }
  void follow(Point p) {
    if (held_) WebotsContext::move(trays_[index_],p.x,p.y,p.z);
  }
  // 扫描时整盘与压紧的载台相对静止。只有已经松爪、停在载台的盘能够随动。
  void followDeck(Point offset) {
    if (place()!=TrayPlace::Nest) throw std::logic_error("Tray not seated on XY stage");
    deck_=offset;
    WebotsContext::move(trays_[index_],station::nest+offset.x,offset.y,station::deck);
  }
  void feed(double progress,bool done) {
    if (held_ || !remaining()) throw std::logic_error("Cannot feed an empty or occupied pick point");
    // 上一盘仍在出料段。到达 Y=-960 mm 时整盘已进入封闭料罩，隐藏但保留节点供复位。
    // 当前盘和待检盘只向前移动，合格末盘停在出料段，入口保持空置。
    for (size_t i=0; i<trays_.size(); ++i) {
      if (parked_[i]) continue;
      const double y=(double(i)-double(index_)-progress)*station::pitch;
      WebotsContext::move(trays_[i],0,y,0);
    }
    if (!done) return;
    if (index_>0 && !parked_[index_-1]) setVisible(index_-1,false);
    // 等机械臂退回、进给结束再切换下一空位，保证松爪后沿原位上升。
    if (parked_[index_]) ++ngCount_;
    ++index_;
  }
private:
  void setVisible(size_t i,bool visible) {
    nodes_[i]->setVisibility(view_,visible);
    nodes_[i]->setVisibility(camera_,visible);
  }
  webots::Node *view_=nullptr, *camera_=nullptr;
  std::array<webots::Field *,station::trayCount> trays_{};
  std::array<webots::Node *,station::trayCount> nodes_{};
  std::array<Point,station::trayCount> slots_{};
  std::array<bool,station::trayCount> parked_{};
  uint16_t ngCount_=0;
  size_t index_=0;
  bool held_=false;
  Point deck_{};
};

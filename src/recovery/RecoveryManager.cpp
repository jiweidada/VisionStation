#include "RecoveryManager.h"

namespace plc {
RecoveryDecision RecoveryManager::reconcile(const Checkpoint &c, const BatchStatus &s,
                                             bool manual, int carrier)
{
    using D = RecoveryDecision;
    if (!c.batch || !s.matches(c.batch, c.target) || int(c.product) != s.product ||
        s.state == BatchState::Idle)
        return {D::Manual, "PLC 批号、目标盘数或产品已变化，可能已重置工位。"};
    if (manual || s.fault || s.state == BatchState::Fault)
        return {D::Manual, "工位处于手动模式或故障锁定，请先检查设备。"};
    if (c.sequence < 0 || c.sequence > c.target || c.remaining < 0 ||
        c.stored < 0 || c.remaining + c.stored > MaxTrays ||
        (c.outstanding && (!c.sequence || !c.remaining)))
        return {D::Manual, "上次记录的盘序或余料无效。"};
    const bool electronic = c.product != vision::Product::Round;
    if ((s.waiting && (!s.remaining || s.extended != 4 || s.step != 11 || !s.running() ||
                       s.decision || s.waiting != s.saved)) ||
        (electronic && carrier != (s.remaining ? MaxTrays + 1 - s.remaining : 0)))
        return {D::Manual, "实物盘号、夹紧状态或交接信号与余料不一致。"};
    const bool next = s.waiting == c.sequence + 1 && s.waiting <= c.target;
    if ((c.readyRecorded && !next) || (!next && s.saved != c.sequence) ||
        (s.state == BatchState::Complete && !s.ready()))
        return {D::Manual, "现场盘序与已保存进度不一致。"};

    if (!c.outstanding) {
        if (s.remaining != c.remaining || s.stored != c.stored ||
            (s.waiting && !next) || (s.decision && s.running()))
            return {D::Manual, "已确认盘与工位的余料、占位或判定不一致。"};
        return next ? D{D::Inspect, "整盘已就绪，接续检测。"} : D{D::Observe, "工位进度一致，继续读取状态。"};
    }

    if (electronic && c.carrier != MaxTrays + 1 - c.remaining)
        return {D::Manual, "数据库中的实物盘号与交接记录不一致。"};
    if (s.waiting == c.sequence) {
        if (s.remaining != c.remaining || s.stored != c.stored || c.echoed || c.acknowledged)
            return {D::Manual, "已确认的判定或载盘状态发生回退。"};
        if (c.decision == Command::Poll)
            return {D::Observe, "当前盘仍在检测，等待整盘提交。"};
        return {D::Submit, "PLC 正在等待同一盘，使用已提交的判定。"};
    }

    const bool ng = c.decision == Command::Ng;
    if ((!ng && c.decision != Command::Ok) ||
        (s.decision && s.decision != quint16(c.decision)))
        return {D::Manual, "缺少本盘完整判定，或 PLC 回显与本地判定冲突。"};
    if (s.remaining + 1 == c.remaining && s.stored == c.stored + int(ng) &&
        (!s.waiting || next))
        return {D::Confirm, "已核对进给和暂存数量，补记完成状态。"};
    if (s.running() && !s.waiting && s.decision == quint16(c.decision) &&
        s.remaining == c.remaining && (s.stored == c.stored || s.stored == c.stored + int(ng)))
        return {D::Observe, "PLC 已接收判定，等待实际放盘。"};
    return {D::Manual, "无法确认当前盘去向，请核对载台、输送带和 NG 台。"};
}
} // namespace plc

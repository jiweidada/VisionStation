#pragma once

#include "communication/PlcProtocol.h"

namespace plc {
// sequence 是已交接的最后一盘。尚未确认进给时，remaining / stored 仍是放盘前的数值。
struct Checkpoint {
    quint32 batch = 0;
    int target = 0;
    vision::Product product = vision::Product::Round;
    int sequence = 0, remaining = 0, stored = 0, carrier = 0;
    Command decision = Command::Poll;
    bool outstanding = false, acknowledged = false, echoed = false;
    bool readyRecorded = false, stopRequested = false;
    bool slotMode = false;
};

struct RecoveryDecision {
    enum Action { Observe, Inspect, Submit, Confirm, Manual };
    Action action;
    QString reason;
};

// 无网络、数据库或执行机构的副作用。同一份核对规则用于断线重连和进程重启。
class RecoveryManager {
public:
    static RecoveryDecision reconcile(const Checkpoint &local, const BatchStatus &plc,
                                      bool manual, int carrier);
};
} // namespace plc

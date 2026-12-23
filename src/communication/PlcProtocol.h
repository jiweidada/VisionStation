#pragma once

#include "Product.h"
#include <QModbusDataUnit>
#include <optional>

class QModbusTcpClient;

// 自动联机和手动调试共用这份寄存器定义。
namespace plc {
constexpr int UnitId = 1;
constexpr int MaxTrays = 6;
constexpr int ActionCount = 19;

// FC03 读现场，FC16 写命令。逐槽确认附带四个字的相机时间戳。
enum class Command : quint16 { Poll = 0, Start = 1, Stop = 2, Ok = 3, Ng = 4, Error = 5,
                               SlotAck = 6, Arm = 7, StartSlots = 8, Auto = 10, Manual = 11, Action = 20 };
enum class CameraOp { Open, Shoot, Publish };
struct CameraTask {
    CameraOp op;
    vision::Product product;
    quint32 batch;
    int sequence, carrier, slot;
};
enum class BatchState : quint16 { Idle, Running, Complete, Fault, Stopped, Stopping };
enum class ManualState : quint16 { Idle, Running, Completed, Rejected, Failed };

struct BatchStatus {
    quint32 id;
    quint16 target;
    BatchState state;
    quint16 saved, step, fault, extended, retracted;
    bool paused;
    quint16 waiting; // 0 表示工位没有待判定图，非零为本批序号
    quint16 decision = 0, stored = 0, remaining = 0;
    quint16 product = 0, capacity = 0, frames = 0, phase = 0, slot = 0;
    bool slotMode = false;

    bool running() const { return state == BatchState::Running || state == BatchState::Stopping; }
    bool matches(quint32 batch, quint16 count) const { return id == batch && target == count; }
    // 最后一张图片已经写完时，机械臂可能还没将盘放回。
    bool ready() const { return state == BatchState::Complete && target > 0 && saved == target; }
};

struct ManualStatus {
    BatchStatus batch;
    bool manual;
    ManualState state;
    quint16 reason;
    quint32 request;
    quint16 action, arm, jaw, tray, extendedMask, retractedMask, carrier;
    bool movingBelt;
};

int port(vision::Product product);
void configure(QModbusTcpClient &client, vision::Product product = vision::Product::Round);
QString captureRoot(vision::Product product = vision::Product::Round);
quint32 nextRequest(quint32 previous);

QModbusDataUnit readBatch(vision::Product product = vision::Product::Round);
QModbusDataUnit readStation(vision::Product product = vision::Product::Round);
QModbusDataUnit writeCommand(Command command, quint32 id, quint16 parameter);
QModbusDataUnit writeSlot(Command command, quint32 id, int sequence, int slot, quint64 timestamp);
std::optional<BatchStatus> decodeBatch(const QModbusDataUnit &data, vision::Product product = vision::Product::Round);
std::optional<ManualStatus> decodeStation(const QModbusDataUnit &data, vision::Product product = vision::Product::Round);
} // namespace plc

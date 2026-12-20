#pragma once

#include "electronics/Inspection.h"
#include <QModbusDataUnit>
#include <optional>

class QModbusTcpClient;

// 与 TrayTransfer 的寄存器表对应。Qt 通信代码只在上位机的 UI 边界使用。
namespace plc {
constexpr int UnitId = 1;
constexpr int MaxTrays = 6;
constexpr int ActionCount = 19;

// Poll 表示本地轮询，发 FC03。其余操作通过 FC16 一次写入四个寄存器。
enum class Command : quint16 { Poll = 0, Start = 1, Stop = 2, Ok = 3, Ng = 4, Error = 5, Auto = 10, Manual = 11, Action = 20 };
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
std::optional<BatchStatus> decodeBatch(const QModbusDataUnit &data, vision::Product product = vision::Product::Round);
std::optional<ManualStatus> decodeStation(const QModbusDataUnit &data, vision::Product product = vision::Product::Round);
} // namespace plc

#include "PlcProtocol.h"
#include <QModbusTcpClient>
#include <QVariant>
#include <stdexcept>

namespace plc {
namespace {
constexpr auto Registers = QModbusDataUnit::HoldingRegisters;
constexpr int BatchWords = 30;
constexpr int ManualStart = 12;
constexpr int StationWords = 27;
constexpr quint16 ProtocolVersion = 2;
constexpr quint16 ManualVersion = 1;

quint32 readId(const QModbusDataUnit &data, int highWord)
{
    return (quint32(data.value(highWord)) << 16) | data.value(highWord + 1);
}

std::optional<BatchStatus> decodeHeader(const QModbusDataUnit &r, int words)
{
    if (r.registerType() != Registers || r.startAddress() != 0 || r.valueCount() != words ||
        r.values().size() != words)
        return std::nullopt;
    // 0–11 为批次区。空闲时目标盘数可以为零。
    if (r.value(11) != ProtocolVersion || r.value(4) > quint16(BatchState::Stopping) ||
        r.value(3) > MaxTrays || r.value(5) > r.value(3))
        return std::nullopt;
    return BatchStatus{readId(r, 1), r.value(3), BatchState(r.value(4)), r.value(5), r.value(6), r.value(7),
                       r.value(8),   r.value(9), r.value(10) != 0, r.value(0)};
}
} // namespace

void configure(QModbusTcpClient &client)
{
    client.setConnectionParameter(QModbusDevice::NetworkAddressParameter, "127.0.0.1");
    client.setConnectionParameter(QModbusDevice::NetworkPortParameter,
                                  qEnvironmentVariable("VISION_PLC_PORT", "1502").toInt());
    client.setTimeout(2000);
    client.setNumberOfRetries(1);
}

QString captureRoot() { return qEnvironmentVariable("VISION_CAPTURE_ROOT", QString::fromUtf8(CAPTURE_ROOT)); }

quint32 nextRequest(quint32 previous)
{
    // 手动请求号按 32 位递增，零留给尚未发送过命令的工位。
    const quint32 next = previous + 1;
    return next == 0 ? 1 : next;
}

QModbusDataUnit readBatch() { return {Registers, 0, BatchWords}; }
QModbusDataUnit readStation() { return {Registers, 0, StationWords}; }

QModbusDataUnit writeCommand(Command command, quint32 id, quint16 parameter)
{
    if (command == Command::Poll)
        throw std::invalid_argument("Poll is a read request");
    const bool batch = command >= Command::Start && command <= Command::Error;
    const QList<quint16> words{quint16(command), quint16(id >> 16), quint16(id), parameter};
    return {Registers, batch ? 0 : ManualStart, words};
}

std::optional<BatchStatus> decodeBatch(const QModbusDataUnit &data)
{
    auto status = decodeHeader(data, BatchWords);
    if (!status)
        return std::nullopt;
    status->decision = data.value(27);
    status->stored = data.value(28);
    status->remaining = data.value(29);
    if ((status->decision && (status->decision < 3 || status->decision > 5)) ||
        status->stored + status->remaining > MaxTrays ||
        (status->waiting && (!status->running() || status->step != 11 ||
                             status->waiting != status->saved || status->decision || status->extended != 4)))
        return std::nullopt;
    return status;
}

std::optional<ManualStatus> decodeStation(const QModbusDataUnit &r)
{
    const auto batch = decodeHeader(r, StationWords);
    if (!batch || r.value(12) != ManualVersion || r.value(13) > 1 ||
        r.value(14) > quint16(ManualState::Failed) || r.value(18) > ActionCount)
        return std::nullopt;
    // 12–18 模式及请求回执。19–26 设备快照，24 是下位机内部步骤状态。
    return ManualStatus{*batch,          r.value(13) == 1, ManualState(r.value(14)),
                        r.value(15),     readId(r, 16),    r.value(18),
                        r.value(19),     r.value(20),      r.value(21),
                        r.value(22),     r.value(23),      r.value(25),
                        r.value(26) != 0};
}
} // namespace plc

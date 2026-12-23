#include "PlcProtocol.h"
#include <QModbusTcpClient>
#include <QDir>
#include <QVariant>
#include <stdexcept>

namespace plc {
namespace {
constexpr auto Registers = QModbusDataUnit::HoldingRegisters;
constexpr quint16 BatchWords = 30;
constexpr quint16 ScanWords = 35;
constexpr int ManualStart = 12;
constexpr quint16 StationWords = 27;
constexpr quint16 ProtocolVersion = 2;
constexpr quint16 ManualVersion = 1;

quint32 readId(const QModbusDataUnit &data, int highWord)
{
    return (quint32(data.value(highWord)) << 16) | data.value(highWord + 1);
}

std::optional<BatchStatus> decodeHeader(const QModbusDataUnit &r, int words, vision::Product product)
{
    const bool scanning = product != vision::Product::Round;
    if (scanning) words=ScanWords;
    if (r.registerType() != Registers || r.startAddress() != 0 || r.valueCount() != words ||
        r.values().size() != words)
        return std::nullopt;
    // 0–11 为批次区。空闲时目标盘数可以为零。
    const bool sdk = scanning && r.value(11) == 4;
    if ((!sdk && r.value(11) != (scanning ? 3 : ProtocolVersion)) || r.value(4) > quint16(BatchState::Stopping) ||
        r.value(3) > MaxTrays || r.value(5) > r.value(3))
        return std::nullopt;
    BatchStatus status{readId(r, 1), r.value(3), BatchState(r.value(4)), r.value(5), r.value(6), r.value(7),
                       r.value(8),   r.value(9), r.value(10) != 0, r.value(0)};
    if (scanning) {
        status.slotMode=sdk;
        status.product=r.value(30);
        status.capacity=r.value(31);
        status.frames=r.value(32);
        status.phase=r.value(33);
        status.slot=r.value(34);
        // 不信任仅靠端口选中的配方。错误工位或半盘就绪信号都不能进入算法。
        if (status.product!=quint16(product) || status.capacity!=vision::spec(product).capacity ||
            status.frames>status.capacity || status.slot>status.capacity || status.phase>(sdk ? 7 : 4) ||
            (status.phase>=5 && (!status.running() || !status.id || status.step!=10 ||
                status.saved>=status.target || status.slot!=status.frames+1 || status.waiting ||
                status.fault || status.extended!=4 || status.retracted || r.value(13) ||
                r.value(21)!=3 || r.value(22)!=15 || r.value(23) || r.value(26) || r.value(27) ||
                !r.value(29) || r.value(25)+r.value(29)!=MaxTrays+1)) ||
            (status.waiting && (status.frames!=status.capacity || status.phase || status.slot ||
                                r.value(21)!=3 || r.value(22)!=15 || r.value(26) ||
                                (sdk && (r.value(23) || status.retracted)))))
            return std::nullopt;
    }
    return status;
}
} // namespace

int port(vision::Product product)
{
    const int fallback=product==vision::Product::Round ? 1502 : 1510+int(product);
    return qEnvironmentVariable("VISION_PLC_PORT",QString::number(fallback)).toInt();
}

void configure(QModbusTcpClient &client, vision::Product product)
{
    client.setConnectionParameter(QModbusDevice::NetworkAddressParameter, "127.0.0.1");
    client.setConnectionParameter(QModbusDevice::NetworkPortParameter,port(product));
    client.setTimeout(2000);
    client.setNumberOfRetries(1);
}

QString captureRoot(vision::Product product) {
    auto base=QString::fromUtf8(CAPTURE_ROOT);
    if (product!=vision::Product::Round)
        base=QDir(base).filePath(QString("electronics/%1").arg(vision::spec(product).key));
    return qEnvironmentVariable("VISION_CAPTURE_ROOT",base);
}

quint32 nextRequest(quint32 previous)
{
    // 手动请求号按 32 位递增，零留给尚未发送过命令的工位。
    const quint32 next = previous + 1;
    return next == 0 ? 1 : next;
}

QModbusDataUnit readBatch(vision::Product p) { return {Registers, 0, p==vision::Product::Round ? BatchWords : ScanWords}; }
QModbusDataUnit readStation(vision::Product p) { return {Registers, 0, p==vision::Product::Round ? StationWords : ScanWords}; }

QModbusDataUnit writeCommand(Command command, quint32 id, quint16 parameter)
{
    if (command == Command::Poll || command == Command::SlotAck || command == Command::Arm)
        throw std::invalid_argument("Invalid four-word command");
    const bool batch = command >= Command::Start && command <= Command::StartSlots;
    const QList<quint16> words{quint16(command), quint16(id >> 16), quint16(id), parameter};
    return {Registers, batch ? 0 : ManualStart, words};
}

QModbusDataUnit writeSlot(Command command, quint32 id, int sequence, int slot, quint64 timestamp)
{
    if (!id || sequence<1 || sequence>MaxTrays || slot<1 || slot>255 ||
        !((command==Command::Arm && !timestamp) || (command==Command::SlotAck && timestamp)))
        throw std::invalid_argument("Invalid slot handshake");
    QList<quint16> words{quint16(command),quint16(id >> 16),quint16(id),quint16(sequence*256+slot)};
    if (command==Command::SlotAck)
        for (int shift=48; shift>=0; shift-=16) words.append(quint16(timestamp >> shift));
    return {Registers,0,words};
}

std::optional<BatchStatus> decodeBatch(const QModbusDataUnit &data, vision::Product product)
{
    auto status = decodeHeader(data, BatchWords, product);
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

std::optional<ManualStatus> decodeStation(const QModbusDataUnit &r, vision::Product product)
{
    const auto batch = decodeHeader(r, StationWords, product);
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

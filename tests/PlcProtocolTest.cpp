#include "ui/PlcProtocol.h"
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok, const char *message)
{
    if (!ok)
        throw std::runtime_error(message);
}

void checkBatch()
{
    constexpr quint32 id = 0x84ab1234;
    const auto start = plc::writeCommand(plc::Command::Start, id, 3);
    check(start.startAddress() == 0 && start.values() == QList<quint16>{1, 0x84ab, 0x1234, 3},
          "Start batch: incorrect register layout");
    check(plc::writeCommand(plc::Command::Stop, id, 3).value(0) == 2, "Stop command");

    // 最后一张原图已写好，工位仍在回盘。即使数量相符，也不能提前宣告分拣完成。
    auto data = plc::readBatch();
    check(data.valueCount() == 30 && data.startAddress() == 0, "Batch read range");
    const auto verdict = plc::writeCommand(plc::Command::Ng, id, 2);
    check(verdict.startAddress()==0 && verdict.values()==QList<quint16>{4,0x84ab,0x1234,2}, "NG verdict");
    data.setValues({2, 0x84ab, 0x1234, 3, 1, 2, 11, 0, 4, 0, 0, 2, 1, 0, 0, 0, 0, 0, 0, 5, 1, 3, 15, 0, 2, 2, 0, 0, 1, 5});
    check(plc::decodeBatch(data) && plc::decodeBatch(data)->waiting==2, "Awaiting inspection");
    data.setValue(0,1);
    check(!plc::decodeBatch(data),"Wrong image sequence");
    data.setValue(0,0);
    data.setValue(5,3);
    data.setValue(6,12);
    auto batch = plc::decodeBatch(data);
    check(batch && batch->matches(id, 3) && batch->running() && !batch->ready(), "Still returning tray");
    check(!batch->matches(id + 1, 3) && !batch->matches(id, 4), "Wrong batch or target");
    data.setValue(4, 2);
    batch = plc::decodeBatch(data);
    check(batch && batch->ready(), "Completed batch");
    data.setValue(5, 2);
    batch = plc::decodeBatch(data);
    check(batch && !batch->ready(), "Incomplete image count");
    data.setValue(5, 4);
    check(!plc::decodeBatch(data), "Excess image count");
    data.setValue(5, 3);
    for (const int state : {3, 4, 5}) {
        data.setValue(4, state);
        batch = plc::decodeBatch(data);
        check(batch && !batch->ready(), "Fault, stopped or stopping cannot start detection");
    }
    data.setValue(11, 1);
    check(!plc::decodeBatch(data), "Unsupported protocol version");
    check(!plc::decodeBatch(QModbusDataUnit{}), "Empty response");
}

void checkManual()
{
    check(plc::nextRequest(0xffffffffu) == 1 && plc::nextRequest(1) == 2, "Request number wrap");
    const auto action = plc::writeCommand(plc::Command::Action, 0x12340001, 11);
    check(action.startAddress() == 12 && action.values() == QList<quint16>{20, 0x1234, 1, 11},
          "Manual action: incorrect register layout");
    auto data = plc::readStation();
    check(data.startAddress() == 0 && data.valueCount() == 27, "Station read range");
    // 机械臂仍在取盘点，调试输送请求被拒绝，气缸均已缩回。
    data.setValues({0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 2, 1, 1, 3, 5, 0x1234, 1, 11, 2, 1, 1, 0, 15, 0, 1, 0});
    const auto status = plc::decodeStation(data);
    check(status && status->manual && status->state == plc::ManualState::Rejected && status->reason == 5 &&
              status->action == 11 && status->request == 0x12340001 && status->arm == 2 &&
              status->retractedMask == 15 && !status->movingBelt,
          "Manual rejection feedback");
    data.setValue(12, 0);
    check(!plc::decodeStation(data) && !plc::decodeStation(plc::readBatch()), "Missing manual extension");
}
} // namespace

int main()
{
    try {
        checkBatch();
        checkManual();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}

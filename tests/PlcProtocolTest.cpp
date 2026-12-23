#include "communication/PlcProtocol.h"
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

void checkScanning()
{
    using vision::Product;
    for (auto product : {Product::Pico,Product::Charger,Product::Soic16,Product::Lqfp48}) {
        const auto n=quint16(vision::spec(product).capacity);
        auto r=plc::readBatch(product);
        check(r.valueCount()==35 && plc::readStation(product).valueCount()==35,"Wrong scan read range");
        r.setValues({0,0,41,6,1,0,10,0,4,0,0,3,1,0,0,0,0,0,0,5,1,3,15,0,2,1,0,0,0,6,
                     quint16(product),n,1,2,1});
        check(plc::decodeBatch(r,product) && !plc::decodeBatch(r,product)->waiting,"Exposure is not handoff");
        check(plc::decodeStation(r,product).has_value(),"Manual scan data");
        auto live = r;
        live.setValue(11,4);
        live.setValue(34,2);
        for (int phase : {5,6,7}) {
            live.setValue(33,phase);
            const auto decoded=plc::decodeBatch(live,product);
            check(decoded && decoded->slotMode && decoded->slot==2,"Slot handshake rejected");
            for (int index : {4,6,7,8,9,11,13,21,22,23,25,26,27,29,32,33,34}) {
                auto invalid=live;
                invalid.setValue(index, index==33 ? 8 : (live.value(index) ? 0 : 1));
                check(!plc::decodeBatch(invalid,product),"Unsafe slot handshake");
            }
        }
        const auto arm=plc::writeSlot(plc::Command::Arm,0x12340001,2,1,0);
        const auto receipt=plc::writeSlot(plc::Command::SlotAck,0x12340001,2,1,0x9876543210abcdefULL);
        check(arm.startAddress()==0 && arm.values()==QList<quint16>{7,0x1234,1,0x201} &&
              receipt.startAddress()==0 && receipt.values()==QList<quint16>{6,0x1234,1,0x201,
                  0x9876,0x5432,0x10ab,0xcdef},"Slot request encoding");
        check(!plc::decodeBatch(r) && !plc::decodeStation(r),"v2 and v3 cannot be confused");
        r.setValue(0,1); r.setValue(5,1); r.setValue(6,11);
        check(!plc::decodeBatch(r,product),"Incomplete scan");
        r.setValue(32,n); r.setValue(33,3); r.setValue(34,0);
        check(!plc::decodeBatch(r,product),"Stage not home");
        r.setValue(33,0);
        check(plc::decodeBatch(r,product) && plc::decodeBatch(r,product)->waiting==1,"Handoff rejected");
        for (int index : {8,11,21,22,26,30,31,32,33,34}) {
            auto invalid=r;
            invalid.setValue(index,index==26 || index==33 || index==34 ? 1 : 0);
            check(!plc::decodeBatch(invalid,product),"Unsafe or mismatched handoff");
        }
        r.setValue(30,quint16(product==Product::Pico ? Product::Charger : Product::Pico));
        check(!plc::decodeStation(r,product),"Wrong manual station");
    }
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
        checkScanning();
        checkManual();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}

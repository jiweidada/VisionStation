#include "application/StationController.h"
#include "SqlProbe.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QModbusTcpServer>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>
#include <stdexcept>

namespace {
using State = StationController::State;
const auto pico = vision::makeRecipe(vision::Product::Pico, vision::InspectionMode::Both);

void check(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template<class Predicate>
void waitFor(Predicate done, const char *message)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        check(timer.elapsed() < 15000, message);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(2);
    }
}

void checkLifecycle(const QString &root)
{
    QTcpServer probe;
    check(probe.listen(QHostAddress::LocalHost), "Cannot reserve test port");
    qputenv("VISION_PLC_PORT", QByteArray::number(probe.serverPort()));
    qputenv("VISION_CAPTURE_ROOT", root.toUtf8());
    StationController station(root, nullptr, root + "/visionstation.db");
    int finishes = 0;
    QObject::connect(&station, &StationController::finished, [&] { ++finishes; });
    auto wait = [&](int expected) {
        waitFor([&] { return !station.running(); }, "Controller did not finish");
        check(finishes == expected, "Expected exactly one terminal signal per batch");
    };
    check(!station.start({}, {}, pico, 7) && !station.running(), "Invalid tray count accepted");
    check(station.start(root, {}, pico), "Cannot start empty batch");
    check(!station.start(root, {}, pico), "Concurrent start was accepted");
    station.reset();
    check(station.running(), "Running batch was cleared");
    wait(1);
    check(station.run().state == State::Failed && !station.run().error.isEmpty(), "Missing batch error");

    // 联机标定后立即停止。此时还没有向 PLC 发起连接，工作线程可能正在等第一张图。
    auto stop = QObject::connect(&station, &StationController::batchStarted, [&] {
        station.stop();
        station.stop();
    });
    check(station.start({}, {}, pico, 2), "Cannot restart after error");
    wait(2);
    QObject::disconnect(stop);
    check(!probe.hasPendingConnections() && station.run().state == State::Stopped &&
          station.run().tasks.empty() && station.run().error.isEmpty() && !station.complete(),
          "Early stop started the PLC or lost the stop state");

    // 空盘目录会产生单盘读图错误。整批仍正常结束，不能沿用上一批的停止状态。
    check(QDir(root).mkdir("tray_001"), "Cannot create test tray");
    check(station.start(root, {}, pico), "Cannot restart after stop");
    wait(3);
    const auto &run = station.run();
    check(station.complete() && run.total == 1 && run.tasks.size() == 1 && run.failed == 1 &&
          run.ok == 0 && run.ng == 0 && !run.online && run.captureFolder.isEmpty() &&
          QFile::exists(run.resultDir + "/results.csv"), "Wrong offline result");
    check(probeDatabase(run.databasePath,"SELECT count(*) FROM system_logs WHERE code='IMAGE_READ' "
                        "AND tray_sequence=1").toInt()==1 &&
          probeDatabase(run.databasePath,"SELECT count(*) FROM operation_logs WHERE action='STOP_REQUESTED'").toInt()==1,
          "Missing early stop or failed read journal");
    // 只改本次测试传入的参数。重新选用原参数时，历史版本和快照仍应保持不变。
    const auto initial = probeDatabase(run.databasePath, "SELECT recipe_snapshot FROM batches ORDER BY id LIMIT 1");
    auto alternate = pico;
    alternate.limits.span += 0.01;
    check(station.start(root, {}, alternate), "Failed to start second recipe version");
    wait(4);
    check(station.complete() && probeDatabase(run.databasePath,
          "SELECT current_version FROM recipes").toInt()==2, "Changed recipe did not create a version");
    check(station.start(root, {}, pico), "Failed to restore first recipe version");
    wait(5);
    check(station.complete() && initial.isValid() &&
          probeDatabase(run.databasePath, "SELECT recipe_snapshot FROM batches ORDER BY id DESC LIMIT 1")==initial &&
          probeDatabase(run.databasePath, "SELECT current_version FROM recipes").toInt()==1 &&
          probeDatabase(run.databasePath, "SELECT count(*) FROM recipe_versions").toInt()==2 &&
          probeDatabase(run.databasePath, "SELECT count(DISTINCT recipe_snapshot) FROM batches").toInt()==2,
          "Restoring a recipe changed existing history or created a duplicate version");
    station.reset();
    check(run.state == State::Idle && run.tasks.empty() && run.resultDir.isEmpty(), "Reset failed");
}

enum class Ending { Completed, Stopped, Disconnected, SaveFailed, DatabaseFailed, ReceiptFailed };

// 独立回环端口上的电子件工位。刻意将写判定应答与进给确认分开，界面不参与此测试。
void checkSorting(const QString &sample, Ending ending)
{
    QTemporaryDir root;
    check(root.isValid(), "Cannot create temporary station");
    QTcpServer probe;
    check(probe.listen(QHostAddress::LocalHost), "Cannot reserve PLC port");
    const auto port = probe.serverPort();
    probe.close();
    qputenv("VISION_PLC_PORT", QByteArray::number(port));
    qputenv("VISION_CAPTURE_ROOT", root.path().toUtf8());

    constexpr auto holding = QModbusDataUnit::HoldingRegisters;
    QModbusDataUnit status(holding, 0, 35);
    status.setValue(11, 3);  // 协议版本
    status.setValue(29, 6);  // 余料
    status.setValue(30, 1);  // Pico
    status.setValue(31, 2);  // 每盘两张
    QModbusTcpServer server;
    server.setServerAddress(1);
    server.setConnectionParameter(QModbusDevice::NetworkAddressParameter, "127.0.0.1");
    server.setConnectionParameter(QModbusDevice::NetworkPortParameter, port);
    check(server.setMap({{holding, status}}) && server.connectDevice(), "Cannot start local PLC");
    const bool stopping = ending == Ending::Stopped;
    const int count = stopping ? 2 : 1;
    bool valid = true, polledAfterVerdict = false;
    int starts = 0, stops = 0, verdicts = 0, placed = 0, finished = 0;
    StationController station(root.path(), nullptr, root.path() + "/visionstation.db");
    const auto read = [&](const QString &sql) { return probeDatabase(station.run().databasePath, sql); };
    QObject::connect(&station, &StationController::batchStarted, [&] {
        if (ending == Ending::DatabaseFailed || ending == Ending::ReceiptFailed) {
            const QString target = ending == Ending::DatabaseFailed ? "slots WHEN NEW.slot_no=2" : "placements";
            valid &= probeDatabase(station.run().databasePath,
                         "CREATE TRIGGER test_failure BEFORE INSERT ON " + target +
                         " BEGIN SELECT RAISE(ABORT,'injected write failure'); END", true).toBool();
        }
    });
    QObject::connect(&server, &QModbusServer::dataWritten, &station,
                     [&](QModbusDataUnit::RegisterType, int address, int size) {
        if (address != 0 || size != 4) return; // 忽略测试端自身更新的整份快照
        QModbusDataUnit command(holding, 0, 4);
        if (!server.data(&command)) { valid = false; return; }
        if (command.value(0) == 1) {
            ++starts;
            valid &= read("SELECT count(*) FROM batches WHERE status='RUNNING' AND origin='LIVE' "
                          "AND plc_batch IS NOT NULL AND recipe_snapshot IS NOT NULL").toInt() == 1;
            valid &= read("SELECT count(*) FROM station_events WHERE event_type='START_REQUESTED'").toInt()==1;
            valid &= command.value(3) == count;
            status.setValue(1, command.value(1));
            status.setValue(2, command.value(2));
            status.setValue(3, count);
            status.setValue(0, 1); // 第一盘拍齐、夹紧并回零
            status.setValue(4, 1);
            status.setValue(5, 1);
            status.setValue(6, 11);
            status.setValue(8, 4);
            status.setValue(21, 3);
            status.setValue(22, 15);
            status.setValue(25, 1);
            status.setValue(32, 2);
        } else if (command.value(0) == 2) {
            ++stops;
            valid &= command.value(3) == count;
            status.setValue(4, 5); // 正在完成当前盘
        } else {
            ++verdicts;
            // PLC 收到判定时，另一连接已经能查到整盘和逐槽明细。
            valid &= read("SELECT count(*) FROM trays WHERE verdict='OK' AND carrier='A' "
                          "AND remaining_before=6 AND stored_before=0").toInt()==1;
            valid &= read("SELECT count(*) FROM slots WHERE verdict='OK'").toInt()==2;
            valid &= read("SELECT count(*) FROM measurements").toInt()==8;
            valid &= read("SELECT count(*) FROM station_events WHERE event_type='VERDICT_PENDING'").toInt()==1;
            valid &= read("SELECT NOT EXISTS(SELECT 1 FROM placements)").toBool();
            valid &= command.value(0) == 3 && command.value(3) == 1;
            status.setValue(0, 0);
            status.setValue(6, 12);
            status.setValue(27, 3); // 已收到 OK，余料尚未减少
        }
        valid &= command.value(1) == status.value(1) && command.value(2) == status.value(2);
        valid &= server.setData(status);
    });
    QObject::connect(&station, &StationController::taskDone, [&] {
        if (stopping) station.stop();
    });
    QObject::connect(&station, &StationController::progress, [&] {
        if (verdicts) polledAfterVerdict = true;
    });
    QObject::connect(&station, &StationController::placementConfirmed, [&](int sequence, int carrier, int slot) {
        ++placed;
        valid &= read("SELECT count(*) FROM placements WHERE destination='BELT' AND ng_slot IS NULL").toInt()==1;
        valid &= sequence == 1 && carrier == 1 && slot == 0;
    });
    QObject::connect(&station, &StationController::finished, [&] { ++finished; });

    check(station.start({}, {}, pico, count), "Cannot start online batch");
    const auto &run = station.run();
    const auto tray = run.captureFolder + "/tray_001";
    check(QDir().mkpath(tray), "Cannot create capture directory");
    for (const auto *name : {"/slot_01.png", "/slot_02.png"})
        check(QFile::copy(sample + name, tray + name), "Cannot stage test image");
    if (ending == Ending::DatabaseFailed) {
        waitFor([&] { return !station.running(); }, "Storage failure did not halt the PLC handoff");
        check(QDir(run.resultDir).entryList({"*.csv"},QDir::Files).isEmpty(), "CSV for rolled-back tray");
        check(valid && run.state==State::Failed && run.error.contains("injected write failure") &&
              starts==1 && stops==1 && !verdicts && !placed && finished==1, "Sent verdict for uncommitted tray");
        check(read("SELECT count(*) FROM trays WHERE verdict='PENDING'").toInt()==1 &&
              read("SELECT NOT EXISTS(SELECT 1 FROM slots) AND NOT EXISTS(SELECT 1 FROM measurements) "
                   "AND NOT EXISTS(SELECT 1 FROM station_events WHERE event_type='VERDICT_PENDING')").toBool() &&
              QFile::exists(run.resultDir + "/database-error.log"), "Partial tray survived rollback");
        return;
    }
    waitFor([&] { return !station.running() || (polledAfterVerdict && (stopping || !run.resultDir.isEmpty())); },
            "Missing decision or report");
    check(valid && starts == 1 && stops == int(stopping) && verdicts == 1 && run.ok == 1 &&
          station.running() && !station.complete() && !finished && !placed, "Invalid or premature handoff");
    if (ending == Ending::Disconnected) {
        server.disconnectDevice();
    } else {
        if (ending == Ending::SaveFailed)
            check(QDir(run.resultDir).mkdir("placements.csv"), "Cannot simulate placement save error");
        status.setValue(4, stopping ? 4 : 2);
        status.setValue(25, 2); // A 已进给，余料 5 对应 B。
        status.setValue(29, 5);
        check(server.setData(status), "Cannot confirm placement");
    }
    waitFor([&] { return !station.running(); }, "Finalization timeout");
    check(valid && finished == 1 && verdicts == 1 && run.tasks.size() == 1 && run.total == count,
          "Wrong terminal counts");
    QFile feedback(run.resultDir + "/placements.csv");
    if (ending == Ending::ReceiptFailed) {
        check(QDir(run.resultDir).entryList({"*.csv"},QDir::Files).isEmpty(), "CSV for failed receipt");
        check(run.state==State::Failed && !placed && run.error.contains("injected write failure") &&
              read("SELECT count(*) FROM trays WHERE verdict='OK'").toInt()==1 &&
              read("SELECT NOT EXISTS(SELECT 1 FROM placements) AND NOT EXISTS("
                   "SELECT 1 FROM station_events WHERE event_type='FEED_CONFIRMED')").toBool(),
              "Receipt failure lost the verdict or claimed a committed placement");
        return;
    }
    check(read("SELECT count(*) FROM station_events WHERE event_type IN "
               "('TRAY_READY','VERDICT_SENT','WRITE_ACK','VERDICT_ECHO')").toInt()==4, "Missing PLC events");
    check(read("SELECT status FROM batches").toString() ==
              (stopping ? "STOPPED" : ending==Ending::Completed ? "COMPLETED" :
               ending==Ending::Disconnected ? "INTERRUPTED" : "FAILED"),
          "Wrong final database state");
    check(read("SELECT export_status FROM batches").toString() ==
              (ending == Ending::SaveFailed ? "FAILED" : ending==Ending::Disconnected ? "PENDING" :
               "SAVED"), "Wrong CSV export state");
    check(read("SELECT skipped_count FROM v_batch_summary").toInt()==int(stopping), "Wrong skipped count");
    if (ending == Ending::Disconnected) {
        check(run.state == State::Interrupted && !run.error.isEmpty() && !placed && !feedback.exists(),
              "Disconnected batch recorded a guessed placement");
        check(read("SELECT count(*) FROM station_events WHERE event_type='LINK_LOST'").toInt()==3,
              "Reconnect attempts were not bounded");
        check(read("SELECT count(*) FROM alarms WHERE code='LINK_LOST' AND cleared_at IS NULL").toInt()==1,
              "Retry events were counted as distinct alarms");
        check(read("SELECT placement FROM v_tray_history").toString()=="未确认", "Unexpected DB placement");
    } else if (ending == Ending::SaveFailed) {
        check(QDir(run.resultDir).entryList({"*.csv"},QDir::Files).isEmpty(), "Partial CSV export");
        check(run.state == State::Failed && !run.error.isEmpty() && placed == 1,
              "Lost confirmation or ignored placement save error");
    } else {
        check(run.state == (stopping ? State::Stopped : State::Completed) && placed == 1 &&
              feedback.open(QIODevice::ReadOnly) && feedback.readAll().contains(",tray_001,A,BELT,"),
              "Missing confirmed placement");
    }
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir output;
        check(output.isValid(), "Cannot create temporary output");
        StationController station(output.path());
        check(!station.running() && !station.complete() && station.run().tasks.empty(), "Not idle");
        qunsetenv("VISION_PLC_PORT");
        qunsetenv("VISION_CAPTURE_ROOT");
        check(station.maxTrays() == 6 && station.port(vision::Product::Round) == 1502 &&
              station.port(vision::Product::Lqfp48) == 1514, "Wrong station configuration");
        check(station.captureRoot(vision::Product::Pico).endsWith("/captures/electronics/pico"),
              "Wrong product capture directory");
        if (argc == 1) {
            checkLifecycle(output.path());
        } else {
            const auto sample = app.arguments().at(1);
            for (auto ending : {Ending::Completed, Ending::Stopped, Ending::Disconnected, Ending::SaveFailed,
                                Ending::DatabaseFailed, Ending::ReceiptFailed})
                checkSorting(sample, ending);
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}

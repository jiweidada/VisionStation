#include "application/StationController.h"
#include "database/StationDatabase.h"
#include "database/HistoryRepository.h"
#include "SqlProbe.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok, const char *message)
{
    if (!ok)
        throw std::runtime_error(message);
}

void waitFor(StationController &controller)
{
    QElapsedTimer timer;
    timer.start();
    while (controller.running()) {
        check(timer.elapsed() < 25000, "Controller timeout");
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(2);
    }
}

int crashAfterThree(QCoreApplication &app, const QString &root, bool mysql)
{
    StationController controller(root + "/out", nullptr, mysql ? isolatedMySqlConfig() : root + "/data/visionstation.db");
    QObject::connect(&controller, &StationController::taskDone, [&] {
        // 直接结束子进程，不运行析构或批末导出。父进程只能读取已经提交的数据。
        if (controller.run().tasks.size() == 3)
            std::_Exit(37);
    });
    QObject::connect(&controller, &StationController::finished, [&] { app.exit(2); });
    QTimer::singleShot(25000, &app, [&] { app.exit(3); });
    check(controller.start(root + "/input", root + "/reference.png", {}), "Child cannot start");
    return app.exec();
}

void checkRecovery(QCoreApplication &app, const QString &samples, bool mysql)
{
    QTemporaryDir tmp;
    check(tmp.isValid(), "Missing test directory");
    const auto root = tmp.path() + "/临时工位 '1'";
    const auto input = root + "/input";
    const auto ref = root + "/reference.png";
    const auto file = mysql ? isolatedMySqlConfig() : root + "/data/visionstation.db";
    if (mysql) check(probeDatabase(file,"SELECT COUNT(*) FROM batches").toInt()==0,"Use a fresh MySQL schema");
    check(QDir().mkpath(input) && QFile::copy(samples + "/tray_001.png", ref), "Cannot stage reference");
    for (int i = 1; i <= (mysql ? 6 : 4); ++i)
        check(QFile::copy(samples + (i==2 ? "/tray_004.png" : "/tray_001.png"),
                          input + QString("/%1.png").arg(i)), "Cannot stage sample");
    QProcess child;
    child.start(app.applicationFilePath(), {"--crash", root, mysql ? "--mysql" : "--sqlite"});
    check(child.waitForFinished(35000) && child.exitCode()==37, "Writer did not exit between trays 3 and 4");
    auto read = [&](const QString &sql) { return probeDatabase(file, sql); };
    check(read("SELECT count(*) FROM v_batch_summary WHERE planned_count="+QString::number(mysql ? 6 : 4)+" AND processed=3 "
               "AND ok_count=2 AND ng_count=1 AND status='RUNNING' AND confirmed_count=0").toInt()==1,
          "Interrupted batch is not queryable");
    check(read("SELECT count(*) FROM slots").toInt()==12 && read("SELECT count(*) FROM defects").toInt()==2,
          "Lost committed slot data");
    const auto result = QDir(QFileInfo(file).absolutePath()).absoluteFilePath(
                               read("SELECT result_dir FROM batches").toString());
    check(QDir(result).exists() && !QFile::exists(result + "/results.csv"), "Unexpected batch-end CSV");
    check(QFile::exists(QDir(QFileInfo(file).absolutePath()).absoluteFilePath(
                            read("SELECT marked_path FROM slots LIMIT 1").toString())), "Marked image not found");
    StationController controller(root + "/out", nullptr, file);
    bool scanned = false;
    int interrupted = 0;
    QObject::connect(&controller,&StationController::offlineInterrupted,[&](int count){interrupted += count;});
    QString scanError;
    QObject::connect(&controller,&StationController::recoveryListChanged,[&](const QString &message){
        scanError = message;
        scanned = true;
    });
    controller.checkUnfinished();
    QElapsedTimer timer;
    timer.start();
    while (!scanned && timer.elapsed()<15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents,10);
        QThread::msleep(2);
    }
    check(scanned && interrupted==1 && scanError.isEmpty() && controller.unfinished().empty() &&
          read("SELECT COUNT(*) FROM batches WHERE status='INTERRUPTED' AND ended_at IS NOT NULL "
               "AND export_status='FAILED'").toInt()==1 &&
          read("SELECT COUNT(*) FROM trays").toInt()==3 &&
          read("SELECT COUNT(*) FROM system_logs WHERE code='OFFLINE_INTERRUPTED'").toInt()==1 &&
          station::StationDatabase::recoverOffline(file)==0,"Startup scan lost or duplicated offline progress");
    bool activeProtected = false;
    auto active = QObject::connect(&controller,&StationController::batchStarted,[&] {
        activeProtected = station::StationDatabase::recoverOffline(file)==0 &&
            read("SELECT COUNT(*) FROM batches WHERE status='RUNNING'").toInt()==1;
    });
    auto run = [&] {
        check(controller.start(input, ref, {}), "Cannot restart controller");
        waitFor(controller);
    };
    auto stop = QObject::connect(&controller, &StationController::taskDone, [&] { controller.stop(); });
    run();
    QObject::disconnect(stop);
    QObject::disconnect(active);
    check(activeProtected && controller.run().state==StationController::State::Stopped,"Interrupted an active writer");
    if (mysql) {
        std::cout<<"PASS offline crash after 3/6, startup INTERRUPTED, idempotent scan and active writer lock"<<std::endl;
        return;
    }
    check(controller.run().state==StationController::State::Stopped &&
          read("SELECT count(*) FROM v_batch_summary WHERE status='STOPPED' AND processed=1 "
               "AND skipped_count=3").toInt()==1, "Stop did not preserve skipped trays");
    run();
    check(controller.complete() && read("SELECT count(*) FROM recipe_versions").toInt()==1,
          "Reopening generated a duplicate recipe version");
    const auto round=history::review(file,controller.run().runKey);
    for (const auto &tray : round.trays) {
        check(tray.source.sha256.size()==64 && tray.parts.size()==4,"Round tray fingerprint missing");
        for (const auto &part : tray.parts)
            check(part.source.sha256==tray.source.sha256,"Round parts should reference the same image");
    }
    check(read("SELECT count(*) FROM batches WHERE status='INTERRUPTED' AND ended_at IS NOT NULL").toInt()==1,
          "Reopening changed the interrupted run");
    // 中断批仅有已提交的 3 盘。正常停止和正常完成两批各有 4 条盘记录。
    check(read("SELECT count(*) FROM v_tray_history WHERE placement='离线'").toInt()==11 &&
          read("SELECT NOT EXISTS(SELECT 1 FROM placements)").toBool(), "Unexpected offline history");

    // 制造报告路径冲突。全部检测记录仍应存在，导出独立报告失败。
    auto conflict = QObject::connect(&controller, &StationController::batchStarted, [&] {
        QDir(controller.run().resultDir).mkdir("results.csv");
    });
    run();
    QObject::disconnect(conflict);
    check(controller.run().state==StationController::State::Failed &&
          read("SELECT count(*) FROM batches WHERE export_status='FAILED' AND status='FAILED'").toInt()==1 &&
          read("SELECT count(*) FROM system_logs WHERE code='REPORT_FAILED'").toInt()==1 &&
          read("SELECT processed FROM v_batch_summary WHERE status='FAILED'").toInt()==4,
          "CSV failure corrupted database history");
    check(read("PRAGMA integrity_check").toString()=="ok" &&
          read("SELECT NOT EXISTS(SELECT 1 FROM pragma_foreign_key_check)").toBool(),
          "Invalid history after restart");

    // 遇到未知高版本不得重建、降级或下发启动。
    check(probeDatabase(file, "PRAGMA user_version=99", true).toBool(), "Cannot stage version conflict");
    QTcpServer probe;
    check(probe.listen(QHostAddress::LocalHost), "Cannot reserve PLC port");
    qputenv("VISION_PLC_PORT", QByteArray::number(probe.serverPort()));
    qputenv("VISION_CAPTURE_ROOT", tmp.path().toUtf8());
    check(controller.start({}, ref, {}, 1), "Cannot start database preflight");
    waitFor(controller);
    check(controller.run().state==StationController::State::Failed && !probe.hasPendingConnections() &&
          controller.run().error.contains("99") && read("PRAGMA user_version").toInt()==99 &&
          read("SELECT count(*) FROM batches").toInt()==4, "Opened PLC or modified unsupported database");
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        if (app.arguments().contains("--crash"))
            return crashAfterThree(app, app.arguments().at(2), app.arguments().contains("--mysql"));
        check(argc>=2, "Expected sample root");
        checkRecovery(app, app.arguments().at(1), app.arguments().contains("--mysql"));
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}

#include "application/StationController.h"
#include "recovery/RecoveryManager.h"
#include "SqlProbe.h"
#include "database/StationDatabase.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QModbusTcpServer>
#include <QProcess>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {
using namespace plc;
using State = StationController::State;
const auto recipe = vision::makeRecipe(vision::Product::Pico, vision::InspectionMode::Both);
const auto holding = QModbusDataUnit::HoldingRegisters;

void check(bool ok, const QString &reason)
{
    if (!ok)
        throw std::runtime_error(reason.toStdString());
}

template<typename Fn>
void waitFor(Fn condition, const QString &reason)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        check(timer.elapsed() < 20000, reason);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(2);
    }
}

void decisions()
{
    Checkpoint c{1234, 2, vision::Product::Pico, 1, 6, 0, 1, Command::Ng, true};
    BatchStatus s{1234,2,BatchState::Running,1,11,0,4,0,false,1,0,0,6,1,2,2,0,0};
    using D = RecoveryDecision;
    auto decide = [&](int carrier=1, bool manual=false) {
        return RecoveryManager::reconcile(c,s,manual,carrier).action;
    };
    check(decide()==D::Submit, "Stored decision not supplied for waiting tray");
    check(decide(2)==D::Manual && decide(1,true)==D::Manual, "Carrier or mode mismatch accepted");
    c.acknowledged = true;
    check(decide()==D::Manual, "Acknowledged decision replayed on state regression");
    s.waiting=0; s.decision=4; s.step=12;
    check(decide()==D::Observe, "Sorting must not cause a second write");
    s.decision=3;
    check(decide()==D::Manual, "Conflicting echo accepted");
    s.decision=4; s.remaining=5;
    check(decide(2)==D::Manual, "Guessed a placement without NG count");
    s.stored=1;
    check(decide(2)==D::Confirm, "Confirmed feed not reconstructed");
    s.remaining=4;
    check(decide(3)==D::Manual, "Two feeds accepted");
    s.remaining=5; s.id=0;
    check(decide(2)==D::Manual, "Reset station accepted");
    s.id=1234; s.fault=7;
    check(decide(2)==D::Manual, "Fault accepted");
    s.fault=0; s.decision=0; s.waiting=s.saved=2; s.step=11;
    check(decide(2)==D::Confirm, "Combined confirmation and next handoff rejected");
    c.outstanding=false; c.remaining=5; c.stored=1;
    check(decide(2)==D::Inspect, "Next captured tray not recovered");
}

class Fixture {
public:
    QTemporaryDir root;
    QString sample, file, capture;
    QModbusTcpServer server;
    QModbusDataUnit status{holding, 0, 35};
    int starts=0, decisions=0, stops=0;
    bool valid=true;

    explicit Fixture(QString folder) : sample(std::move(folder))
    {
        check(root.isValid(), "No fixture directory");
        file=root.path()+"/visionstation.db";
        QTcpServer probe;
        check(probe.listen(QHostAddress::LocalHost), "No free port");
        int port=probe.serverPort();
        probe.close();
        qputenv("VISION_CAPTURE_ROOT", root.path().toUtf8());
        qputenv("VISION_PLC_PORT", QByteArray::number(port));
        status.setValue(11,3); status.setValue(25,1); status.setValue(29,6);
        status.setValue(30,1); status.setValue(31,2);
        server.setServerAddress(1);
        server.setConnectionParameter(QModbusDevice::NetworkAddressParameter,"127.0.0.1");
        server.setConnectionParameter(QModbusDevice::NetworkPortParameter,port);
        check(server.setMap({{holding,status}}) && server.connectDevice(),"No loopback PLC");
        QObject::connect(&server,&QModbusServer::dataWritten,&server,
                         [this](QModbusDataUnit::RegisterType,int addr,int size) {
            if (addr || size!=4) return;
            QModbusDataUnit cmd(holding,0,4);
            valid &= server.data(&cmd);
            if (cmd.value(0)==1) {
                ++starts;
                for (int i=1;i<=3;++i) status.setValue(i,cmd.value(i));
                const auto batch=(quint32(cmd.value(1))<<16)|cmd.value(2);
                capture=root.path()+QString("/batch_%1").arg(batch);
                ready(1);
            } else if (cmd.value(0)==2) {
                ++stops;
                status.setValue(4,5);
                publish();
            } else {
                ++decisions;
                valid &= cmd.value(0)==3 && cmd.value(3)==status.value(0) &&
                         cmd.value(1)==status.value(1) && cmd.value(2)==status.value(2);
                status.setValue(0,0); status.setValue(6,12); status.setValue(27,3);
                publish();
            }
        });
    }

    QVariant read(const QString &sql) { return probeDatabase(file,sql); }
    void publish() { valid &= server.setData(status); }
    void ready(int n)
    {
        const auto tray=capture+QString("/tray_%1").arg(n,3,10,QChar('0'));
        valid &= QDir().mkpath(tray);
        for (const auto &name : {"/slot_01.png","/slot_02.png"})
            valid &= QFile::copy(sample+name,tray+name);
        status.setValue(0,n); status.setValue(4,1); status.setValue(5,n);
        status.setValue(6,11); status.setValue(8,4); status.setValue(21,3);
        status.setValue(22,15); status.setValue(25,n); status.setValue(27,0);
        status.setValue(29,7-n); status.setValue(32,2);
        publish();
    }
    void complete(bool stopped=false)
    {
        status.setValue(0,0); status.setValue(4,stopped ? 4 : 2);
        status.setValue(25,status.value(5)+1);
        status.setValue(29,6-status.value(5));
        publish();
    }
    void verify(int n)
    {
        check(valid && starts==1 && decisions==n && stops==0,"Duplicate start, decision or stop");
        check(read("SELECT count(*) FROM batches").toInt()==1 &&
              read("SELECT count(*) FROM placements").toInt()==n &&
              read("SELECT count(*) FROM trays").toInt()==n &&
              read("SELECT count(*) FROM slots").toInt()==n*2 &&
              read("SELECT count(*) FROM measurements").toInt()==n*8 &&
              read("SELECT count(*) FROM station_events WHERE event_type='TRAY_READY'").toInt()==n &&
              read("SELECT count(*) FROM station_events WHERE event_type='VERDICT_PENDING'").toInt()==n &&
              read("SELECT count(*) FROM station_events WHERE event_type='RECONCILED'").toInt()>=1 &&
              read("SELECT status FROM batches").toString()=="COMPLETED", "Wrong restored records");
    }
};

// 等待一次正确回显入库后，才向下一次轮询提供矛盾反馈。
void feedback(const QString &sample, const QString &scenario, const QString &config = {})
{
    Fixture f(sample);
    if (!config.isEmpty()) {
        f.file = config;
        check(f.read("SELECT COUNT(*) FROM batches").toInt()==0,"Use a fresh MySQL test schema");
    }
    StationController controller(f.root.path()+"/reports",nullptr,f.file);
    int confirmed = 0;
    QObject::connect(&controller,&StationController::placementConfirmed,[&]{ ++confirmed; });
    check(controller.start({}, {}, recipe,1),"Fault fixture start");
    waitFor([&]{return f.decisions || !controller.running();},"No verdict or error");
    if (f.decisions) {
        waitFor([&]{return f.read("SELECT count(*) FROM station_events WHERE event_type='VERDICT_ECHO'").toInt()==1;},
                "No original echo");
        if (scenario=="echo") f.status.setValue(27,4);
        f.status.setValue(25,scenario=="carrier" ? 5 : 2);
        f.status.setValue(29,5);
        f.status.setValue(4,2);
        f.publish();
    }
    waitFor([&]{return !controller.running();},"Feedback test timeout");
    const auto &run=controller.run();
    const auto status=f.read("SELECT status FROM batches").toString();
    const auto verdict=f.read("SELECT verdict FROM trays").toString();
    const int receipts=f.read("SELECT COUNT(*) FROM placements").toInt();
    const auto csv=QDir(run.resultDir).entryList({"*.csv"},QDir::Files);
    check(f.valid && f.starts==1 && f.decisions==int(scenario!="measurements"),"Wrong PLC command count");
    check(!run.resultDir.isEmpty() && QDir(run.resultDir).exists(),"Missing output directory");
    if (scenario=="normal") {
        check(controller.complete() && status=="COMPLETED" && verdict=="OK" && confirmed==1 && receipts==1 &&
              csv.contains("results.csv") && csv.contains("placements.csv") &&
              f.read("SELECT export_status FROM batches").toString()=="SAVED","Normal report failed");
    } else {
        check(!confirmed && !receipts && csv.isEmpty() &&
              f.read("SELECT COUNT(*) FROM station_events WHERE event_type='FEED_CONFIRMED'").toInt()==0 &&
              station::StationDatabase().pending(f.file).size()==1,"Uncommitted placement or report");
        if (scenario=="echo" || scenario=="carrier") {
            check(run.state==State::Interrupted && status=="INTERRUPTED" && verdict=="OK" &&
                  f.read("SELECT COUNT(*) FROM alarms WHERE code='PLACEMENT_CONFLICT'").toInt()==1,
                  "Conflicting feedback accepted");
        } else {
            const bool early = scenario=="measurements";
            check((early || scenario=="placements") && status=="RUNNING" && run.state==State::Failed &&
                  run.error.contains("injected write failure") && QFile::exists(run.resultDir+"/database-error.log") &&
                  verdict==(early ? "PENDING" : "OK") && f.read("SELECT COUNT(*) FROM slots").toInt()==(early ? 0 : 2)
                  && f.read("SELECT COUNT(*) FROM measurements").toInt()==(early ? 0 : 8),"Incorrect failure boundary");
        }
    }
    std::cout<<"PASS "<<scenario.toStdString()<<" status="<<status.toStdString()<<" verdict="<<verdict.toStdString()
             <<" PLC_writes="<<f.decisions<<" placements="<<receipts<<" CSV="<<csv.size()<<std::endl;
}

// 由真实 StationController 进程在指定边界直接退出，不执行析构、导出或批末收尾。
int child(QCoreApplication &app, const QString &root, const QString &when)
{
    const auto file=root+"/visionstation.db";
    StationController controller(root+"/reports",nullptr,file);
    QObject::connect(&controller,&StationController::stepChanged,[&] {
        if (when=="ready") std::_Exit(37);
    });
    QObject::connect(&controller,&StationController::taskDone,[&] {
        if (when=="pending" || when=="reset" || when=="dbfail") std::_Exit(37);
    });
    QObject::connect(&controller,&StationController::placementConfirmed,[&] {
        if (when=="placed") std::_Exit(37);
    });
    QTimer monitor;
    QObject::connect(&monitor,&QTimer::timeout,[&] {
        if (when=="accepted" && QFile::exists(file) &&
            probeDatabase(file,"SELECT count(*) FROM station_events WHERE event_type='VERDICT_ECHO'").toInt()==1)
            std::_Exit(37);
    });
    if (when=="accepted") monitor.start(30);
    QObject::connect(&controller,&StationController::finished,[&] { app.exit(2); });
    QTimer::singleShot(18000,&app,[&] { app.exit(3); });
    check(controller.start({}, {}, recipe, when=="pending" || when=="placed" ? 2 : 1),"Child start");
    return app.exec();
}

void crashed(const QString &sample, const QString &when)
{
    Fixture f(sample);
    QProcess old;
    old.start(QCoreApplication::applicationFilePath(),{"--crash",f.root.path(),when});
    bool advanced=false;
    waitFor([&] {
        if (when=="placed" && f.decisions==1 && !advanced) {
            advanced=true;
            f.status.setValue(25,2);
            f.status.setValue(29,5);
            f.status.setValue(27,0);
            f.status.setValue(6,2);
            f.publish();
        }
        return old.state()==QProcess::NotRunning;
    },"Original process timeout");
    check(old.exitCode()==37 && f.valid && f.starts==1,
          "Child did not reach crash boundary "+when+" "+QString::fromUtf8(old.readAllStandardError()));
    check(f.read("SELECT status FROM batches").toString()=="RUNNING","Original run closed prematurely");
    if (when=="accepted")
        f.complete();
    if (when=="placed")
        f.ready(2);
    if (when=="reset") {
        f.status.setValue(1,0); f.status.setValue(2,0);
        f.publish();
    }
    if (when=="dbfail")
        check(probeDatabase(f.file, "CREATE TRIGGER reject_reconcile BEFORE INSERT ON station_events "
              "WHEN NEW.event_type='RECONCILED' BEGIN SELECT RAISE(ABORT,'recovery write failed'); END",
              true).toBool(), "Cannot simulate recovery write failure");
    StationController next(f.root.path()+"/reports",nullptr,f.file);
    int scans=0;
    QString error;
    QObject::connect(&next,&StationController::recoveryListChanged,[&](const QString &s) { ++scans; error=s; });
    next.checkUnfinished();
    waitFor([&]{return scans==1;},"Missing startup scan");
    check(error.isEmpty() && next.unfinished().size()==1, "Lost recovery candidate "+error);
    const auto info=next.unfinished().front();
    check(info.processed==(when=="ready" ? 0 : 1),"Wrong restored progress");
    const auto firstDir=f.read("SELECT result_dir FROM batches").toString();
    check(next.resume(info.key),"Resume rejected");
    const bool two=when=="pending" || when=="placed";
    bool done=when=="accepted" || when=="reset";
    waitFor([&] {
        if (!done && f.decisions>0) {
            if (f.decisions==1 && two && !advanced) {
                advanced=true;
                f.ready(2);
            } else if (f.decisions==(two ? 2 : 1)) {
                done=true;
                f.complete();
            }
        }
        return !next.running();
    },"Restored batch did not settle");
    if (when=="dbfail") {
        check(next.run().state==State::Failed && next.run().error.contains("recovery write failed") &&
              !f.decisions && !f.stops && f.starts==1 &&
              f.read("SELECT count(*) FROM placements").toInt()==0,"Database failure allowed replay");
    } else if (when=="reset") {
        check(next.run().state==State::Interrupted && f.starts==1 && !f.decisions && !f.stops &&
              f.read("SELECT status FROM batches").toString()=="INTERRUPTED", "Reset caused movement");
        check(next.start({}, {},recipe,1),"Preflight unavailable");
        waitFor([&]{return !next.running();},"New start should be blocked");
        check(next.run().state==State::Failed && f.starts==1 && !f.decisions &&
              f.read("SELECT count(*) FROM batches").toInt()==1,"New start bypassed manual block");
        check(next.abandon(info.key),"Manual close rejected");
        waitFor([&]{return scans==2;},"Manual close timeout");
        check(next.unfinished().empty() && f.starts==1 && !f.decisions && !f.stops &&
              f.read("SELECT status FROM batches").toString()=="STOPPED","Manual close wrote to PLC");
    } else {
        check(next.complete(),when+" "+next.run().error);
        f.verify(two ? 2 : 1);
        check(next.run().tasks.size()==size_t(two ? 2 : 1) &&
              next.run().tasks.front().frames.front().source.sha256.size()==64 &&
              next.run().tasks.front().frames.front().result.measurements.size()==4 &&
              next.run().resultDir==QDir(f.root.path()).absoluteFilePath(firstDir),
              "Prior slot detail or report directory lost");
        QFile report(next.run().resultDir+"/results.csv");
        check(report.open(QIODevice::ReadOnly) && report.readAll().count('\n')==(two ? 3 : 2),
              "Final report skipped prior trays");
    }
    std::cout<<"PASS process exit: "<<when.toStdString()<<std::endl;
}

void reconnect(const QString &sample, bool duringTransfer)
{
    Fixture f(sample);
    StationController station(f.root.path()+"/reports",nullptr,f.file);
    int lost=0;
    QObject::connect(&station,&StationController::recoveryStatus,[&](const QString &s) {
        if (s.contains("正在重连")) ++lost;
    });
    check(station.start({}, {},recipe,1),"Live start");
    waitFor([&] {return f.decisions==1 &&
                 f.read("SELECT count(*) FROM station_events WHERE event_type='VERDICT_ECHO'").toInt()==1;},
            "Missing initial echo");
    f.server.disconnectDevice();
    waitFor([&] {return lost || !station.running();},"No reconnect attempt");
    check(station.running() && lost,"Original run not preserved");
    if (!duringTransfer) f.complete();
    check(f.server.connectDevice(),"Loopback PLC cannot reconnect");
    if (duringTransfer) {
        waitFor([&] {return !station.running() ||
                    f.read("SELECT count(*) FROM station_events WHERE event_type='RECONCILED'").toInt()==1;},
                "Did not reconnect during sorting");
        check(station.running() && f.decisions==1 &&
              f.read("SELECT count(*) FROM placements").toInt()==0,"Premature placement");
        f.complete();
    }
    waitFor([&]{return !station.running();},"Reconnect timeout");
    check(station.complete(),"Reconnect failed "+station.run().error);
    f.verify(1);
    check(f.read("SELECT count(*) FROM alarms WHERE code='LINK_LOST' AND cleared_at IS NOT NULL "
                 "AND acknowledged_at IS NULL").toInt()==1 &&
          f.read("SELECT count(*) FROM operation_logs WHERE action='AUTO_CLEAR'").toInt()==1,
          "Verified reconnect did not clear exactly one alarm");
    std::cout<<"PASS reconnect "<<(duringTransfer ? "during transfer" : "after feed")<<std::endl;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc,argv);
    try {
        const auto args=app.arguments();
        if (args.contains("--crash"))
            return child(app,args.at(2),args.at(3));
        decisions();
        const auto sample=args.at(1);
        if (args.size()==4 && args.at(2)=="--mysql") {
            feedback(sample,args.at(3),isolatedMySqlConfig());
            return 0;
        }
        feedback(sample,"echo");
        feedback(sample,"carrier");
        reconnect(sample,true);
        reconnect(sample,false);
        for (const auto name : {"ready","pending","accepted","placed","reset","dbfail"})
            crashed(sample,name);
    } catch (const std::exception &error) {
        std::cerr<<error.what()<<std::endl;
        return 1;
    }
    return 0;
}

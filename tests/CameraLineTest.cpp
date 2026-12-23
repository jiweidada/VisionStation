#include "application/StationController.h"
#include "SqlProbe.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <iostream>

// 由 camera_line.py 启动。联调和实际窗口复用 StationController 以及检测、分拣和持久化流程。
int main(int argc, char **argv)
{
    QCoreApplication app(argc,argv);
    const auto args = app.arguments();
    if (args.size() != 5) return 1;
    const auto root = args[1];
    const auto product = vision::productByName(args[2].toStdString());
    const int count = args[3].toInt();
    const auto key = args[4];
    const auto db = qEnvironmentVariableIsSet("VISION_MYSQL_TEST_CONFIG")
            ? isolatedMySqlConfig() : root + "/test.db";
    StationController station(root + "/results", nullptr, db);
    if (key=="start" && !station::connection::isMySql(db) && QFile::exists(root+"/fail-event")) {
        QObject::connect(&station,&StationController::batchStarted,[&] {
            if (!probeDatabase(db, "CREATE TRIGGER fail_photo BEFORE INSERT ON station_events "
                               "WHEN NEW.event_type='SLOT_SAVED' AND json_extract(NEW.payload_json,'$.slot')=5 "
                               "BEGIN SELECT RAISE(ABORT,'injected slot commit failure'); END",true).toBool())
                app.exit(11);
        });
    }
    QString previous;
    auto log = [&](const QString &message) {
        if (message != previous) std::cout << message.toStdString() << std::endl;
        previous = message;
    };
    QObject::connect(&station, &StationController::progress, log);
    QObject::connect(&station, &StationController::recoveryStatus, log);
    QObject::connect(&station, &StationController::slotCaptured,
                     [&](int seq,int slot,QString frame,const QImage &image) {
        if (!image.isNull()) log(QString("slot %1 %2 frame %3").arg(seq).arg(slot).arg(frame));
    });
    QObject::connect(&station, &StationController::previewReady, [&](const QString &name,const QImage &img) {
        if (!img.isNull()) log("preview " + name);
    });
    QObject::connect(&station, &StationController::finished, [&] {
        const auto &run = station.run();
        log(QString("finished %1 %2 %3 OK=%4 NG=%5").arg(int(run.state)).arg(run.runKey,run.error)
            .arg(run.ok).arg(run.ng));
        QFile state(root + "/state.txt");
        if (!state.open(QIODevice::WriteOnly | QIODevice::Truncate)) { app.exit(2); return; }
        state.write(run.runKey.toUtf8() + "\n" + run.captureFolder.toUtf8() + "\n");
        state.close();
        if (run.state == StationController::State::Interrupted) { app.exit(10); return; }
        if (!station.complete() || int(run.tasks.size()) != count) { app.exit(3); return; }
        for (const QString type : {"TRAY_READY","VERDICT_PENDING","VERDICT_SENT","WRITE_ACK","VERDICT_ECHO","FEED_CONFIRMED"}) {
            auto value = probeDatabase(db, "SELECT COUNT(*) FROM station_events WHERE event_type='" + type + "'");
            if (!value.isValid() || value.toInt()!=count) {
                log("wrong event count " + type + " " + value.toString());
                app.exit(4);
                return;
            }
        }
        QFile evidence(root + "/frames.jsonl");
        if (!evidence.open(QIODevice::WriteOnly | QIODevice::Truncate)) { app.exit(5); return; }
        const int n = count*vision::spec(product).capacity;
        if (probeDatabase(db,"SELECT COUNT(*) FROM station_events p JOIN station_events s "
                "ON p.batch_id=s.batch_id AND p.tray_sequence=s.tray_sequence "
                "WHERE p.event_type='VERDICT_PENDING' AND s.event_type='VERDICT_SENT' AND p.id<s.id").toInt()!=count) {
            app.exit(9); return;
        }
        if (probeDatabase(db, "SELECT COUNT(*) FROM station_events WHERE event_type='SLOT_SAVED'").toInt()!=n ||
            probeDatabase(db, "SELECT COUNT(*) FROM slots").toInt()!=n ||
            probeDatabase(db, "SELECT COUNT(*) FROM placements").toInt()!=count) { app.exit(6); return; }
        for (int i=0; i<n; ++i) {
            const auto v = probeDatabase(db, QString("SELECT payload_json FROM station_events WHERE "
                          "event_type='SLOT_SAVED' ORDER BY id LIMIT 1 OFFSET %1").arg(i));
            evidence.write(v.toString().toUtf8() + "\n");
        }
        app.exit(0);
    });
    QTimer::singleShot(210000, &app, [&]{ log("station timeout"); app.exit(7); });
    if (key == "start" ? !station.start({}, {}, vision::makeRecipe(product,vision::InspectionMode::Both),count)
                       : !station.resume(key)) return 8;
    return app.exec();
}

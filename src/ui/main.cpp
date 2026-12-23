#include "database/Connection.h"
#include <QMessageBox>
#include <QSettings>
#include <QSqlError>
#include "StationWindow.h"
#include <QApplication>
#include <QTimer>
#include <QTableWidget>
#include <QComboBox>
#include <QSpinBox>
#include <QDir>
#if defined(VISION_ACCEPTANCE)
#include "UiAcceptance.h"
#include "ReviewAcceptance.h"
#include <QPushButton>
#include <QElapsedTimer>
#include <QDialog>
#include <QThread>
#endif

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const bool online = app.arguments().contains("--plc-test");
    const bool six = online && app.arguments().contains("--six");
    const bool test = online || app.arguments().contains("--ui-test");
#ifndef VISION_ACCEPTANCE
    if (test) return 1;
#endif
    auto option=[&](const QString &name, const QString &fallback){
        int i=app.arguments().indexOf(name);
        return i<0 ? fallback : app.arguments().value(i+1);
    };
    const auto key=option("--product","round");
    const auto selected=option("--mode","both");
    vision::Product product;
    try { product=vision::productByName(key.toStdString()); }
    catch (const std::exception &) { return 1; }
    if (selected!="defect" && selected!="measure" && selected!="both") return 1;
    const auto mode=selected=="both" ? vision::InspectionMode::Both :
                    selected=="measure" ? vision::InspectionMode::Measure : vision::InspectionMode::Defect;
    const bool electronic=product!=vision::Product::Round;
    const auto appDir = QCoreApplication::applicationDirPath();
    const auto testRoot=qEnvironmentVariable("VISION_TEST_DIR",appDir+"/batch-tests/ui");
    const auto target=test && electronic ? testRoot+"/"+key+"-"+selected+(online ? "-online" : "-offline") : testRoot;
    auto testDb = app.arguments().contains("--check-review") ? testRoot+"/review/visionstation.db"
                      : target + (online && !electronic ? "/visionstation-online.db" : "/visionstation.db");
    if (test && qEnvironmentVariableIsSet("VISION_MYSQL_TEST_CONFIG")) {
        testDb = qEnvironmentVariable("VISION_MYSQL_TEST_CONFIG");
        const QSettings config(testDb, QSettings::IniFormat);
        if (!station::connection::isMySql(testDb) ||
            !config.value("mysql/database").toString().startsWith("visionstation_test_")) {
            qCritical("验收只能使用独立的 MySQL 测试库。");
            return 8;
        }
    }
    QString database;
    const bool check = app.arguments().contains("--check-database");
    try {
        database = test ? testDb : station::connection::production();
        if (!test) station::connection::startLocalServer(database);
        if (check) {
            QSqlDatabase db;
            station::connection::openMySql(db,database,true);
            qInfo().noquote() << station::connection::label(database);
            return 0;
        }
    } catch (const std::exception &e) {
        if (check || test) qCritical().noquote() << e.what();
        else QMessageBox::critical(nullptr,"数据库连接失败",QString::fromUtf8(e.what()));
        return 8;
    }
    StationWindow window(test ? target : appDir+"/results", nullptr, database);
    window.selectProduct(product,mode);
    if (online || app.arguments().contains("--online"))
        window.findChild<QComboBox *>("source")->setCurrentIndex(1);
    if (test) QDir().mkpath(target);
    if (test)
        window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    if (!test)
        window.checkRecovery();
#ifdef VISION_ACCEPTANCE
    // 自动验收走与按钮相同的启动逻辑，使用独立的测试输出目录。
    if (test) {
        if (!online && app.arguments().contains("--check-review"))
            return verifyReview(window,option("--sample-root",QString::fromUtf8(ELECTRONIC_SAMPLES)),testRoot+"/review");
        window.resize(1220, 802);
        if (six) window.findChild<QSpinBox *>()->setValue(6);
        if (online && app.arguments().contains("--resume-test")) {
            // 仅对明确指定的隔离验收目录执行。和操作员一样经任务列表、确认按钮进入。
            if (qEnvironmentVariableIsEmpty("VISION_TEST_DIR"))
                return 6;
            window.checkRecovery();
            auto *entry = window.findChild<QPushButton *>("recoverBatch");
            QElapsedTimer elapsed;
            elapsed.start();
            while (entry && entry->isHidden() && elapsed.elapsed()<5000) {
                app.processEvents(QEventLoop::AllEvents, 20);
                QThread::msleep(5);
            }
            if (!entry || entry->isHidden() || !entry->text().endsWith(" 1"))
                return 6;
            QTimer::singleShot(0, &window, [&] {
                if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                    dialog->grab().save(target+"/recovery.png");
                    if (auto *ok=dialog->findChild<QPushButton *>("confirmResume"))
                        ok->click();
                    else
                        dialog->reject();
                }
            });
            entry->click();
            if (!window.running())
                return 7;
        } else {
            window.start();
        }
        QTimer monitor;
        QObject::connect(&monitor, &QTimer::timeout, &window, [&] {
            if (window.running())
                return;
            monitor.stop();
            auto *table = window.findChild<QTableWidget *>("trays");
            if (!window.complete() || !(electronic ? verifyElectronic(window,product,mode,!online || six,online)
                                                    : expectedResults(table, online, six))) {
                window.grab().save(electronic ? target+"/failure.png" : appDir + "/ui-failure.png");
                app.exit(2);
                return;
            }
            if (!electronic) window.selectRow(online ? 2 : 3);
            QTimer::singleShot(150, &window, [&] {
                const auto preview = electronic ? target+"/preview.png" : appDir + (online ? "/plc-preview.png" : "/ui-preview.png");
                if (electronic && !allThumbnailsReady(window)) { app.exit(5); return; }
                app.exit(window.grab().save(preview) ? 0 : 3);
            });
        });
        monitor.start(60);
        QTimer::singleShot(online ? 300000 : 80000, &window, [&] { app.exit(4); });
        return app.exec();
    }
#endif
    return app.exec();
}

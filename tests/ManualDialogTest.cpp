// 仅供独立仿真工位手动运行。此用例下发真实的仿真调试命令，不加入默认 CTest。
#include "ui/ManualDialog.h"
#include "database/Journal.h"
#include <QApplication>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <iostream>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const int port = qEnvironmentVariableIntValue("VISION_PLC_PORT");
    const QDir captures(qEnvironmentVariable("VISION_CAPTURE_ROOT"));
    if (!port || port == 1502 || !captures.exists("../controllers/TestGuard/TestGuard.exe"))
        return 10;
    // 只写入独立测试工位，保留实际收到的互锁原因供验收时复查。
    const auto file = captures.absoluteFilePath("../manual.db");
    ManualDialog dialog(nullptr, vision::Product::Round,
        [file](QString action, QString state, QString detail, QString alarm) {
            station::Journal::record(file, action, "四孔圆件", state, {{"说明", detail}}, alarm);
        });
    dialog.setAttribute(Qt::WA_DontShowOnScreen);
    dialog.show();
    auto button = [&](const char *id) { return dialog.findChild<QPushButton *>(id); };
    auto result = dialog.findChild<QLabel *>("manualResult");
    if (!result)
        return 11;
    const char *steps[] = {"enterManual", "action2", "action11", "action1", "enterAuto"};
    int step = 0;
    QTimer check;
    QObject::connect(&check, &QTimer::timeout, &dialog, [&] {
        const auto message = result->text();
        if (step == 5) {
            if (!button("enterManual")->isEnabled())
                return;
            app.exit(message.startsWith("已完成") ? 0 : 12);
            return;
        }
        auto *b = button(steps[step]);
        if (!b || !b->isEnabled())
            return;
        if (step == 3) {
            if (!message.startsWith("已拒绝") || !message.contains("抬起")) {
                app.exit(13);
                return;
            }
            if (!dialog.grab().save(captures.absoluteFilePath("../manual-preview.png"))) {
                app.exit(14);
                return;
            }
        } else if (step > 0 && !message.startsWith("已完成")) {
            app.exit(15);
            return;
        }
        std::cout << steps[step] << std::endl;
        ++step;
        b->click();
    });
    check.start(40);
    QTimer::singleShot(30000, &dialog, [&] { app.exit(16); });
    if (const int status = app.exec()) return status;
    const auto alarms = station::Journal::read(file,{});
    if (!alarms.error.isEmpty() || alarms.rows.size()!=1 || alarms.rows.front().code!="INTERLOCK" ||
        !alarms.rows.front().message.contains("抬起")) return 17;
    station::LogFilter filter;
    filter.kind = station::LogKind::Operation;
    const auto events = station::Journal::read(file,filter);
    if (!events.error.isEmpty() || events.rows.size()!=10) return 18;
    for (int i=0; i<5; ++i) {
        const auto &sent = events.rows.at(9-i*2);
        const auto &reply = events.rows.at(8-i*2);
        const auto op = i==0 ? "MANUAL_MODE" : i==4 ? "AUTO_MODE" : "MANUAL_ACTION";
        if (sent.code!=op || sent.result!="REQUESTED" || reply.code!=op ||
            reply.result!=(i==2 ? "REJECTED" : "SUCCESS")) return 19;
    }
    std::cout << "Verified 5 manual requests, 5 responses and 1 interlock alarm" << std::endl;
    return 0;
}

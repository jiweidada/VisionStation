#include "StationWindow.h"
#include <QApplication>
#include <QTimer>
#include <QTableWidget>
#include <QComboBox>
#include <QSpinBox>

namespace {
bool expectedResults(const QTableWidget *table, bool online, bool six)
{
    if (!table || table->rowCount() != (online ? (six ? 6 : 3) : 16))
        return false;
    const auto matches = [table](int row, int column, const QString &expected) {
        const auto *item = table->item(row, column);
        return item && item->text() == expected;
    };
    if (online)
        return matches(0, 1, "NG") && matches(0, 2, "3") && matches(1, 1, "OK") && matches(2, 2, "1、3") &&
               (!six || (matches(3, 1, "OK") && matches(4, 2, "2") && matches(5, 1, "OK")));
    return matches(3, 2, "1、3");
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const bool online = app.arguments().contains("--plc-test");
    const bool six = online && app.arguments().contains("--six");
    const bool test = online || app.arguments().contains("--ui-test");
    const auto appDir = QCoreApplication::applicationDirPath();
    StationWindow window(appDir + (test ? "/batch-tests/ui" : "/results"));
    if (test)
        window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    // 自动验收走与按钮相同的启动逻辑，使用独立的测试输出目录。
    if (test) {
        window.resize(1220, 802);
        if (online)
            window.findChild<QComboBox *>("source")->setCurrentIndex(1);
        if (six) window.findChild<QSpinBox *>()->setValue(6);
        window.start();
        QTimer monitor;
        QObject::connect(&monitor, &QTimer::timeout, &window, [&] {
            if (window.running())
                return;
            monitor.stop();
            auto *table = window.findChild<QTableWidget *>();
            if (!window.complete() || !expectedResults(table, online, six)) {
                window.grab().save(appDir + "/ui-failure.png");
                app.exit(2);
                return;
            }
            window.selectRow(online ? 2 : 3);
            QTimer::singleShot(150, &window, [&] {
                const auto preview = appDir + (online ? "/plc-preview.png" : "/ui-preview.png");
                app.exit(window.grab().save(preview) ? 0 : 3);
            });
        });
        monitor.start(60);
        QTimer::singleShot(online ? 300000 : 30000, &window, [&] { app.exit(4); });
        return app.exec();
    }
    return app.exec();
}

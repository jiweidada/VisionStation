#include "StationWindow.h"
#include <QApplication>
#include <QTimer>
#include <QTableWidget>

int main(int argc, char **argv)
{
    QApplication app(argc,argv);
    const bool test = app.arguments().contains("--ui-test");
    const auto appDir = QCoreApplication::applicationDirPath();
    StationWindow window(appDir + (test ? "/batch-tests/ui" : "/results"));
    if (test)
        window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    // 自动验收走与按钮相同的启动逻辑，使用独立的测试输出目录。
    if (test) {
        window.resize(1220,802);
        window.start();
        QTimer monitor;
        QObject::connect(&monitor,&QTimer::timeout,&window,[&]{
            if (window.running()) return;
            monitor.stop();
            auto *table=window.findChild<QTableWidget *>();
            if (!window.complete() || !table || table->rowCount()!=16 ||
                table->item(3,2)->text()!=QStringLiteral("1、3")) {
                app.exit(2);
                return;
            }
            window.selectRow(3);
            QTimer::singleShot(150,&window,[&]{
                app.exit(window.grab().save(appDir+"/ui-preview.png") ? 0 : 3);
            });
        });
        monitor.start(60);
        QTimer::singleShot(30000,&window,[&]{app.exit(4);});
        return app.exec();
    }
    return app.exec();
}

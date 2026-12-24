#include "Viewer.h"
#include <QtTest>
#include <QApplication>
#include <QFile>
#include <QJsonObject>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QScrollArea>

using namespace viewer;
namespace {
QString ip() {return qEnvironmentVariable("VIEWER_IP","127.0.0.1");}
QString scene() {return qEnvironmentVariable("VIEWER_SCENE");}
QString folder() {return qEnvironmentVariable("VIEWER_RESULT");}
QString signalFile(const QString& name) {return QDir(folder()).filePath(name);}
bool touch(const QString& file) {QFile f(file);return f.open(QIODevice::WriteOnly);}
template<class T> T* get(Viewer& w,const char* id) {
    auto *item=w.findChild<T*>(id);
    if (!item) qFatal("Unknown widget: %s",id);
    return item;
}
QPushButton* btn(Viewer& w,const char* id) {return get<QPushButton>(w,id);}
QDoubleSpinBox* spin(Viewer& w,const char* id) {return get<QDoubleSpinBox>(w,id);}
void click(Viewer& w,const char* id) {
    auto *b=btn(w,id);
    QVERIFY2(b->isEnabled(),id);
    QTest::mouseClick(b,Qt::LeftButton);
}
bool waitForSearch(Viewer& w) {
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.show();QTest::qWait(20);
    return QTest::qWaitFor([&]{return !w.busy() && !w.log().isEmpty();},5000);
}
bool openDevice(Viewer& w) {
    if (!waitForSearch(w)) return false;
    auto *list=get<QComboBox>(w,"device");
    int selected=list->findText(ip(),Qt::MatchContains);
    if (selected<0) return false;
    list->setCurrentIndex(selected);
    click(w,"link");
    return QTest::qWaitFor([&]{return w.mode()==Mode::Idle && !w.busy();},9000);
}
bool picture(Viewer& w,const QString& path) {
    w.repaint();
    return w.grab().save(path);
}
}
class ViewerTests:public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        theme();
        QCoreApplication::setOrganizationName("AutomationLabTests");
        QCoreApplication::setApplicationName("ViewerTests");
    }
    void offline() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        Viewer w(temp.path());
        QVERIFY(waitForSearch(w));
        QVERIFY(!btn(w,"trigger")->isEnabled());
        QVERIFY(!btn(w,"save")->isEnabled());
        QVERIFY(!btn(w,"apply")->isEnabled());
        QVERIFY(!btn(w,"stream")->isEnabled());
        for(auto* id:{"gain","exposure","fps","roiWidth","roiHeight","offsetX","offsetY"}) {
            auto* box=spin(w,id);
            QVERIFY2(box->geometry().right()<box->parentWidget()->width(),id);
        }
        QVERIFY(w.fontMetrics().inFont(QChar(0x76f8)));
        QVERIFY(picture(w,"offline.png"));
        w.resize(1010,650);QTest::qWait(35);
        QVERIFY(w.width()<=1010);
        QVERIFY(picture(w,"compact.png"));
        auto* address=get<QComboBox>(w,"device");
        address->setEditText("invalid-address");
        click(w,"link");
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.mode(),Mode::Offline);
        QVERIFY(w.log().last().contains("IPv4"));
        QVERIFY(!saveFrame({},temp.path()).error.isEmpty());
        click(w,"history");
        QTRY_VERIFY(w.findChild<QPlainTextEdit*>()!=nullptr);
        QVERIFY(w.findChild<QPlainTextEdit*>()->toPlainText().contains("IPv4"));
        w.findChild<QPlainTextEdit*>()->window()->close();
        w.close();QTRY_VERIFY(!w.isVisible());
    }
    void profile() {
        Viewer w(folder());
        QVERIFY2(openDevice(w),qPrintable(w.log().join("  ")));
        auto* sn=get<QLabel>(w,"serial");
        QVERIFY(sn->text().contains(qEnvironmentVariable("VIEWER_SERIAL")));
        QVERIFY(!btn(w,"save")->isEnabled());
        QCOMPARE(spin(w,"gain")->maximum(),qEnvironmentVariableIntValue("VIEWER_GAIN")*1.0);
        auto* format=get<QComboBox>(w,"format");
        QVERIFY(format->count()>=2);
        const auto original=format->currentText();
        QVERIFY(touch(QDir(scene()).filePath("save-next")));
        click(w,"trigger");
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && w.displayed().raw,6000);
        auto first=w.displayed();
        QVERIFY(first.trigger);QCOMPARE(first.format,original);
        QCOMPARE(first.raw->width,uint32_t(spin(w,"roiWidth")->value()));
        QCOMPARE(first.raw->height,uint32_t(spin(w,"roiHeight")->value()));
        QVERIFY(picture(w,signalFile("shot.png")));
        click(w,"save");
        QTRY_VERIFY_WITH_TIMEOUT(!w.saving() && !w.recentPath().isEmpty(),8000);
        const auto saved=w.recentPath();
        QImage photo(saved+"/image.png");
        QVERIFY(photo.convertToFormat(QImage::Format_RGB888)==first.rgb);
        QFile raw(saved+"/image.raw");
        QVERIFY(raw.open(QIODevice::ReadOnly));
        QCOMPARE(raw.size(),qint64(first.raw->size));
        QVERIFY(raw.readAll()==QByteArray::fromRawData(reinterpret_cast<const char*>(first.raw->data),raw.size()));
        QCOMPARE(QDir(w.recentPath()).entryList(QDir::Files).size(),3);
        click(w,"actual");
        QCOMPARE(get<QLabel>(w,"percent")->text(),QString("100%"));
        click(w,"zoomIn");
        QCOMPARE(get<QLabel>(w,"percent")->text(),QString("125%"));
        click(w,"cross");
        QVERIFY(btn(w,"cross")->isChecked());
        auto* canvas=get<Canvas>(w,"canvas");
        auto center=canvas->rect().center();
        QMouseEvent move(QEvent::MouseMove,center,canvas->mapToGlobal(center),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(canvas,&move);
        click(w,"fit");
        click(w,"cross");
        click(w,"stream");
        QTRY_VERIFY_WITH_TIMEOUT(w.mode()==Mode::Streaming && w.displayed().raw &&
                                 w.displayed().raw->frameId>first.raw->frameId,5000);
        QVERIFY(!btn(w,"trigger")->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(get<QLabel>(w,"rate")->text()!="—",4000);
        QVERIFY(picture(w,signalFile("live.png")));
        auto t=w.displayed().raw->deviceTimeNs;
        spin(w,"exposure")->setValue(5000);
        spin(w,"gain")->setValue(2.0);
        spin(w,"fps")->setValue(4.0);
        spin(w,"roiWidth")->setValue(640);spin(w,"roiHeight")->setValue(480);
        spin(w,"offsetX")->setValue(40);spin(w,"offsetY")->setValue(24);
        const int target=format->findText("12",Qt::MatchContains);
        format->setCurrentIndex(target<0?1:target);
        auto chosen=format->currentText();
        if (qEnvironmentVariableIntValue("VIEWER_GAIN")==36) {
            spin(w,"gain")->setValue(36);
            click(w,"apply");
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),8000);
            QCOMPARE(w.mode(),Mode::Streaming);
            QCOMPARE(format->currentText(),original);
            QCOMPARE(spin(w,"gain")->value(),0.);
            QVERIFY(w.log().last().contains("参数超出范围"));
            spin(w,"exposure")->setValue(5000);
            spin(w,"gain")->setValue(2.);
            spin(w,"fps")->setValue(4.);
            spin(w,"roiWidth")->setValue(640);spin(w,"roiHeight")->setValue(480);
            spin(w,"offsetX")->setValue(40);spin(w,"offsetY")->setValue(24);
            format->setCurrentIndex(target);
        }
        click(w,"apply");
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && w.mode()==Mode::Streaming && w.displayed().raw &&
            w.displayed().raw->width==640,8000);
        auto frame=w.displayed();
        QVERIFY(frame.raw->deviceTimeNs>t);
        QCOMPARE(frame.raw->x,40U);QCOMPARE(frame.raw->y,24U);
        QCOMPARE(frame.raw->height,480U);QCOMPARE(frame.settings.exposureUs,5000.);
        QCOMPARE(frame.settings.gainDb,2.);QCOMPARE(frame.settings.fps,4.);
        QCOMPARE(frame.format,chosen);
        QVERIFY(!btn(w,"apply")->isEnabled());
        if (qEnvironmentVariableIntValue("VIEWER_GAIN")==36) QCOMPARE(spin(w,"gain")->maximum(),24.0);
        click(w,"stream");
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && w.mode()==Mode::Idle,5000);
        auto prev=w.displayed().raw->deviceTimeNs;
        spin(w,"offsetX")->setValue(1000);
        spin(w,"roiWidth")->setValue(spin(w,"roiWidth")->maximum());
        click(w,"apply");
        QVERIFY(w.log().last().contains("取图区域"));
        click(w,"revert");
        QCOMPARE(spin(w,"roiWidth")->value(),640.);
        spin(w,"gain")->setValue(3);
        click(w,"refresh");QTRY_VERIFY(!w.busy());
        QCOMPARE(spin(w,"gain")->value(),2.);
        click(w,"trigger");
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && w.displayed().raw && w.displayed().trigger,5000);
        QVERIFY(w.displayed().raw->deviceTimeNs>prev);
        click(w,"save");
        QTRY_VERIFY_WITH_TIMEOUT(!w.saving() && w.recentPath()!=saved,8000);
        QVERIFY(picture(w,signalFile("roi.png")));
        click(w,"link");
        QTRY_VERIFY(!w.busy() && w.mode()==Mode::Offline);
        QVERIFY(!w.displayed().raw && !btn(w,"save")->isEnabled());
        get<QComboBox>(w,"device")->setEditText(ip());
        click(w,"link");QTRY_VERIFY_WITH_TIMEOUT(w.mode()==Mode::Idle && !w.busy(),8000);
        click(w,"stream");QTRY_VERIFY(w.displayed().raw!=nullptr);
        w.close();QTRY_VERIFY_WITH_TIMEOUT(!w.isVisible(),6000);
    }

    void timeout() {
        Viewer w(folder());
        QVERIFY(openDevice(w));
        click(w,"trigger");QTRY_VERIFY(w.displayed().raw!=nullptr);
        QVERIFY(touch(QDir(scene()).filePath("hold-sensor")));
        int ticks=0;
        QTimer pulse;connect(&pulse,&QTimer::timeout,&w,[&]{++ticks;});pulse.start(40);
        click(w,"trigger");
        QVERIFY(w.busy());QVERIFY(!btn(w,"save")->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),6000);
        QVERIFY(ticks>15);
        QCOMPARE(w.mode(),Mode::Idle);
        QCOMPARE(get<QLabel>(w,"timeout")->text(),QString("1"));
        QVERIFY(!w.displayed().raw);
        QVERIFY(!btn(w,"save")->isEnabled());
        QVERIFY(w.log().last().contains("超时"));
        QVERIFY(picture(w,signalFile("timeout.png")));
        QVERIFY(QFile::remove(QDir(scene()).filePath("hold-sensor")));
        click(w,"trigger");QTRY_VERIFY(w.displayed().raw!=nullptr);
        QCOMPARE(w.displayed().raw->frameId,uint64_t(2));
        pulse.stop();w.close();QTRY_VERIFY(!w.isVisible());
    }
    void recover() {
        Viewer w(folder());
        QVERIFY(openDevice(w));
        spin(w,"exposure")->setValue(3800.);
        spin(w,"gain")->setValue(3.);
        click(w,"apply");QTRY_VERIFY(!w.busy());
        click(w,"stream");QTRY_VERIFY(w.displayed().raw!=nullptr);
        auto session=w.displayed().raw->sessionId;
        QVERIFY(touch(signalFile("ready")));
        QTRY_VERIFY_WITH_TIMEOUT(w.mode()==Mode::Lost,12000);
        QVERIFY(!w.displayed().raw && !btn(w,"save")->isEnabled() && !btn(w,"trigger")->isEnabled());
        QVERIFY(touch(signalFile("lost")));
        if (qEnvironmentVariableIsSet("VIEWER_SWAP")) {
            QTRY_VERIFY_WITH_TIMEOUT(w.log().join(" ").contains("拒绝连接"),35000);
            QVERIFY(w.mode()==Mode::Lost && !w.displayed().raw);
            QVERIFY(picture(w,signalFile("refused.png")));
            QVERIFY(touch(signalFile("refused")));
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(signalFile("retry")),50000);
            click(w,"recover");
        }
        QTRY_VERIFY_WITH_TIMEOUT(w.mode()==Mode::Streaming && w.displayed().raw!=nullptr,45000);
        QVERIFY(w.displayed().raw->sessionId!=session);
        QCOMPARE(w.displayed().settings.exposureUs,3800.);
        QCOMPARE(w.displayed().settings.gainDb,3.);
        QVERIFY(!w.displayed().trigger);
        QVERIFY(picture(w,signalFile("recovered.png")));
        w.close();QTRY_VERIFY_WITH_TIMEOUT(!w.isVisible(),6000);
    }
};
QTEST_MAIN(ViewerTests)
#include "ViewerTests.moc"

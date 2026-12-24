#pragma once
#include "Parameters.h"
#include "Canvas.h"
#include <QFutureWatcher>
#include <QMainWindow>
#include <QThread>
#include <QTimer>
#include <QElapsedTimer>
#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <optional>
#include "FrameStore.h"

namespace viewer {
class Viewer final: public QMainWindow {
    Q_OBJECT
public:
    explicit Viewer(QString folder={},QWidget *parent=nullptr);
    ~Viewer() override;
    Mode mode() const {return current;}
    const Frame& displayed() const {return last;}
    bool busy() const;
    bool saving() const {return writer.isRunning();}
    QString recentPath() const {return lastFolder;}
    QStringList log() const {return entries;}
    void search();
protected:
    void closeEvent(QCloseEvent *event) override;
private:
    void header(QVBoxLayout *root);
    QWidget* previewPanel();
    void bottom(QVBoxLayout* root);
    void select();
    void start(Command job);
    void completed(const Reply& r);
    void schedule();
    void controls();
    void message(const QString& text,bool error=false,const QString& detail={});
    void resetImage(const QString &title,const QString &hint);
    void showFrame(const Frame &frame);
    void stats(const CameraStats& s);
    void save();
    void history();
    void storageMenu();
    void finish();
    QString selectedAddress() const;

    CameraWorker *worker;
    QThread thread;
    QFutureWatcher<SaveResult> writer;
    QTimer next;
    QElapsedTimer fpsClock;
    int frameCount=0,retries=0;
    bool wasStreaming=false,closing=false,finished=false;
    Mode current=Mode::Offline;
    std::optional<Op> running;
    std::optional<Command> pending;
    Frame last;
    CameraCapabilities caps{};
    QStringList entries;
    QString folder,lastFolder;
    Devices devices;

    Combo *device;
    QPushButton *scan,*link,*recover,*stream,*trigger,*store,*folderButton;
    QList<QPushButton*> tools;
    QLabel *status,*metadata,*position,*percent,*fps,*received,*missed,*timeouts,*serial,*notice,*noticeTime;
    Parameters *params;
    Canvas *canvas;
    QPlainTextEdit *events=nullptr;
};
}

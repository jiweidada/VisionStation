#pragma once

#include "batch/BatchManager.h"
#include "execution/storage/BatchStorage.h"
#include "recovery/RecoveryRecord.h"
#include <QImage>
#include <QObject>
#include <QJsonObject>
#include <QThreadPool>
#include <memory>

namespace station { class DatabaseQueue; class StationDatabase; }

class BatchWorker;
class PlcClient;

// 每次启动对应一份运行记录。仅包含已完成检测的盘，界面按盘序号回看。
class StationController final : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Running, Stopping, Completed, Stopped, Failed, Interrupted };
    struct Run {
        State state = State::Idle;
        bool online = false;
        QString captureFolder, resultDir, error;
        QString runKey, databasePath;
        int total = 0, ok = 0, ng = 0, failed = 0, saveErrors = 0;
        int stored = 0; // PLC 确认的 NG 台累计占用数
        std::vector<vision::TaskRecord> tasks;
    };

    explicit StationController(QString outputRoot, QObject *parent = nullptr, QString databasePath = {});
    ~StationController() override;
    // onlineTrays 为零时读取离线目录，否则先由 PLC 客户端生成本批采集目录。
    bool start(const QString &folder, const QString &reference, const vision::Recipe &recipe,
               int onlineTrays = 0, qint64 versionId = 0);
    void logAction(const QString &action, const QString &target, const QString &result,
                   const QJsonObject &details = {}, const QString &alarmCode = {},
                   const QString &errorCode = {}, const QString &runKey = {});
    void stop();
    void checkUnfinished();
    bool resume(const QString &runKey);
    bool abandon(const QString &runKey);
    const std::vector<station::RecoveryInfo> &unfinished() const { return unfinished_; }
    const Run &run() const { return run_; }
    const QString &databasePath() const { return databasePath_; }
    const QString &outputRoot() const { return outputRoot_; }
    bool running() const;
    bool complete() const { return run_.state == State::Completed; }
    void reset();

    static int maxTrays();
    static int port(vision::Product product);
    static QString captureRoot(vision::Product product);

signals:
    void journalChanged();
    void offlineInterrupted(int count);
    void recoveryListChanged(QString error);
    void recoveryStatus(QString message);
    void batchStarted(int total);
    void stepChanged(const vision::TaskRecord &task);
    void previewReady(const QString &name, const QImage &image);
    void slotCaptured(int sequence, int slot, QString frame, const QImage &image);
    void taskDone(const vision::TaskRecord &task);
    void progress(const QString &status);
    void placementConfirmed(int sequence, int carrier, int ngSlot);
    void finished();

private:
    void startWorker(vision::BatchRequest request);
    QString prepareOnline(int count, vision::Product product);
    void submitVerdict(int sequence, vision::Verdict verdict);
    void persist(std::function<void(station::StationDatabase &)> write,
                 std::function<void()> success = {});
    void databaseFailed(const QString &error);
    void acceptTask(const vision::TaskRecord &task, bool replay = false);
    void connectRecovery();
    void resumePrepared();
    void suspend(const QString &reason);
    void addError(const QString &message);
    void finishIfReady();

    const QString outputRoot_;
    const QString databasePath_;
    QThreadPool auditPool_;
    qint64 versionId_ = 0;
    bool stoppedByUser_ = false;
    std::unique_ptr<station::DatabaseQueue> database_;
    std::unique_ptr<station::DatabaseQueue> lookup_;
    std::vector<station::RecoveryInfo> unfinished_;
    std::shared_ptr<station::RecoveryRecord> restoring_;
    bool interrupted_ = false;
    int pendingWrites_ = 0, pendingCamera_ = 0;
    std::shared_ptr<vision::BatchReport> report_;
    bool storageFailed_ = false, finalizing_ = false, sorted_ = false;
    Run run_;
    BatchWorker *worker_ = nullptr;
    PlcClient *plc_ = nullptr;
    std::vector<vision::TrayPlacement> placements_;
};

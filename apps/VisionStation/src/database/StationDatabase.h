#pragma once

#include "batch/BatchManager.h"
#include "execution/storage/BatchStorage.h"
#include "recovery/RecoveryRecord.h"
#include <QLockFile>
#include <QJsonObject>
#include <QObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

namespace station {

struct BatchStart {
    QString file, runKey, directory, reference, station;
    vision::Recipe recipe;
    int count = 0;
    quint32 plcBatch = 0;
    qint64 versionId = 0;
    QString sourceKey;
};

// 一个实例只服务一次运行。所有接口（包括析构）都在同一个写入线程调用。
class StationDatabase final : public QObject {
public:
    ~StationDatabase() override;
    void begin(const BatchStart &start);
    static int recoverOffline(const QString &file);
    std::vector<RecoveryInfo> pending(const QString &file);
    RecoveryRecord restore(const QString &file, const QString &runKey);
    void abandon(const QString &file, const QString &runKey);
    void interrupt(const QString &reason);
    void trace(const QString &type, const QString &reason);
    void ready(int sequence, const QString &input, int carrier, int remaining, int stored);
    void save(int sequence, const vision::TaskRecord &task);
    void confirm(const vision::TrayPlacement &placement);
    void event(int sequence, const QString &type, const QJsonObject &payload = {});
    void finish(const QString &status, const QString &error, bool exported, int stored);
    QString finishAndExport(const QString &status, const QString &error,
                            const vision::BatchReport &report, int stored);
    void operation(const QString &action, const QString &target, const QString &result,
                   const QJsonObject &details = {}, bool automatic = false);
    void alarm(const QString &source, const QString &code, const QString &message, int sequence = 0);
    void recovered(const QString &code, const QString &reason);
    void systemError(const QString &code, const QString &message, int sequence = 0);

private:
    friend class Journal;
    friend class RecipeStore;
    bool mysql() const { return db_.driverName() == "QMYSQL"; }
    QString lockRow() const { return mysql() ? " FOR UPDATE" : ""; }
    void readOnly(const QString &file);
    static QJsonObject parameters(const BatchStart &start, const QString &reference);
    void claim(const QString &station);
    bool tryClaim(const QString &station);
    QString absolute(const QString &path) const;
    void restoreSlots(qint64 tray, vision::TaskRecord &task);
    std::unique_ptr<QLockFile> lock_;
    void open(const QString &file);
    QSqlQuery query(const QString &sql, const QVariantList &values = {});
    void transaction(const std::function<void()> &write);
    QString path(const std::filesystem::path &file) const;
    qint64 recipeVersion(const BatchStart &start, const QString &params);
    void saveFrames(qint64 tray, const vision::TaskRecord &task);
    void saveRound(qint64 tray, const vision::TaskRecord &task);
    void closeBatch(const QString &status, const QString &error, const QString &exportState, int stored);
    QSqlDatabase db_;
    QString base_;
    qint64 batch_ = 0;
    quint32 plcBatch_ = 0;
    int planned_ = 0, completed_ = 0, confirmed_ = 0;
    vision::Product product_ = vision::Product::Round;
};

QString timestamp();
void require(bool ok, const QString &message);

} // namespace station

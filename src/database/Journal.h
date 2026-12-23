#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QHash>

namespace station {

enum class LogKind { Alarm, Operation, System };

struct LogFilter {
    LogKind kind = LogKind::Alarm;
    QString text;
    QDateTime from, through;
    bool activeOnly = false;
    int page = 0;
    static constexpr int pageSize = 100;
};

struct LogEntry {
    qint64 id = 0;
    QString time, batch, runKey, source, code, message, target, result, acknowledged, cleared;
    int sequence = 0;
};

struct LogPage {
    QList<LogEntry> rows;
    QString error;
    int active = 0;
    bool more = false;
};

// 非批次操作、报警处置以及日志查询各用独立连接，不占用 PLC 写队列。
class Journal {
public:
    static const QHash<QString,QString> &labels();
    static QString operatorName();
    static LogPage read(const QString &file, const LogFilter &filter);
    static void handle(const QString &file, qint64 id, bool clear, const QString &note);
    static void record(const QString &file, const QString &action, const QString &target,
                       const QString &result, const QJsonObject &details = {},
                       const QString &alarmCode = {}, const QString &errorCode = {},
                       const QString &runKey = {});
    static QString emergency(const QString &file, const QString &runKey, const QString &message);
};

} // namespace station

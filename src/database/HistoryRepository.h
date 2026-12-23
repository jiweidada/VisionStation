#pragma once

#include <QDateTime>
#include <QList>
#include <QPointF>
#include <QStringList>
#include <optional>

namespace history {

// 起止时间都包含所选的整秒。判定和缺陷筛选作用于同一盘。
struct Filter {
    QDateTime from, through;
    QString number, product, status, verdict, defect, runType;
    int version = 0;
    qint64 recipeId = 0;
};

struct Counts {
    qint64 planned = 0, ok = 0, ng = 0, errors = 0, skipped = 0, confirmed = 0;
    qint64 processed() const { return ok + ng + errors; }
};

struct Batch {
    qint64 id = 0;
    QString key, number, product, recipe, status, runType, plc, mode, station;
    int version = 0;
    QDateTime started;
    Counts counts;
};

struct RecipeChoice {
    qint64 id;
    QString product, name;
    QList<int> versions;
};

struct Page {
    static constexpr int size = 25;
    int index = 0, total = 0;
    int pages() const { return (total + size - 1) / size; }
    Counts counts;
    QList<Batch> rows;
    QStringList products, defects;
    QList<int> versions;
    QList<RecipeChoice> recipes;
};

struct Finding {
    QString code, description;
    int pin = 0;
    std::optional<QPointF> pixel;
};

struct Measurement {
    QString item, verdict;
    double nominal, lower, upper;
    std::optional<double> value;
};

struct SourceInfo {
    QString sha256, recordedAt;
    qint64 bytes = 0;
};

struct Slot {
    int number = 0;
    QString verdict, summary, error, original, marked;
    QList<Finding> findings;
    QList<Measurement> measurements;
    SourceInfo source;
};

struct Tray {
    int sequence = 0;
    QString carrier, verdict, placement, error, readState, inspectState, saveState;
    QString original, marked;
    QList<Slot> parts;
    SourceInfo source;
};

struct Event {
    int sequence;
    QString type, time, details;
};

struct Review {
    Batch batch;
    QString sourceKey, sourceNumber;
    QString error, recipeSnapshot, directory, exportStatus;
    QDateTime ended;
    QList<Tray> trays;
    QList<Event> events;
};

// 每次调用在调用线程独立打开只读连接。异常交给调用方显示，未建库时不创建文件。
Page search(const QString &file, const Filter &filter, int page = 0);
Review review(const QString &file, const QString &runKey);
int exportCsv(const QString &file, const Filter &filter, const QString &output);

} // namespace history

#pragma once

#include <QThread>
#include <functional>

namespace station {
class StationDatabase;
using Write = std::function<void(StationDatabase &)>;

// 同一批的写入按投递顺序串行执行。失败后封住待处理的后续操作。
class DatabaseQueue final {
public:
    explicit DatabaseQueue(QObject *receiver);
    ~DatabaseQueue();
    void submit(Write write, std::function<void(QString)> completed);

private:
    QThread thread_;
    StationDatabase *database_;
    QObject *receiver_;
    QString failure_; // 只在数据库线程内访问
};
} // namespace station

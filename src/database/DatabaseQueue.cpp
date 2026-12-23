#include "DatabaseQueue.h"
#include "StationDatabase.h"
#include <exception>

namespace station {
DatabaseQueue::DatabaseQueue(QObject *receiver)
    : database_(new StationDatabase), receiver_(receiver)
{
    database_->moveToThread(&thread_);
    QObject::connect(&thread_, &QThread::finished, database_, &QObject::deleteLater);
    thread_.setObjectName("StationDatabase");
    thread_.start();
}

DatabaseQueue::~DatabaseQueue()
{
    // 退出窗口也要等已入队的提交结束。数据库线程从不等待界面线程。
    QMetaObject::invokeMethod(database_, [] {}, Qt::BlockingQueuedConnection);
    thread_.quit();
    thread_.wait();
}

void DatabaseQueue::submit(Write write, std::function<void(QString)> completed)
{
    QMetaObject::invokeMethod(database_, [this, write=std::move(write), completed=std::move(completed)] {
        if (failure_.isEmpty()) {
            try {
                write(*database_);
            } catch (const std::exception &e) {
                failure_ = QString::fromUtf8(e.what());
            }
        }
        QMetaObject::invokeMethod(receiver_, [completed, error=failure_] { completed(error); },
                                  Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}
} // namespace station

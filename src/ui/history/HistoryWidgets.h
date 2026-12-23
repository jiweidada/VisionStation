#pragma once

#include "Product.h"
#include "ui/Theme.h"
#include <QtWidgets>
#include <exception>
#include <memory>

namespace history::ui {

inline QString windowStyle()
{
    return stationui::controls();
}

// 查询和读图只捕获值，窗口关闭时取消回调即可。依赖所属对象的任务必须等它退出。
class Jobs final : public QObject {
public:
    enum class Mode { Join, Background };
    explicit Jobs(Mode mode = Mode::Join) : mode_(mode), pool_(new QThreadPool(qApp))
    {
        pool_->setMaxThreadCount(1);
    }
    ~Jobs() override
    {
        cancel();
        if (mode_ == Mode::Background) {
            // 单线程队列保证此时所有访问 pool 的任务已结束，退出应用时由 qApp 兜底。
            pool_->start([pool = pool_] { pool->deleteLater(); });
        } else {
            pool_->waitForDone();
            delete pool_;
        }
    }
    void cancel()
    {
        current_.reset();
        pool_->clear();
    }

    template<class Work, class Done, class Error>
    void start(Work work, Done done, Error error)
    {
        cancel();
        current_ = std::make_shared<int>();
        std::weak_ptr<int> active = current_;
        pool_->start([pool = pool_, active, work, done, error] {
            try {
                auto result = work();
                QMetaObject::invokeMethod(pool, [active, done, result = std::move(result)] {
                    if (!active.expired()) done(result);
                }, Qt::QueuedConnection);
            } catch (const std::exception &e) {
                const auto message = QString::fromUtf8(e.what());
                QMetaObject::invokeMethod(pool, [active, error, message] {
                    if (!active.expired()) error(message);
                }, Qt::QueuedConnection);
            }
        });
    }

private:
    const Mode mode_;
    QThreadPool *const pool_;
    std::shared_ptr<int> current_;
};

inline QString productName(const QString &code)
{
    for (auto p : {vision::Product::Round, vision::Product::Pico, vision::Product::Charger,
                   vision::Product::Soic16, vision::Product::Lqfp48})
        if (code == vision::spec(p).key)
            return QString::fromUtf8(vision::spec(p).name);
    return code;
}

inline QString caption(const QString &code)
{
    static const QHash<QString,QString> names{
        {"RUNNING","运行中"}, {"COMPLETED","已完成"}, {"STOPPED","已停止"}, {"FAILED","异常结束"},
        {"INTERRUPTED","已中断"}, {"ONLINE","联机"}, {"OFFLINE","离线"}, {"RECHECK","复检"},
        {"defect","缺陷检测"}, {"measure","量测"}, {"both","检测与量测"},
        {"SKIPPED","跳过"}, {"PENDING","待处理"}, {"SAVED","已保存"}, {"success","成功"},
        {"skipped","跳过"}, {"pending","待处理"}, {"failed","失败"}, {"running","进行中"},
        {"MISSING_PART","缺件"}, {"EMPTY","整件缺失"}, {"BENT_PIN","弯脚"}, {"MISSING_PIN","缺脚"},
        {"ORIENTATION","芯片方向错误"}, {"USB_MISSING","USB 接口漏装"}, {"USB_SHIFT","USB 偏位"},
        {"BUTTON_MISSING","按键漏装"}, {"CAP_MISSING","电容漏装"}, {"IC_MISSING","芯片漏装"},
        {"IC_REVERSED","芯片装反"}
    };
    return names.value(code, code);
}

inline QString color(const QString &code)
{
    if (code == "OK" || code == "COMPLETED") return stationui::positive;
    if (code == "NG" || code == "FAILED") return stationui::negative;
    if (code == "ERROR" || code == "INTERRUPTED") return stationui::warning;
    if (code == "RUNNING") return "#222222";
    return "#5d5d5d";
}

inline QLabel *label(const QString &text = {}, const QString &style = {})
{
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    if (!style.isEmpty()) l->setStyleSheet(style);
    return l;
}

inline QPushButton *button(const QString &text, const QString &name)
{
    auto *b = new QPushButton(text);
    b->setObjectName(name);
    stationui::decorateAction(b);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

inline QTableWidget *table(const QString &name, const QStringList &headers)
{
    auto *t = new QTableWidget(0, int(headers.size()));
    t->setObjectName(name);
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(39);
    t->setShowGrid(false);
    t->setAlternatingRowColors(true);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    return t;
}

inline QTableWidgetItem *cell(QTableWidget *t, int row, int col, const QString &text,
                              const QString &tone = {})
{
    auto *item = new QTableWidgetItem(text);
    item->setTextAlignment(Qt::AlignCenter);
    item->setToolTip(text.toHtmlEscaped());
    if (!tone.isEmpty()) {
        item->setForeground(QColor(color(tone)));
        auto font = t->font();
        font.setBold(true);
        item->setFont(font);
    }
    t->setItem(row, col, item);
    return item;
}

} // namespace history::ui

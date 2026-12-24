#include "database/Connection.h"
#include "HistoryWindow.h"
#include "HistoryWidgets.h"
#include "ReviewPage.h"

namespace history::ui {
namespace {
QComboBox *choice(const QString &id, const QString &title, const QStringList &keys = {})
{
    auto *box = new QComboBox;
    box->setObjectName(id);
    box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    box->setMinimumWidth(94);
    box->addItem(title, "");
    for (const auto &key : keys)
        box->addItem(caption(key), key);
    return box;
}

void clearOptions(QComboBox *box)
{
    while (box->count() > 1)
        box->removeItem(box->count() - 1);
}

QString countLabel(QString name, qint64 value, QString tone = "#212121")
{
    return QString("<span style='color:#5d5d5d'>%1</span>&nbsp;&nbsp;"
                   "<b style='font-size:18px;color:%2'>%3</b>").arg(name, tone).arg(value);
}
} // namespace

HistoryWindow::HistoryWindow(const QString &stationFile, QWidget *parent)
    : QWidget(parent, Qt::Window), stationFile_(stationFile), jobs_(new Jobs(Jobs::Mode::Background))
{
    setObjectName("history");
    setWindowTitle("VisionStation   |   历史批次与检测复盘");
    setMinimumSize(1020, 650);
    const auto space = screen()->availableGeometry().size();
    resize(std::min(1370, space.width()-40), std::min(840, space.height()-65));
    setStyleSheet(windowStyle());
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0,0,0,0);
    pages_ = new QStackedWidget;
    root->addWidget(pages_);
    list_ = buildList();
    pages_->addWidget(list_);
    review_ = new ReviewPage;
    pages_->addWidget(review_);
    connect(review_,&ReviewPage::recheckRequested,this,&HistoryWindow::recheckRequested);
    connect(review_,&ReviewPage::showSource,this,&HistoryWindow::showRun);
    connect(review_, &ReviewPage::back, this, [this] {
        review_->clear();
        pages_->setCurrentWidget(list_);
        table_->setFocus();
    });
    openFile(stationFile_);
}

HistoryWindow::~HistoryWindow() { delete jobs_; }

QWidget *HistoryWindow::buildFilters()
{
    auto *box = new QFrame;
    box->setObjectName("card");
    auto *group = new QVBoxLayout(box);
    group->setContentsMargins(15,12,15,12);
    group->setSpacing(10);
    auto *top = new QHBoxLayout;
    group->addLayout(top);
    dates_ = new QCheckBox("开始时间");
    dates_->setObjectName("limitTime");
    dates_->setToolTip("按批次创建时间筛选，采用本地时间，包含起止秒");
    top->addWidget(dates_);
    auto date = [&](const QString &name) {
        auto *d = new QDateTimeEdit;
        d->setObjectName(name);
        d->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
        d->setCalendarPopup(true);
        d->setEnabled(false);
        d->setMinimumWidth(176);
        connect(dates_, &QCheckBox::toggled, d, &QWidget::setEnabled);
        top->addWidget(d);
        return d;
    };
    from_ = date("historyFrom");
    top->addWidget(label("至"));
    through_ = date("historyThrough");
    top->addSpacing(10);
    top->addWidget(label("批次编号"));
    number_ = new QLineEdit;
    number_->setObjectName("historyNumber");
    number_->setClearButtonEnabled(true);
    number_->setPlaceholderText("输入批次号或 PLC 批号");
    top->addWidget(number_, 3);
    product_ = choice("historyProduct", "全部产品");
    top->addWidget(product_, 2);
    runType_ = choice("historyRunType", "全部来源", {"ONLINE","OFFLINE","RECHECK"});
    top->addWidget(runType_, 2);
    auto *bottom = new QHBoxLayout;
    group->addLayout(bottom);
    recipe_ = choice("historyRecipe", "全部配方");
    version_ = choice("historyVersion", "全部版本");
    version_->setToolTip("先选择具体配方，再按版本筛选");
    connect(product_, &QComboBox::currentIndexChanged, this, [this] { refreshRecipes(false); });
    connect(recipe_, &QComboBox::currentIndexChanged, this, [this] { refreshRecipes(false); });
    status_ = choice("historyStatus", "全部批次状态",
                     {"COMPLETED","STOPPED","FAILED","INTERRUPTED","RUNNING"});
    verdict_ = choice("historyVerdict", "全部载盘判定", {"OK","NG","ERROR","SKIPPED","PENDING"});
    defect_ = choice("historyDefect", "全部缺陷类型");
    bottom->addWidget(recipe_, 4);
    bottom->addWidget(version_, 2);
    bottom->addWidget(status_, 2);
    bottom->addWidget(verdict_, 2);
    bottom->addWidget(defect_, 3);
    auto *reset = button("重置", "resetHistory");
    auto *searchButton = button("查询", "searchHistory");
    searchButton->setProperty("primary", true);
    bottom->addWidget(reset);
    bottom->addWidget(searchButton);
    connect(reset, &QPushButton::clicked, this, [this] { resetFilters(); query(0); });
    connect(number_, &QLineEdit::returnPressed, this, [this] { query(0); });
    connect(searchButton, &QPushButton::clicked, this, [this] { query(0); });
    return box;
}

QWidget *HistoryWindow::buildList()
{
    auto *list = new QWidget;
    auto *layout = new QVBoxLayout(list);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    auto *band = new QFrame;
    band->setObjectName("band");
    auto *head = new QHBoxLayout(band);
    head->setContentsMargins(20,13,20,13);
    head->addWidget(stationui::symbol("history","#212121",22));
    head->addWidget(label("历史批次", "color:#171717;font-size:20px;font-weight:bold;"));
    head->addSpacing(12);
    source_ = label("", "color:#5d5d5d;font-size:13px;");
    source_->setObjectName("historySource");
    source_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    head->addWidget(source_, 1);
    local_ = button("返回本机库", "localHistory");
    auto *open = button("打开历史库…", "openHistoryDb");
    head->addWidget(local_);
    head->addWidget(open);
    layout->addWidget(band);
    connect(local_, &QPushButton::clicked, this, [this] { openFile(stationFile_); });
    connect(open, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, "选择只读历史库", {},
                                                      "SQLite 数据库 (*.db *.sqlite *.sqlite3)");
        if (!path.isEmpty()) openFile(path);
    });
    auto *body = new QVBoxLayout;
    body->setContentsMargins(18,15,18,14);
    body->setSpacing(12);
    layout->addLayout(body,1);
    body->addWidget(buildFilters());
    stats_ = new QLabel;
    stats_->setObjectName("historyStats");
    stats_->setTextFormat(Qt::RichText);
    stats_->setStyleSheet("background:white;border:1px solid #e5e5e5;border-radius:8px;padding:12px 14px;");
    stats_->setToolTip("按符合条件的批次汇总其全部盘。已检 = OK + NG + ERROR，回执只统计已确认的放盘。");
    body->addWidget(stats_);
    table_ = table("historyBatches", {"批次编号","开始时间","产品","配方 / 版本","来源","批次状态",
                                      "已检 / 计划","OK","NG","ERROR","跳过","回执"});
    auto *h = table_->horizontalHeader();
    const int widths[] = {148,166,136,150,56,90,90,49,49,68,53,53};
    for (int i = 0; i < table_->columnCount(); ++i) {
        h->setSectionResizeMode(i, QHeaderView::Interactive);
        table_->setColumnWidth(i, widths[i]);
    }
    for (int col : {0,2}) h->setSectionResizeMode(col, QHeaderView::Stretch);
    table_->setToolTip("双击批次查看原始检测记录");
    body->addWidget(table_, 1);
    empty_ = label("", "color:#5d5d5d;background:white;font-size:15px;padding:20px;");
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignCenter);
    body->addWidget(empty_, 1);
    auto *foot = new QHBoxLayout;
    message_ = label();
    message_->setObjectName("historyMessage");
    message_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    foot->addWidget(message_, 1);
    prev_ = button("上一页", "prevPage");
    next_ = button("下一页", "nextPage");
    position_ = label();
    export_ = button("导出 CSV", "historyCsv");
    export_->setToolTip("按上次查询条件导出所有页，使用导出时已入库的数据");
    reviewButton_ = button("查看复盘", "openReview");
    reviewButton_->setProperty("primary", true);
    for (QWidget *w : QList<QWidget*>{prev_, position_, next_, export_, reviewButton_})
        foot->addWidget(w);
    body->addLayout(foot);
    connect(prev_, &QPushButton::clicked, this, [this] { query(page_.index - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { query(page_.index + 1); });
    connect(export_, &QPushButton::clicked, this, &HistoryWindow::saveCsv);
    connect(reviewButton_, &QPushButton::clicked, this, &HistoryWindow::openBatch);
    connect(table_, &QTableWidget::cellDoubleClicked, this, &HistoryWindow::openBatch);
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row) {
        reviewButton_->setEnabled(row >= 0);
    });
    auto edited = [this] {
        if (page_.total == 0) return;
        prev_->setEnabled(false);
        next_->setEnabled(false);
        export_->setEnabled(false);
        notice("筛选条件已修改，点击查询更新结果。");
    };
    connect(number_, &QLineEdit::textChanged, this, edited);
    connect(dates_, &QCheckBox::toggled, this, edited);
    for (auto *d : {from_, through_}) connect(d, &QDateTimeEdit::dateTimeChanged, this, edited);
    for (auto *box : {product_, recipe_, version_, runType_, status_, verdict_, defect_})
        connect(box, &QComboBox::currentIndexChanged, this, edited);
    return list;
}

void HistoryWindow::refreshRecipes(bool keepVersion)
{
    const QSignalBlocker blockRecipe(recipe_), blockVersion(version_);
    const auto product = product_->currentData().toString();
    const auto id = recipe_->currentData().toLongLong();
    const auto version = keepVersion ? version_->currentData().toInt() : 0;
    clearOptions(recipe_);
    clearOptions(version_);
    for (const auto &r : page_.recipes) {
        if (!product.isEmpty() && r.product != product) continue;
        recipe_->addItem(product.isEmpty() ? productName(r.product) + " · " + r.name : r.name, r.id);
        if (r.id != id) continue;
        recipe_->setCurrentIndex(recipe_->count() - 1);
        for (int v : r.versions) {
            version_->addItem("V" + QString::number(v), v);
            if (version == v) version_->setCurrentIndex(version_->count() - 1);
        }
    }
    version_->setEnabled(recipe_->currentIndex() > 0);
}

void HistoryWindow::resetFilters()
{
    const auto today = QDate::currentDate();
    dates_->setChecked(false);
    from_->setDateTime(today.startOfDay());
    through_->setDateTime(today.endOfDay());
    number_->clear();
    for (auto *box : {product_, recipe_, version_, runType_, status_, verdict_, defect_})
        box->setCurrentIndex(0);
}

Filter HistoryWindow::criteria() const
{
    Filter f;
    if (dates_->isChecked()) {
        f.from = from_->dateTime();
        f.through = through_->dateTime();
    }
    f.number = number_->text().trimmed();
    f.product = product_->currentData().toString();
    f.recipeId = recipe_->currentData().toLongLong();
    f.version = version_->currentData().toInt();
    f.runType = runType_->currentData().toString();
    f.status = status_->currentData().toString();
    f.verdict = verdict_->currentData().toString();
    f.defect = defect_->currentData().toString();
    return f;
}

void HistoryWindow::notice(const QString &text, bool error)
{
    message_->setStyleSheet(error ? "color:#a34121;" : "color:#5d5d5d;");
    message_->setText(text);
    message_->setToolTip(text.toHtmlEscaped());
}

void HistoryWindow::setBusy(bool busy, const QString &message)
{
    list_->setEnabled(!busy);
    notice(message);
}

void HistoryWindow::showRun(const QString &key)
{
    requestedKey_ = key;
    openFile(stationFile_);
}

void HistoryWindow::openFile(const QString &file)
{
    file_ = file;
    review_->clear();
    pages_->setCurrentWidget(list_);
    local_->setVisible(file != stationFile_);
    source_->setText((file == stationFile_ ? QString("本机库") : QString("外部库")) +
                     "  ·  只读     " + station::connection::label(file));
    source_->setToolTip(QDir::toNativeSeparators(file).toHtmlEscaped());
    for (auto *box : {product_, recipe_, version_, defect_}) {
        const QSignalBlocker block(box);
        clearOptions(box);
    }
    resetFilters();
    showPage({});
    query(0);
}

void HistoryWindow::query(int index)
{
    const auto filter = criteria();
    setBusy(true, "正在查询…");
    jobs_->start([file = file_, filter, index] { return search(file, filter, index); },
        [this, filter](const Page &page) {
            applied_ = filter;
            showPage(page);
            setBusy(false, page.total ? "双击批次查看复盘，点击查询可刷新数据" : "未查到匹配批次");
            if (!requestedKey_.isEmpty()) openBatch();
        }, [this](const QString &error) {
            requestedKey_.clear();
            showPage({});
            empty_->setText(error);
            setBusy(false, {});
            notice("查询未完成，请检查时间范围或数据库文件。", true);
        });
}

void HistoryWindow::showPage(const Page &page)
{
    page_ = page;
    for (const auto &key : page.products)
        if (product_->findData(key) < 0) product_->addItem(productName(key), key);
    refreshRecipes(true);
    for (const auto &key : page.defects) {
        if (defect_->findData(key) >= 0) continue;
        const auto name = caption(key);
        defect_->addItem(name == key ? key : name + "   ·   " + key, key);
    }
    const auto &c = page.counts;
    const QStringList stats{countLabel("命中批次", page.total), countLabel("批内已检", c.processed()),
        countLabel("OK", c.ok, color("OK")), countLabel("NG", c.ng, color("NG")),
        countLabel("ERROR", c.errors, color("ERROR")), countLabel("跳过", c.skipped), countLabel("确认回执", c.confirmed)};
    stats_->setText(stats.join("&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;"));
    table_->setRowCount(0);
    table_->setRowCount(int(page.rows.size()));
    for (int row = 0; row < page.rows.size(); ++row) {
        const auto &b = page.rows[row];
        auto *first = cell(table_, row, 0, b.number);
        first->setData(Qt::UserRole, b.key);
        first->setToolTip(QString("库内编号 %1    工位 %2\nPLC 批号 %3\n%4")
                          .arg(b.id).arg(b.station, b.plc.isEmpty() ? "—" : b.plc, b.key).toHtmlEscaped());
        cell(table_, row, 1, b.started.toString("yyyy-MM-dd HH:mm:ss"));
        cell(table_, row, 2, productName(b.product));
        cell(table_, row, 3, b.recipe + "  V" + QString::number(b.version));
        cell(table_, row, 4, caption(b.runType));
        cell(table_, row, 5, caption(b.status), b.status);
        const auto &n = b.counts;
        cell(table_, row, 6, QString("%1 / %2").arg(n.processed()).arg(n.planned));
        cell(table_, row, 7, QString::number(n.ok), n.ok ? "OK" : "");
        cell(table_, row, 8, QString::number(n.ng), n.ng ? "NG" : "");
        cell(table_, row, 9, QString::number(n.errors), n.errors ? "ERROR" : "");
        cell(table_, row, 10, QString::number(n.skipped));
        cell(table_, row, 11, QString::number(n.confirmed));
    }
    empty_->setText("没有符合条件的历史批次。请调整筛选条件或点击重置。");
    empty_->setVisible(!page.total);
    table_->setVisible(page.total);
    if (page.total) table_->setCurrentCell(0,0);
    position_->setText(QString("  %1 / %2  ").arg(page.total ? page.index+1 : 0).arg(page.pages()));
    prev_->setEnabled(page.index > 0);
    next_->setEnabled(page.index+1 < page.pages());
    reviewButton_->setEnabled(page.total);
    export_->setEnabled(page.total);
}

void HistoryWindow::openBatch()
{
    const int row = table_->currentRow();
    if (!list_->isEnabled() || (requestedKey_.isEmpty() && (row < 0 || row >= page_.rows.size()))) return;
    const auto key = requestedKey_.isEmpty() ? page_.rows[row].key : requestedKey_;
    requestedKey_.clear();
    for (int i=0;i<page_.rows.size();++i)
        if (page_.rows.at(i).key==key) table_->setCurrentCell(i,0);
    setBusy(true, "正在读取检测记录…");
    jobs_->start([file = file_, key] { return review(file, key); },
        [this](const Review &result) {
            setBusy(false, "双击批次查看复盘，点击查询可刷新数据");
            review_->display(result, applied_, file_ == stationFile_, recheckEnabled_);
            pages_->setCurrentWidget(review_);
        }, [this](const QString &error) { setBusy(false, {}); notice(error, true); });
}

void HistoryWindow::saveCsv()
{
    const auto name = "历史批次_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".csv";
    auto path = QFileDialog::getSaveFileName(this, "导出全部匹配批次到新文件", name, "CSV 表格 (*.csv)",
                                             nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty()) return;
    if (!path.endsWith(".csv", Qt::CaseInsensitive)) path += ".csv";
    setBusy(true, "正在导出全部符合条件的批次…");
    jobs_->start([file = file_, filter = applied_, path] { return exportCsv(file, filter, path); },
        [this, path](int count) {
            setBusy(false, QString("已导出 %1 个批次    %2").arg(count).arg(QDir::toNativeSeparators(path)));
        }, [this](const QString &error) { setBusy(false, {}); notice(error, true); });
}
} // namespace history::ui

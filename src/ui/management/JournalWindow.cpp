#include "JournalWindow.h"

using namespace history::ui;
using namespace station;

namespace {
QString dateLabel(const QString &value)
{
    if (value.isEmpty()) return "—";
    return QDateTime::fromString(value,Qt::ISODateWithMs).toLocalTime().toString("yyyy-MM-dd HH:mm:ss");
}

QString title(const QString &code)
{
    return Journal::labels().value(code,caption(code));
}

QString details(const QString &value)
{
    const auto json = QJsonDocument::fromJson(value.toUtf8());
    if (!json.isObject()) return value;
    const auto object = json.object();
    QStringList fields;
    for (auto i=object.begin();i!=object.end();++i) {
        const auto text = i.value().toVariant().toString();
        if (!text.isEmpty()) fields << i.key() + "  " + text;
    }
    return fields.join("    ·    ");
}
} // namespace

JournalWindow::JournalWindow(const QString &file, QWidget *parent) : QWidget(parent,Qt::Window), file_(file)
{
    setObjectName("journalWindow");
    setWindowTitle("VisionStation   |   报警与操作日志");
    setMinimumSize(980,610);
    resize(screen()->availableGeometry().size().boundedTo({1340,815}) - QSize(32,52));
    setStyleSheet(windowStyle());
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    auto *head = new QFrame;
    head->setObjectName("band");
    auto *bar = new QHBoxLayout(head);
    bar->setContentsMargins(20,16,20,16);
    bar->addWidget(stationui::symbol("bell-ring","#171717",22));
    bar->addWidget(label("报警与操作日志","color:#171717;font-weight:bold;font-size:20px;"));
    bar->addSpacing(16);
    summary_ = label("","color:#955307;font-weight:bold;");
    bar->addWidget(summary_,1);
    bar->addWidget(label("本机用户    " + Journal::operatorName(),"color:#5d5d5d;"));
    root->addWidget(head);
    auto *body = new QVBoxLayout;
    body->setContentsMargins(18,15,18,12);
    body->setSpacing(12);
    root->addLayout(body,1);
    tabs_ = new QTabBar;
    tabs_->setObjectName("journalTabs");
    tabs_->setExpanding(false);
    for (auto *name : {"设备报警","操作日志","系统日志"}) tabs_->addTab(name);
    auto *line = new QHBoxLayout;
    line->addWidget(tabs_);
    line->addStretch();
    active_ = new QCheckBox("只看未解除");
    active_->setObjectName("activeOnly");
    line->addWidget(active_);
    body->addLayout(line);
    auto *filters = new QHBoxLayout;
    time_ = new QCheckBox("时间范围");
    filters->addWidget(time_);
    auto date = [&](const QDateTime &dt) {
        auto *edit = new QDateTimeEdit(dt);
        edit->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
        edit->setCalendarPopup(true);
        edit->setEnabled(false);
        connect(time_,&QCheckBox::toggled,edit,&QWidget::setEnabled);
        filters->addWidget(edit);
        return edit;
    };
    from_ = date(QDate::currentDate().startOfDay());
    filters->addWidget(label("至"));
    through_ = date(QDate::currentDate().endOfDay());
    search_ = new QLineEdit;
    search_->setObjectName("logSearch");
    search_->setPlaceholderText("批次号、PLC 批号、人员、代码或内容");
    search_->setClearButtonEnabled(true);
    filters->addWidget(search_,1);
    auto *refresh = button("查询","logRefresh");
    refresh->setProperty("primary",true);
    auto *reset = button("重置","logReset");
    filters->addWidget(reset);
    filters->addWidget(refresh);
    body->addLayout(filters);
    table_ = table("journalTable",{});
    body->addWidget(table_,1);
    details_ = new QPlainTextEdit;
    details_->setObjectName("logDetail");
    details_->setReadOnly(true);
    details_->setFixedHeight(102);
    body->addWidget(details_);
    auto *actions = new QHBoxLayout;
    review_ = button("查看关联批次","journalReview");
    actions->addWidget(review_);
    note_ = new QLineEdit;
    note_->setObjectName("alarmNote");
    note_->setMaxLength(500);
    note_->setPlaceholderText("填写排查和处理结果，解除时必填。只更新记录，不复位设备。");
    actions->addWidget(note_,1);
    ack_ = button("确认报警","ackAlarm");
    ack_->setProperty("primary",true);
    clear_ = button("登记解除","clearAlarm");
    actions->addWidget(ack_);
    actions->addWidget(clear_);
    body->addLayout(actions);
    auto *foot = new QHBoxLayout;
    message_ = label("","color:#5d5d5d;");
    message_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    foot->addWidget(message_,1);
    prev_ = button("上一页","logPrev");
    pageText_ = label();
    next_ = button("下一页","logNext");
    foot->addWidget(prev_);
    foot->addWidget(pageText_);
    foot->addWidget(next_);
    body->addLayout(foot);
    connect(tabs_,&QTabBar::currentChanged,this,[this] { table_->setCurrentCell(-1,-1); search_->clear(); reload(); });
    connect(active_,&QCheckBox::toggled,this,[this] { reload(); });
    connect(refresh,&QPushButton::clicked,this,[this] { reload(); });
    connect(search_,&QLineEdit::returnPressed,this,[this] { reload(); });
    connect(reset,&QPushButton::clicked,this,[this] {
        const QSignalBlocker block(active_);
        active_->setChecked(false);
        time_->setChecked(false);
        search_->clear();
        reload();
    });
    connect(prev_,&QPushButton::clicked,this,[this]{reload(index_-1);});
    connect(next_,&QPushButton::clicked,this,[this]{reload(index_+1);});
    connect(ack_,&QPushButton::clicked,this,[this]{handle(false);});
    connect(clear_,&QPushButton::clicked,this,[this]{handle(true);});
    connect(table_,&QTableWidget::currentCellChanged,this,[this]{selectRow();});
    connect(review_,&QPushButton::clicked,this,[this]{
        const int row = table_->currentRow();
        if (row>=0) emit openBatch(page_.rows.at(row).runKey);
    });
    reload();
}

void JournalWindow::reload(int page)
{
    LogFilter filter;
    filter.kind = LogKind(tabs_->currentIndex());
    filter.page = index_ = std::max(0,page);
    filter.text = search_->text();
    filter.activeOnly = active_->isChecked();
    if (time_->isChecked()) {
        filter.from = from_->dateTime();
        filter.through = through_->dateTime();
    }
    const auto selected = table_->currentRow()<0 ? -1 : page_.rows.at(table_->currentRow()).id;
    setEnabled(false);
    message_->setText("正在读取…");
    jobs_.start([file=file_,filter]{return Journal::read(file,filter);},
        [this,selected](const LogPage &data){showRecords(data,selected);},
        [this](const QString &error){ LogPage data; data.error=error; showRecords(data,-1); });
}

void JournalWindow::showRecords(const LogPage &data, qint64 selected)
{
    const bool alarms = tabs_->currentIndex()==0;
    const bool operations = tabs_->currentIndex()==1;
    for (QWidget *item : QList<QWidget*>{active_,note_,ack_,clear_}) item->setVisible(alarms);
    summary_->setText(data.error.isEmpty() ? QString("未解除报警    %1").arg(data.active) : "读取异常");
    page_ = data;
    QStringList headers{"发生时间","批次编号"};
    if (alarms) headers << "盘序" << "来源" << "报警代码" << "状态" << "报警内容";
    else if (operations) headers << "操作人员" << "操作" << "对象" << "结果" << "详情";
    else headers << "盘序" << "来源" << "异常类型" << "错误信息";
    const QList<int> widths = alarms ? QList<int>{172,154,50,92,152,80} :
                              operations ? QList<int>{172,154,104,117,118,86} :
                                           QList<int>{172,154,54,104,156};
    const QSignalBlocker block(table_);
    table_->clear();
    table_->setColumnCount(int(headers.size()));
    table_->setHorizontalHeaderLabels(headers);
    for (int i=0;i<widths.size();++i) {
        table_->horizontalHeader()->setSectionResizeMode(i,QHeaderView::Interactive);
        table_->setColumnWidth(i,widths[i]);
    }
    table_->horizontalHeader()->setSectionResizeMode(int(headers.size()-1),QHeaderView::Stretch);
    table_->setRowCount(int(data.rows.size()));
    int current = data.rows.isEmpty() ? -1 : 0;
    for (int i=0;i<data.rows.size();++i) {
        const auto &e = data.rows[i];
        if (e.id==selected) current=i;
        cell(table_,i,0,dateLabel(e.time));
        cell(table_,i,1,e.batch.isEmpty() ? "—" : e.batch);
        if (operations) {
            cell(table_,i,2,e.source);
            cell(table_,i,3,title(e.code));
            cell(table_,i,4,e.target);
            cell(table_,i,5,title(e.result),e.result=="SUCCESS" ? "OK" : e.result);
        } else {
            cell(table_,i,2,e.sequence ? QString::number(e.sequence) : QString("—"));
            cell(table_,i,3,e.source);
            cell(table_,i,4,alarms ? e.code : title(e.code));
            if (alarms) {
                const bool active = e.cleared.isEmpty();
                cell(table_,i,5,!active ? "已解除" : e.acknowledged.isEmpty() ? "待确认" : "已确认",
                     !active ? "OK" : e.acknowledged.isEmpty() ? "NG" : "ERROR");
            }
        }
        cell(table_,i,table_->columnCount()-1,details(e.message).simplified())->setTextAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    }
    table_->setCurrentCell(current,0);
    pageText_->setText(QString("  第 %1 页  ").arg(index_+1));
    prev_->setEnabled(index_>0);
    next_->setEnabled(data.more);
    message_->setText(!data.error.isEmpty() ? data.error : data.rows.isEmpty() ? "没有符合条件的记录" :
                      "选择一行查看详细记录，点击查询刷新。时间按本机时区显示。");
    message_->setToolTip(message_->text().toHtmlEscaped());
    setEnabled(true);
    selectRow();
}

void JournalWindow::selectRow()
{
    const int row = table_->currentRow();
    note_->clear();
    details_->clear();
    ack_->setEnabled(false);
    clear_->setEnabled(false);
    note_->setEnabled(false);
    review_->setEnabled(false);
    if (row<0 || row>=page_.rows.size()) return;
    const auto &e = page_.rows[row];
    review_->setEnabled(!e.runKey.isEmpty() && e.source!="应急文件");
    QStringList lines;
    const auto id = e.id ? QString("#%1    ").arg(e.id) : QString();
    lines << id + e.code + "    " + title(e.code) + "    " + e.source;
    if (tabs_->currentIndex()==0) {
        lines << QString("发生  %1      确认  %2      解除  %3").arg(dateLabel(e.time),dateLabel(e.acknowledged),
                                                                   dateLabel(e.cleared));
        const bool active = e.cleared.isEmpty();
        ack_->setEnabled(active && e.acknowledged.isEmpty());
        clear_->setEnabled(active && !e.acknowledged.isEmpty());
        note_->setEnabled(active);
    }
    lines << details(e.message);
    if (!e.target.isEmpty()) {
        QString text = e.target;
        if (tabs_->currentIndex()==0)
            for (auto *action : {"ACK_ALARM","CLEAR_ALARM","AUTO_CLEAR"}) text.replace(action,title(action));
        lines << text;
    }
    if (!e.runKey.isEmpty()) lines << "运行标识    " + e.runKey;
    details_->setPlainText(lines.join('\n'));
}

void JournalWindow::handle(bool clear)
{
    const int row=table_->currentRow();
    if (row<0 || !isEnabled()) return;
    const auto id=page_.rows.at(row).id;
    const auto note=note_->text().trimmed();
    if (clear && note.isEmpty()) {
        message_->setText("请先填写排查和处理结果。");
        note_->setFocus();
        return;
    }
    setEnabled(false);
    jobs_.start([file=file_,id,clear,note] { Journal::handle(file,id,clear,note); return true; },
        [this](bool) { emit changed(); reload(index_); },
        [this](const QString &message){setEnabled(true); message_->setText(message);});
}

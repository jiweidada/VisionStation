#include "RecheckDialog.h"
#include "application/Recheck.h"

using namespace history::ui;

RecheckDialog::RecheckDialog(QString file, QString output, QString source, QWidget *parent)
    : QDialog(parent), file_(std::move(file)), output_(std::move(output))
{
    setObjectName("recheckWindow");
    setWindowTitle("VisionStation   |   离线复检");
    setStyleSheet(windowStyle());
    setMinimumSize(860,530);
    resize(990,640);
    auto *body=new QVBoxLayout(this);
    body->setContentsMargins(18,18,18,15);
    body->setSpacing(11);
    auto *title=label("正在读取原批次…","font-weight:bold;font-size:19px;");
    body->addWidget(title);
    body->addWidget(label("按原盘序和原检测模式另建复检批次。原始记录不变，复检不发送设备指令。","color:#5d5d5d;"));
    auto *line=new QHBoxLayout;
    line->addWidget(label("复检配方"));
    versions_=new QComboBox;
    versions_->setObjectName("recheckVersion");
    versions_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    line->addWidget(versions_,1);
    start_=button("开始复检","runRecheck");
    start_->setProperty("primary",true);
    start_->setEnabled(false);
    line->addWidget(start_);
    body->addLayout(line);
    table_=table("recheckComparison",{"参数","原配方","复检配方","差异"});
    body->addWidget(table_,1);
    progress_=new QProgressBar;
    progress_->hide();
    body->addWidget(progress_);
    auto *foot=new QHBoxLayout;
    message_=label();
    message_->setWordWrap(true);
    foot->addWidget(message_,1);
    open_=button("查看复检结果","openRecheck");
    open_->setProperty("primary",true);
    open_->hide();
    cancel_=button("关闭","closeRecheck");
    foot->addWidget(open_);
    foot->addWidget(cancel_);
    body->addLayout(foot);
    connect(versions_,&QComboBox::currentIndexChanged,this,&RecheckDialog::selectVersion);
    connect(start_,&QPushButton::clicked,this,&RecheckDialog::run);
    connect(cancel_,&QPushButton::clicked,this,&RecheckDialog::reject);
    connect(open_,&QPushButton::clicked,this,&QDialog::accept);
    jobs_.start([file=file_,source]{return std::make_pair(history::review(file,source),station::RecipeStore::list(file));},
        [this,title](const auto &data) {
            source_=data.first;
            const auto &b=source_.batch;
            title->setText(QString("原批次    %1      %2   V%3      %4 盘").arg(b.number,b.recipe).arg(b.version).arg(b.counts.planned));
            const QSignalBlocker block(versions_);
            int choice=-1;
            for (const auto &p : data.second) {
                if (vision::spec(p.recipe.product).key!=b.product) continue;
                const bool same=p.name==b.recipe && p.version==b.version;
                if (!same && (choice<0 || (p.current && p.name==b.recipe))) choice=int(profiles_.size());
                profiles_<<p;
                versions_->addItem(QString("%1    V%2   %3").arg(p.name).arg(p.version)
                    .arg(same ? "· 原版本" : p.current ? "· 当前" : "· 历史"),p.versionId);
            }
            versions_->setCurrentIndex(choice<0 ? 0 : choice);
            start_->setEnabled(!profiles_.isEmpty());
            selectVersion();
        },[this,title](const QString &s){title->setText("无法复检");message_->setText(s);});
}

void RecheckDialog::reject()
{
    if (!working_) QDialog::reject();
}

void RecheckDialog::selectVersion()
{
    int index=versions_->currentIndex();
    if (index<0) return;
    const auto &profile=profiles_.at(index);
    station::Profile original;
    original.recipe.product=profile.recipe.product;
    original.params=QJsonDocument::fromJson(source_.recipeSnapshot.toUtf8()).object();
    auto changes=station::RecipeStore::compare(original,profile);
    table_->setRowCount(int(changes.size()));
    int count=0;
    for (int i=0;i<changes.size();++i) {
        const auto &d=changes[i];
        if (d.different) ++count;
        cell(table_,i,0,d.field);
        cell(table_,i,1,d.before);
        cell(table_,i,2,d.after,d.different ? "ERROR" : "");
        cell(table_,i,3,d.different ? "有变化" : "相同");
    }
    message_->setText(count ? QString("共 %1 项参数有变化").arg(count) :
                      "所选版本与原批次参数相同。可在「配方管理」创建其他版本。");
}

void RecheckDialog::run()
{
    if (working_ || versions_->currentIndex()<0) return;
    const auto version=versions_->currentData().toLongLong();
    working_=true;
    start_->setEnabled(false);
    versions_->setEnabled(false);
    cancel_->setEnabled(false);
    progress_->setRange(0,int(source_.trays.size()));
    progress_->setValue(0);
    progress_->show();
    message_->setText("正在核对原图并逐盘检测…");
    jobs_.start([this,file=file_,output=output_,key=source_.batch.key,version] {
        const auto id=station::recheck(file,output,key,version,[this](int count,int total) {
            QMetaObject::invokeMethod(this,[this,count,total] {
                progress_->setValue(count);
                message_->setText(QString("已保存 %1 / %2 盘").arg(count).arg(total));
            },Qt::QueuedConnection);
        });
        return history::review(file,id);
    },[this](const history::Review &result){compare(result);},
    [this](const QString &error){
        working_=false;
        start_->setEnabled(true);
        versions_->setEnabled(true);
        cancel_->setEnabled(true);
        message_->setText(error);
        progress_->hide();
    });
}

void RecheckDialog::compare(const history::Review &result)
{
    working_=false;
    resultKey_=result.batch.key;
    cancel_->setEnabled(true);
    start_->hide();
    progress_->hide();
    open_->show();
    table_->clearContents();
    table_->setColumnCount(5);
    table_->setHorizontalHeaderLabels({"盘序","原整盘判定","复检整盘判定","槽位判定变化","检测明细变化"});
    for (int col=0;col<4;++col) {
        table_->horizontalHeader()->setSectionResizeMode(col,QHeaderView::Interactive);
        table_->setColumnWidth(col,col==0 ? 66 : col==3 ? 180 : 110);
    }
    table_->horizontalHeader()->setSectionResizeMode(4,QHeaderView::Stretch);
    table_->setRowCount(int(result.trays.size()));
    int changed=0;
    for (int i=0;i<result.trays.size();++i) {
        const auto &before=source_.trays.at(i);
        const auto &after=result.trays.at(i);
        cell(table_,i,0,QString::number(after.sequence));
        cell(table_,i,1,before.verdict,before.verdict);
        cell(table_,i,2,after.verdict,after.verdict);
        if (before.verdict!=after.verdict) ++changed;
        QStringList differences, details;
        for (const auto &part : after.parts) {
            const auto &old=before.parts.at(part.number-1);
            if (old.verdict!=part.verdict)
                differences << QString("%1 槽 %2 → %3").arg(part.number).arg(old.verdict,part.verdict);
            if (part.verdict=="ERROR" || part.verdict=="SKIPPED") {
                details << QString("%1 槽  %2").arg(part.number).arg(caption(part.verdict));
                continue;
            }
            QStringList changes;
            auto issues=[](const history::Slot &s) {
                QStringList list;
                for (const auto &f : s.findings) list << (f.description.isEmpty() ? f.code : f.description);
                for (const auto &m : s.measurements)
                    if (m.verdict!="OK") list << m.item+" "+m.verdict;
                return list;
            };
            const auto beforeItems=issues(old), afterItems=issues(part);
            for (const auto &item : beforeItems)
                if (!afterItems.contains(item)) changes << "不再检出 "+item;
            for (const auto &item : afterItems)
                if (!beforeItems.contains(item)) changes << "新增 "+item;
            if (!changes.isEmpty()) {
                const auto failed=std::count_if(part.measurements.cbegin(),part.measurements.cend(),
                                               [](const auto &m){return m.verdict=="NG";});
                if (failed) changes << QString("复检有 %1 项量测超差").arg(failed);
                details << QString("%1 槽    %2").arg(part.number).arg(changes.join("，"));
            }
        }
        cell(table_,i,3,after.parts.isEmpty() ? "无有效记录" : differences.isEmpty() ? "无变化" : differences.join("，"));
        cell(table_,i,4,details.isEmpty() ? "无变化" : details.join('\n'),details.isEmpty() ? "" : "RUNNING");
    }
    table_->resizeRowsToContents();
    message_->setText(QString("复检批次 %1    ·    %2    ·    整盘判定变化 %3 盘    ·    ERROR %4 盘")
                      .arg(result.batch.number,caption(result.batch.status)).arg(changed).arg(result.batch.counts.errors));
}

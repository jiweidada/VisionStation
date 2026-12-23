#include "ReviewPage.h"
#include "HistoryWidgets.h"
#include "database/SourceEvidence.h"
#include "ui/ImageViewer.h"

namespace history::ui {
namespace {
QString padded(int n) { return QString("%1").arg(n, 2, 10, QChar('0')); }

QString shown(const QString &text) { return text.isEmpty() ? QString("—") : text; }

bool contains(const Slot &part, const QString &code)
{
    return std::any_of(part.findings.cbegin(), part.findings.cend(),
                       [&](const Finding &f) { return f.code == code; });
}

int priority(const QString &verdict)
{
    if (verdict == "ERROR") return 3;
    if (verdict == "NG") return 2;
    if (verdict == "OK") return 1;
    return 0;
}

QString eventName(const QString &type)
{
    static const QHash<QString,QString> names {
        {"START_REQUESTED","创建批次"}, {"PLC_BASELINE","记录 PLC 初始状态"},
        {"SLOT_SAVED","已保存槽位原图"},
        {"TRAY_READY","载盘就绪"}, {"INSPECTED","已保存检测结果"}, {"VERDICT_PENDING","结果已入库，待回传"},
        {"VERDICT_SENT","已发送判定"}, {"WRITE_ACK","收到写入应答"}, {"VERDICT_ECHO","收到判定回显"},
        {"FEED_CONFIRMED","已确认放盘"}, {"LINK_LOST","连接断开"}, {"RECONCILED","状态核对"},
        {"RESUME_REQUESTED","申请恢复"}, {"INTERRUPTED","批次中断"},
        {"STOP_REQUESTED","请求停止"}, {"BATCH_ENDED","批次结束"}
    };
    return names.value(type, type);
}

QString recipeText(const QString &json, bool raw)
{
    const auto doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject()) return json;
    if (raw) return QString::fromUtf8(doc.toJson()).trimmed();
    const auto p = doc.object();
    QStringList lines;
    auto entry = [&](const QString &key, const QString &title, const QString &unit) {
        if (p.contains(key)) lines << title + "    " + p.value(key).toVariant().toString() + unit;
    };
    if (p.contains("mode")) lines << "模式    " + caption(p.value("mode").toString());
    entry("capacity", "每盘槽位", " 个");
    entry("width_px", "图像宽度", " px");
    entry("height_px", "图像高度", " px");
    entry("field_width_mm", "视野宽度", " mm");
    entry("span_tol_mm", "孔距或外跨距公差", " mm");
    entry("pitch_tol_mm", "引脚节距公差", " mm");
    entry("offset_tol_mm", "最大偏移", " mm");
    entry("reference", "参考图", "");
    return lines.isEmpty() ? json : lines.join('\n');
}

QString eventText(const Event &e)
{
    const auto data = QJsonDocument::fromJson(e.details.toUtf8()).object();
    if (e.type == "SLOT_SAVED")
        return QString("盘 %1  槽 %2    %3    帧 %4").arg(data["sequence"].toInt())
            .arg(padded(data["slot"].toInt()), data["serial"].toString(), data["frameId"].toString());
    QStringList details;
    if (data.contains("reason")) details << data.value("reason").toString();
    if (data.contains("verdict")) details << data.value("verdict").toString();
    if (data.contains("carrier")) details << "实物盘 " + data.value("carrier").toString();
    if (data.contains("ng_slot") && data.value("ng_slot").toInt() > 0)
        details << "NG 台 " + padded(data.value("ng_slot").toInt());
    if (data.contains("status")) details << caption(data.value("status").toString());
    return details.join("    ");
}
} // namespace

ReviewPage::ReviewPage(QWidget *parent) : QWidget(parent), jobs_(new Jobs(Jobs::Mode::Background))
{
    setObjectName("historyReview");
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    auto *head = new QFrame;
    head->setObjectName("band");
    auto *row = new QHBoxLayout(head);
    row->setContentsMargins(18,12,18,12);
    row->setSpacing(10);
    auto *backButton = button("返回批次", "backToBatches");
    connect(backButton, &QPushButton::clicked, this, &ReviewPage::back);
    row->addWidget(backButton);
    title_ = label("", "color:#171717;font-size:18px;font-weight:bold;");
    title_->setObjectName("reviewTitle");
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(title_, 1);
    sourceBatch_=button("查看原批次","showOriginalBatch");
    recheck_=button("换配方复检","requestRecheck");
    row->addWidget(sourceBatch_);
    row->addWidget(recheck_);
    connect(sourceBatch_,&QPushButton::clicked,this,[this]{emit showSource(review_.sourceKey);});
    connect(recheck_,&QPushButton::clicked,this,[this]{emit recheckRequested(review_.batch.key);});
    row->addWidget(label("历史快照   ·   只读", "color:#5d5d5d;font-size:13px;"));
    root->addWidget(head);
    auto *body = new QVBoxLayout;
    body->setContentsMargins(16,13,16,15);
    body->setSpacing(11);
    root->addLayout(body, 1);
    summary_ = label("", "color:#414141;padding:2px 0;");
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    body->addWidget(summary_);
    issue_ = label("", "background:#fff1dc;color:#8c4b0b;padding:8px 12px;border-radius:5px;");
    issue_->setObjectName("reviewIssue");
    issue_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    body->addWidget(issue_);
    auto *work = new QHBoxLayout;
    work->setSpacing(12);
    body->addLayout(work, 1);
    work->addWidget(buildNavigator(), 23);
    work->addWidget(buildViewer(), 45);
    work->addWidget(buildDetails(), 32);
}

ReviewPage::~ReviewPage() { delete jobs_; }

QWidget *ReviewPage::buildNavigator()
{
    auto *card = new QFrame;
    card->setObjectName("card");
    card->setMinimumWidth(244);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(10,13,10,13);
    layout->setSpacing(9);
    layout->addWidget(label("载盘记录", "font-weight:bold;font-size:15px;"));
    trays_ = table("reviewTrays", {"盘序","实物","判定","分拣去向"});
    trays_->setStyleSheet("QTableWidget{font-size:13px;}");
    trays_->horizontalHeader()->setMinimumSectionSize(33);
    for (int col = 0; col <= 2; ++col) {
        trays_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::Fixed);
        trays_->setColumnWidth(col, col == 2 ? 59 : 40);
    }
    trays_->verticalHeader()->setDefaultSectionSize(35);
    connect(trays_, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (row >= 0) selectTray(row);
    });
    layout->addWidget(trays_, 1);
    trayTitle_ = label("", "font-weight:bold;font-size:15px;padding-top:3px;");
    layout->addWidget(trayTitle_);
    grid_ = new QGridLayout;
    grid_->setSpacing(5);
    layout->addLayout(grid_);
    noParts_ = label("", "color:#626262;padding:8px 0;");
    noParts_->setWordWrap(true);
    layout->addWidget(noParts_);
    return card;
}

QWidget *ReviewPage::buildViewer()
{
    auto *card = new QFrame;
    card->setObjectName("card");
    card->setMinimumWidth(340);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(1,10,1,10);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(12,0,12,3);
    slotTitle_ = label("", "font-size:15px;font-weight:bold;");
    slotTitle_->setObjectName("reviewSlot");
    slotTitle_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(slotTitle_, 1);
    original_ = button("原图", "historyOriginal");
    marked_ = button("标注图", "historyMarked");
    auto *group = new QButtonGroup(this);
    for (auto *b : {original_, marked_}) {
        group->addButton(b);
        b->setCheckable(true);
        bar->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this] { showLayer(true); });
    }
    layout->addLayout(bar);
    viewer_ = new ImageViewer;
    viewer_->setObjectName("historyViewer");
    layout->addWidget(viewer_, 1);
    imageNote_ = label("");
    imageNote_->setObjectName("imageNote");
    imageNote_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    imageNote_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(imageNote_);
    return card;
}

QWidget *ReviewPage::buildDetails()
{
    tabs_ = new QTabWidget;
    tabs_->setObjectName("reviewTabs");
    tabs_->setMinimumWidth(346);
    auto *info = new QWidget;
    auto *layout = new QVBoxLayout(info);
    layout->setContentsMargins(13,14,13,13);
    layout->setSpacing(10);
    layout->addWidget(label("槽位结论", "font-size:15px;font-weight:bold;"));
    slotSummary_ = label();
    slotSummary_->setObjectName("slotSummary");
    slotSummary_->setWordWrap(true);
    slotSummary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(slotSummary_);
    layout->addWidget(label("缺陷记录", "font-size:15px;font-weight:bold;padding-top:5px;"));
    findings_ = new QComboBox;
    findings_->setObjectName("historyFindings");
    findings_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    connect(findings_, &QComboBox::currentIndexChanged, this, [this] { showLayer(true); });
    layout->addWidget(findings_);
    coordinate_ = label("", "color:#626262;font-size:13px;");
    coordinate_->setWordWrap(true);
    layout->addWidget(coordinate_);
    layout->addWidget(label("量测记录    /    mm", "font-size:15px;font-weight:bold;padding-top:5px;"));
    measures_ = table("historyMeasurements", {"项目","标称","下限","上限","实测","判定"});
    measures_->setSelectionMode(QAbstractItemView::NoSelection);
    measures_->setStyleSheet("QTableWidget{font-size:12px;}");
    measures_->horizontalHeader()->setMinimumSectionSize(35);
    for (int col = 1; col < 6; ++col) {
        measures_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::Fixed);
        measures_->setColumnWidth(col, col == 5 ? 40 : 48);
    }
    layout->addWidget(measures_, 1);
    noMeasures_ = label("当前槽位没有量测记录", "color:#626262;");
    noMeasures_->setAlignment(Qt::AlignTop);
    layout->addWidget(noMeasures_, 1);
    auto *help = label("量测值按当时记录显示。NA 表示未取得有效测量值。", "color:#626262;font-size:12px;");
    help->setWordWrap(true);
    layout->addWidget(help);
    tabs_->addTab(info, "检测明细");
    auto addRecord = [this](const QString &title, const QString &id, QCheckBox *&raw) {
        auto *panel = new QWidget;
        auto *layout = new QVBoxLayout(panel);
        raw = new QCheckBox("显示原始字段");
        auto *text = new QPlainTextEdit;
        text->setObjectName(id);
        text->setReadOnly(true);
        layout->addWidget(raw);
        layout->addWidget(text,1);
        tabs_->addTab(panel, title);
        return text;
    };
    record_ = addRecord("批次与配方", "historySnapshot", rawRecipe_);
    events_ = addRecord("工位事件", "historyEvents", rawEvents_);
    connect(rawRecipe_, &QCheckBox::toggled, this, &ReviewPage::updateRecord);
    connect(rawEvents_, &QCheckBox::toggled, this, &ReviewPage::updateEvents);
    return tabs_;
}

void ReviewPage::clear()
{
    jobs_->cancel();
    viewer_->showImage({});
    source_ = overlay_ = {};
    review_ = {};
    tray_ = part_ = -1;
}

void ReviewPage::display(const Review &result, const Filter &filter, bool local, bool recheckEnabled)
{
    clear();
    review_ = result;
    filter_ = filter;
    tabs_->setCurrentIndex(0);
    const auto &b = review_.batch;
    sourceBatch_->setVisible(local && !result.sourceKey.isEmpty());
    recheck_->setVisible(local && recheckEnabled);
    const bool verified = std::all_of(result.trays.cbegin(),result.trays.cend(),[](const Tray &t) {
        return !t.parts.isEmpty() && std::all_of(t.parts.cbegin(),t.parts.cend(),[](const Slot &s) {
            return s.source.sha256.size()==64 && s.source.bytes>0;
        });
    });
    recheck_->setEnabled(verified && b.status=="COMPLETED" && b.counts.ok+b.counts.ng==b.counts.planned);
    recheck_->setToolTip(verified ? "只对已完成且每盘均有判定的本机批次另建离线复检任务"
                                  : "原图指纹不全，无法验证同图复检");
    title_->setText(QString("检测复盘    /    %1      %2    %3  V%4").arg(b.number, productName(b.product),b.recipe).arg(b.version));
    title_->setToolTip(title_->text().toHtmlEscaped());
    const auto &c = b.counts;
    summary_->setText(QString("%1     ·     %2     ·     %3     ·     %4         已检  %5 / %6       OK  %7       NG  %8"
                             "       ERROR  %9       跳过  %10       回执  %11")
                      .arg(b.started.toString("yyyy-MM-dd HH:mm:ss"), caption(b.runType),
                           caption(b.mode), caption(b.status))
                      .arg(c.processed()).arg(c.planned).arg(c.ok).arg(c.ng).arg(c.errors).arg(c.skipped).arg(c.confirmed));
    summary_->setToolTip(summary_->text());
    issue_->setText(b.status == "RUNNING" && result.error.isEmpty()
                    ? "该批次还在运行。这里只显示打开复盘时已保存的记录，返回列表重新查询可刷新。"
                    : result.error.simplified());
    issue_->setVisible(!issue_->text().isEmpty());
    issue_->setToolTip(issue_->text().toHtmlEscaped());
    int selected = -1, best = -1;
    {
        const QSignalBlocker block(trays_);
        trays_->setRowCount(0);
        trays_->setRowCount(int(review_.trays.size()));
        for (int row = 0; row < review_.trays.size(); ++row) {
            const auto &t = review_.trays[row];
            cell(trays_, row, 0, padded(t.sequence));
            cell(trays_, row, 1, shown(t.carrier));
            cell(trays_, row, 2, caption(t.verdict), t.verdict);
            cell(trays_, row, 3, t.placement);
            int score = priority(t.verdict);
            if ((filter.verdict.isEmpty() || t.verdict == filter.verdict)
                && (filter.defect.isEmpty() || std::any_of(t.parts.cbegin(), t.parts.cend(),
                    [&](const Slot &p) { return contains(p, filter.defect); })))
                score += 10;
            if (score > best) { selected = row; best = score; }
        }
        if (selected >= 0) trays_->setCurrentCell(selected,0);
    }
    selectTray(selected);
}

void ReviewPage::selectTray(int row)
{
    tray_ = row;
    part_ = -1;
    while (auto *item = grid_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int selected = -1, best = -1;
    const auto *t = row < 0 ? nullptr : &review_.trays.at(row);
    trayTitle_->setText(t ? QString("第 %1 盘    /    槽位").arg(padded(t->sequence)) : "槽位");
    noParts_->setVisible(!t || t->parts.isEmpty());
    noParts_->setText(!t ? "该批次尚无已入库载盘。" : "本盘没有槽位记录。");
    if (t) {
        const int columns = review_.batch.product == "charger" ? 2 :
                            review_.batch.product == "pico" ? 1 : 4;
        for (int i = 0; i < t->parts.size(); ++i) {
            const auto &s = t->parts.at(i);
            const auto id = padded(s.number);
            auto *b = button(id + "\n" + caption(s.verdict), "reviewPart" + id);
            b->setCheckable(true);
            b->setToolTip((s.error.isEmpty() ? s.summary : s.error).toHtmlEscaped());
            b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            b->setStyleSheet(QString("QPushButton{min-height:45px;padding:0;font-size:12px;font-weight:bold;"
                                     "color:%1;background:%2;border:1px solid %2;}"
                                     "QPushButton:hover{border-color:#333333;}"
                                     "QPushButton:checked{border:2px solid %1;}")
                .arg(color(s.verdict), s.verdict == "NG" ? "#fdefef" : s.verdict == "ERROR" ? "#fff0d4"
                                       : s.verdict == "OK" ? "#e9f6ef" : "#f0f0f0"));
            grid_->addWidget(b, i/columns, i%columns);
            connect(b, &QPushButton::clicked, this, [this,i] { selectPart(i); });
            const int score = priority(s.verdict) + (contains(s, filter_.defect) ? 10 : 0);
            if (score > best) { selected = i; best = score; }
        }
    }
    selectPart(selected);
    updateEvents();
}

void ReviewPage::selectPart(int index)
{
    part_ = index;
    for (int i = 0; i < grid_->count(); ++i)
        static_cast<QPushButton *>(grid_->itemAt(i)->widget())->setChecked(i == index);
    const auto *t = tray_ < 0 ? nullptr : &review_.trays.at(tray_);
    const auto *s = !t || index < 0 ? nullptr : &t->parts.at(index);
    slotTitle_->setText(!t ? "等待载盘记录" : s ? QString("第 %1 盘    /    槽 %2").arg(padded(t->sequence),padded(s->number))
                                                : QString("第 %1 盘").arg(padded(t->sequence)));
    QString verdict, summary;
    if (s) {
        verdict = s->verdict;
        summary = s->error.isEmpty() ? s->summary : s->error;
    } else if (t) {
        verdict = t->verdict;
        summary = t->error.isEmpty() ? "本盘没有槽位结论" : t->error;
    }
    slotSummary_->setText(!t ? "尚无检测记录" : (caption(verdict) + "    " + summary).trimmed());
    slotSummary_->setStyleSheet("font-size:15px;font-weight:bold;color:" + color(verdict) + ";");
    {
        const QSignalBlocker block(findings_);
        findings_->clear();
        if (s) {
            for (const auto &f : s->findings)
                findings_->addItem(f.description.isEmpty() ? caption(f.code) : f.description, f.code);
            // 使用占位文字后，Qt 不再自动选中首项。切盘时必须显式选择本槽的缺陷。
            if (findings_->count())
                findings_->setCurrentIndex(std::max(0, findings_->findData(filter_.defect)));
        }
        findings_->setPlaceholderText(s && s->verdict=="NG" && s->findings.isEmpty() ?
                                      "无独立缺陷记录，请核对下方量测" : "无缺陷记录");
        findings_->setEnabled(findings_->count() > 0);
    }
    const int count = s ? int(s->measurements.size()) : 0;
    measures_->setVisible(count > 0);
    noMeasures_->setVisible(count == 0);
    measures_->setRowCount(count);
    for (int i = 0; i < count; ++i) {
        const auto &m = s->measurements.at(i);
        cell(measures_, i, 0, m.item);
        auto number = [this,i](int col, double value, const QString &tone = {}) {
            auto *item = cell(measures_, i, col, QString::number(value, 'f', 3), tone);
            item->setToolTip(QString::number(value, 'g', 15) + " mm");
        };
        number(1, m.nominal);
        number(2, m.lower);
        number(3, m.upper);
        if (m.value) number(4, *m.value, m.verdict);
        else cell(measures_, i, 4, "—");
        cell(measures_, i, 5, m.verdict, m.verdict);
    }
    const bool round = review_.batch.product == "round";
    loadImages(s ? s->original : t && round ? t->original : QString(),
               s ? s->marked : t && round ? t->marked : QString(),
               s ? s->source : t && round ? t->source : SourceInfo{});
    updateRecord();
}

void ReviewPage::loadImages(const QString &original, const QString &marked, const SourceInfo &stamp)
{
    jobs_->cancel();
    stamp_ = stamp;
    sourceNote_.clear();
    source_ = overlay_ = {};
    sourcePath_ = original;
    markedPath_ = marked;
    original_->setEnabled(false);
    marked_->setEnabled(false);
    original_->setChecked(true);
    showLayer(false);
    if (original.isEmpty() && marked.isEmpty()) return;
    imageNote_->setStyleSheet("padding:3px 10px;color:#5d5d5d;font-size:13px;");
    imageNote_->setText("正在读取图片…");
    struct Images { QImage original, marked; QString note; };
    jobs_->start([original, marked, stamp] {
        Images result;
        QFile file(original);
        if (!original.isEmpty() && !original.startsWith("//") && QFileInfo(file).isFile() &&
            file.open(QIODevice::ReadOnly)) {
            const auto data = file.readAll();
            if (!stamp.sha256.isEmpty() && (stamp.bytes!=data.size() || station::sourceDigest(data)!=stamp.sha256)) {
                result.note = "原图内容已改变，已隐藏当前文件";
            } else {
                result.original = QImage::fromData(data);
                if (!result.original.isNull())
                    result.note = stamp.sha256.isEmpty() ? "未记录指纹，原图未经校验" : "原图校验通过";
            }
        }
        if (!marked.isEmpty() && !marked.startsWith("//") && QFileInfo(marked).isFile())
            result.marked = QImageReader(marked).read();
        return result;
    }, [this](const Images &images) {
        source_ = images.original;
        overlay_ = images.marked;
        sourceNote_ = images.note;
        original_->setEnabled(!source_.isNull());
        marked_->setEnabled(!overlay_.isNull());
        if (!overlay_.isNull()) marked_->setChecked(true);
        showLayer(false);
    }, [this](const QString &error) { imageNote_->setText(error); });
}

void ReviewPage::showLayer(bool keepView)
{
    std::optional<QPointF> target;
    QStringList details;
    if (tray_ >= 0 && part_ >= 0 && findings_->currentIndex() >= 0) {
        const auto &f = review_.trays.at(tray_).parts.at(part_).findings.at(findings_->currentIndex());
        target = f.pixel;
        details << f.code;
        if (f.pin) details << QString("引脚 %1").arg(f.pin);
        if (target)
            details << QString("(%1, %2) px").arg(target->x(),0,'f',1).arg(target->y(),0,'f',1);
        else
            details << "未记录坐标";
    }
    coordinate_->setText(details.join("   ·   "));
    coordinate_->setVisible(!details.isEmpty());
    const auto &image = marked_->isChecked() ? overlay_ : source_;
    viewer_->showImage(image, keepView, target);
    const QString path = marked_->isChecked() ? markedPath_ : sourcePath_;
    QStringList info;
    if (!sourceNote_.isEmpty()) info << sourceNote_;
    if (image.isNull()) {
        info << (sourcePath_.isEmpty() && markedPath_.isEmpty()
                 ? "未记录图片，仍可查看检测明细" : "图片不存在或无法读取，请核对批次与配方页的路径");
    } else {
        if (source_.isNull() && sourceNote_.isEmpty()) info << "原图不可用";
        if (overlay_.isNull()) info << (markedPath_.isEmpty() ? "未保存标注图" : "标注图不可用");
        info << QFileInfo(path).fileName() << QString("%1 × %2 px").arg(image.width()).arg(image.height());
    }
    const bool warn=source_.isNull() || stamp_.sha256.isEmpty();
    imageNote_->setStyleSheet(warn
        ? "padding:3px 10px;color:#834600;background:#fff4dd;font-size:13px;"
        : "padding:3px 10px;color:#5d5d5d;font-size:13px;");
    imageNote_->setText(info.join("    ·    "));
    imageNote_->setToolTip(QDir::toNativeSeparators(sourcePath_ + "\n" + markedPath_).toHtmlEscaped());
}

void ReviewPage::updateRecord()
{
    const auto &b = review_.batch;
    QStringList lines {
        "批次信息", "库内编号    " + QString::number(b.id), "批次号    " + b.number,
        "工位    " + b.station, "PLC 批号    " + shown(b.plc),
        "开始    " + b.started.toString("yyyy-MM-dd HH:mm:ss.zzz"),
        "结束    " + shown(review_.ended.toString("yyyy-MM-dd HH:mm:ss.zzz")),
        "报告    " + (review_.exportStatus == "FAILED" ? QString("保存失败") : caption(review_.exportStatus)),
        "结果目录    " + shown(QDir::toNativeSeparators(review_.directory))};
    if (!review_.error.isEmpty()) lines << "批次信息    " + review_.error;
    if (!review_.sourceKey.isEmpty()) lines << "原批次    " + review_.sourceNumber << "原运行标识    " + review_.sourceKey;
    if (tray_ >= 0) {
        const auto &t = review_.trays.at(tray_);
        lines << "" << QString("第 %1 盘    %2    %3").arg(padded(t.sequence), caption(t.verdict), t.placement)
              << QString("读图 %1    检测 %2    保存 %3").arg(caption(t.readState), caption(t.inspectState), caption(t.saveState));
        if (!t.error.isEmpty()) lines << t.error;
        lines << "原图    " + shown(QDir::toNativeSeparators(sourcePath_))
              << "标注图    " + shown(QDir::toNativeSeparators(markedPath_));
        if (!stamp_.sha256.isEmpty())
            lines << QString("原图大小    %1 字节").arg(stamp_.bytes)
                  << "采集记录时间    " + stamp_.recordedAt << "SHA-256    " + stamp_.sha256;
    }
    lines << "" << QString("开批配方    %1    V%2").arg(b.recipe).arg(b.version)
          << recipeText(review_.recipeSnapshot, rawRecipe_->isChecked())
          << "" << "运行标识    " + b.key;
    record_->setPlainText(lines.join('\n'));
}

void ReviewPage::updateEvents()
{
    const int seq = tray_ < 0 ? 0 : review_.trays.at(tray_).sequence;
    QStringList lines;
    for (const auto &e : review_.events) {
        if (e.sequence && e.sequence != seq) continue;
        lines << QString("%1    %2").arg(shown(e.time), e.sequence ? "第 " + padded(seq) + " 盘" : "批次");
        if (rawEvents_->isChecked()) {
            lines << e.type;
            if (!e.details.isEmpty()) lines << e.details;
        } else {
            const auto text = eventText(e);
            lines << eventName(e.type) + (text.isEmpty() ? QString() : "    ·    " + text);
        }
        lines << "";
    }
    events_->setPlainText(lines.isEmpty() ? "未记录相关工位事件" : lines.join('\n'));
}

} // namespace history::ui

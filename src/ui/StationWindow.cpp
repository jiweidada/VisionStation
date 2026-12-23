#include "database/Connection.h"
#include "database/SourceEvidence.h"
#include "Theme.h"
#include "StationWindow.h"
#include "ManualDialog.h"
#include "TrayMap.h"
#include "ImageViewer.h"
#include "ProductDialog.h"
#include "execution/image/ImageIO.h"
#include <QtWidgets>
#include <QDesktopServices>
#include <algorithm>

using vision::StepState;
using vision::Verdict;
namespace fs = std::filesystem;

namespace {
QString textPath(const fs::path &p) { return QString::fromStdWString(p.wstring()); }
fs::path filePath(const QString &s) { return fs::path(s.toStdWString()); }

QString slotList(const std::vector<int> &ids)
{
    QStringList values;
    for (const auto id : ids)
        values << QString::number(id);
    return values.join("、");
}
} // namespace

StationWindow::StationWindow(QString outputRoot, QWidget *parent, QString databasePath)
    : QWidget(parent), controller_(std::move(outputRoot), this, std::move(databasePath))
{
    buildLayout();
    refreshProfiles(0);
    bindActions();
    bindController();
    bindRecovery();
    switchRecipe();
}

void StationWindow::bindActions()
{
    connect(debug_, &QPushButton::clicked, this, [this]{
        const QString target = QString::fromUtf8(vision::spec(product()).name);
        controller_.logAction("OPEN_MANUAL",target,"SUCCESS");
        ManualDialog dialog(this,product(),[this,target](QString action,QString result,QString text,QString code) {
            controller_.logAction(action,target,result,{{"说明",text}},code);
        });
        dialog.exec();
    });
    connect(source_, &QComboBox::currentIndexChanged, this, [this](int index){
        const bool online = index == 1;
        count_->setVisible(online);
        debug_->setVisible(online);
        browse_->setVisible(!online);
        folderLabel_->setText(online ? "采集目录" : "图片目录");
        if (!electronics() && !recipe_->currentData(Qt::UserRole+2).toLongLong()) {
            const QSignalBlocker block(recipe_);
            recipe_->setCurrentIndex(index);
        }
        switchRecipe();
    });
    connect(browse_, &QPushButton::clicked, this, [this]{
        auto path = QFileDialog::getExistingDirectory(this,"选择待检图片目录",folder_->text());
        if (!path.isEmpty()) setFolder(path);
    });
    connect(recipe_, &QComboBox::activated, this, [this](int i){
        if (!recipe_->itemData(i).isValid()) chooseReference();
    });
    connect(recipe_,&QComboBox::currentIndexChanged,this,[this](int i){
        if (recipe_->itemData(i).isValid()) switchRecipe();
    });
    connect(mode_,&QComboBox::currentIndexChanged,this,[this]{ switchRecipe(); });
    connect(limits_,&QPushButton::clicked,this,[this]{ editLimits(); });
    connect(start_, &QPushButton::clicked, this, [this]{
        if (!running()) { start(); return; }
        controller_.stop();
        start_->setText("停止中…");
        start_->setEnabled(false);
    });
    const auto pinView=[this]{
        if (electronics() && running() && activeTray()) follow_->setChecked(false);
    };
    connect(preview_,&ImageViewer::interacted,this,pinView);
    connect(original_, &QPushButton::clicked, this, [this,pinView]{ pinView(); display(true,true); });
    connect(marked_, &QPushButton::clicked, this, [this,pinView]{ pinView(); display(false,true); });
    connect(open_, &QPushButton::clicked, this, [this]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(controller_.run().resultDir));
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row){
        if (!running() && !electronics() && row>=0 && row<int(controller_.run().tasks.size()))
            display(original_->isChecked());
    });
}

void StationWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const bool compact=event->size().height()<770;
    if (compact!=compact_) {
        compact_=compact;
        emit compactChanged(compact);
    }
}

void StationWindow::setFolder(const QString &path)
{
    if (running()) return;
    if (source_->currentIndex()==0) folders_[int(product())]=path;
    folder_->setText(QDir::toNativeSeparators(path));
    folder_->setToolTip(folder_->text());
    clearBatch();
}

void StationWindow::chooseReference()
{
    const auto path = QFileDialog::getOpenFileName(this,"选择四个零件齐全的参考图",folder_->text(),
                                                    "图片 (*.png *.jpg *.bmp *.jpeg *.tif *.tiff)");
    if (path.isEmpty()) {
        recipe_->setCurrentIndex(source_->currentIndex());
        return;
    }
    int index = recipe_->findData(path);
    if (index < 0) {
        index = recipe_->count()-1;
        recipe_->insertItem(index,"四工位 · "+QFileInfo(path).fileName(),path);
        recipe_->setItemData(index,path,Qt::ToolTipRole);
    }
    recipe_->setCurrentIndex(index);
}

void StationWindow::clearBatch(bool previewFirst)
{
    if (dialog_) dialog_->close();
    reviewRow_=-1;
    beforeRun_={};
    description_->setStyleSheet({});
    filename_->setToolTip({});
    controller_.reset();
    table_->setRowCount(0);
    tree_->clear();
    expand_->setEnabled(false);
    expand_->setText("全部收起");
    map_->clearBatch();
    map_->hide();
    enlarge_->setEnabled(false);
    reading_->hide();
    open_->setEnabled(false);
    previewTotal_ = 0;
    original_->setChecked(true);
    original_->setEnabled(false);
    marked_->setEnabled(false);
    preview_->showImage({});
    size_->clear();
    filename_->setText("图像预览");
    setStationState("就绪");
    showTask({});
    updateProgress();
    footer_->setText("按文件名顺序检测，单张失败后自动继续。");
    if (electronics())
        footer_->setText(QString("每盘 %1 张   ·   %2   ·   可逐槽回看")
                         .arg(vision::spec(product()).capacity).arg(mode_->toolTip()));
    footer_->setToolTip({});
    start_->setEnabled(true);
    updateRecovery();
    if (source_->currentIndex()==1) {
        footer_->setText("逐盘拍照检测，OK 放回传送带，NG 搬到暂存台。余料用完后重置 Webots 仿真。");
        if (electronics())
            footer_->setText(QString("Webots  127.0.0.1:%1    ·    逐槽拍照，每盘 %2 张    ·    OK 回线，NG 暂存")
                .arg(StationController::port(product())).arg(vision::spec(product()).capacity));
        return;
    }
    if (!previewFirst) return;
    try {
        const auto files = electronics() ? vision::listTrays(filePath(folder_->text())) :
                                          vision::listImages(filePath(folder_->text()));
        if (files.empty()) { showError("目录里没有可检测的图片"); return; }
        previewTotal_ = int(files.size());
        updateProgress();
        // 开始前可检查整盘原图，待检状态不标作 OK 或 NG。
        if (electronics()) { previewTray(files.front()); return; }
        auto first=files.front();
        filename_->setText(textPath(first.filename()));
        const auto image = vision::readImage(first);
        const QImage view(image.pixels.data(),image.width,image.height,image.width*3,QImage::Format_BGR888);
        preview_->showImage(view.copy());
        size_->setText(QString("%1 × %2 px").arg(image.width).arg(image.height));
    } catch (const std::exception &e) {
        footer_->setText("无法预览首张图像，请检查目录或启动检测查看明细。");
        footer_->setToolTip(QString::fromUtf8(e.what()));
    }
}

void StationWindow::setBusy(bool busy)
{
    recover_->setEnabled(!busy);
    debug_->setEnabled(!busy);
    source_->setEnabled(!busy);
    count_->setEnabled(!busy);
    folder_->setEnabled(!busy);
    browse_->setEnabled(!busy);
    recipe_->setEnabled(!busy);
    mode_->setEnabled(!busy);
    profiles_->setEnabled(!busy);
    limits_->setEnabled(!busy && !recipe_->currentData(Qt::UserRole+2).toLongLong());
    follow_->setVisible(busy && electronics());
    if (busy) follow_->setChecked(true);
    table_->setEnabled(!busy);
    start_->setText(busy ? "停止检测" : "启动检测");
    stationui::decorate(start_,busy ? "square" : "play","#ffffff",16);
    start_->setEnabled(true);
    start_->setStyleSheet(busy ? "QPushButton#primary {background:#ba3043;border-color:#ba3043;}"
                                "QPushButton#primary:hover {background:#a32435;}" : "");
    open_->setEnabled(!busy && !controller_.run().resultDir.isEmpty());
}

void StationWindow::start()
{
    if (running()) return;
    clearBatch(false);
    const int count = source_->currentIndex() == 1 ? count_->value() : 0;
    if (!controller_.start(folder_->text(), recipe_->currentData().toString(), selectedRecipe(), count,
                           recipe_->currentData(Qt::UserRole+2).toLongLong())) {
        showError("无法启动，请检查工位状态和盘数。");
        return;
    }
    const auto &run = controller_.run();
    if (run.online) {
        folder_->setText(QDir::toNativeSeparators(run.captureFolder));
        folder_->setToolTip(folder_->text());
    }
    setBusy(true);
    setStationState(run.online ? "联机分拣" : "检测中",Tone::Busy);
    footer_->setText(electronics() ? "正在核对载盘清单和相机配方…" : "正在加载清单并标定参考槽位…");
}

void StationWindow::bindController()
{
    connect(&controller_, &StationController::batchStarted, this, [this] {
        updateProgress();
        footer_->setText(controller_.run().online ? "连接 Webots 并检查余料…" :
                                                    "正在逐盘检测，停止后会保留已完成的结果。");
    });
    connect(&controller_, &StationController::stepChanged, this, [this](const vision::TaskRecord &task) {
        // 回看已完成的盘时，下一盘的读图进度不能覆盖当前量测表。
        if (!electronics() || !activeTray()) showTask(task);
    });
    connect(&controller_, &StationController::slotCaptured, this,
            [this](int sequence, int slot, const QString &frame, const QImage &image) {
        if (!follow_->isChecked() || (dialog_ && dialog_->isVisible())) return;
        // 当前帧没有检测结论，避免把上一盘的测量和标注放在新图旁边。
        if (activeTray()) {
            const QSignalBlocker block(tree_);
            tree_->setCurrentItem(nullptr);
            reviewRow_ = -1;
            map_->hide();
            reading_->hide();
            showTask({});
        }
        original_->setChecked(true);
        original_->setEnabled(false);
        marked_->setEnabled(false);
        enlarge_->setEnabled(false);
        filename_->setText(QString("第 %1 盘   /   槽 %2").arg(sequence).arg(slot,2,10,QChar('0')));
        filename_->setToolTip({});
        description_->setStyleSheet({});
        description_->setText(QString("已保存原图 %1 / %2    ·    相机帧 %3").arg(slot)
                              .arg(vision::spec(product()).capacity).arg(frame));
        size_->setText(QString("%1 × %2 px").arg(image.width()).arg(image.height()));
        preview_->showImage(image);
    });
    connect(&controller_, &StationController::previewReady, this, [this](const QString &name, const QImage &image) {
        if (electronics() && activeTray()) return;
        filename_->setText(name);
        preview_->showImage(image);
        size_->setText(QString("%1 × %2 px").arg(image.width()).arg(image.height()));
        marked_->setChecked(true);
    });
    connect(&controller_, &StationController::taskDone, this, &StationWindow::addRow);
    connect(&controller_, &StationController::progress, footer_, &QLabel::setText);
    connect(&controller_, &StationController::placementConfirmed, this, &StationWindow::showPlacement);
    connect(&controller_, &StationController::finished, this, &StationWindow::showSummary);
}

void StationWindow::showPlacement(int sequence, int carrier, int ngSlot)
{
    auto *tray = tree_->topLevelItem(sequence - 1);
    if (!tray) return;
    const QChar letter('A' + carrier - 1);
    tray->setData(0, Qt::UserRole, carrier);
    tray->setText(3, ngSlot ? QString("NG %1").arg(ngSlot, 2, 10, QChar('0')) : "已回线");
    tray->setForeground(3, QColor(ngSlot ? "#bc3446" : "#087554"));
    tray->setText(0, QString("%1  ·  %2").arg(letter).arg(tray->text(0)));
    tray->setToolTip(3, "PLC 已确认进给完成及暂存台占位状态");
    if (reviewRow_ == sequence - 1) {
        filename_->setText(QString("%1 盘   /   %2").arg(letter).arg(filename_->text()));
        if (dialog_ && dialog_->isVisible()) syncDialog(true);
    }
}

void StationWindow::showSummary()
{
    setBusy(false);
    if (scanRecovery_ && controller_.run().online)
        controller_.checkUnfinished();
    const auto &run = controller_.run();
    if (!run.error.isEmpty()) {
        showError(run.error);
    } else {
        const bool stopped = run.state == StationController::State::Stopped;
        setStationState(stopped ? "已停止" : run.online ? "分拣完成" : "检测完成",
                        stopped ? Tone::Warning : Tone::Ready);
        auto summary = QString("批次 %1    ·    已处理 %2 / %3 盘    ·    存图失败 %4 盘")
                           .arg(QFileInfo(run.resultDir).fileName()).arg(run.tasks.size()).arg(run.total).arg(run.saveErrors);
        if (run.online && !stopped)
            summary += QString("    ·    本批回线 %1 盘，暂存 %2 盘    ·    NG 台共 %3 盘")
                           .arg(run.ok).arg(run.ng).arg(run.stored);
        footer_->setText(summary);
        footer_->setToolTip(summary + "\n" + run.resultDir + "\n" + station::connection::label(run.databasePath));
    }
    if (run.tasks.empty() || (electronics() && !follow_->isChecked() && reviewRow_ >= 0)) return;
    // 运行结束优先定位异常和首盘 NG。主动回看的槽位保持不变。
    int row = 0;
    bool foundNg = false;
    for (int i = 0; i < int(run.tasks.size()); ++i) {
        if (!run.tasks[i].error.empty()) { row = i; break; }
        if (electronics() && !foundNg && run.tasks[i].verdict == Verdict::Ng) {
            row = i;
            foundNg = true;
        }
    }
    selectRow(row);
}

void StationWindow::updateProgress()
{
    const auto &run = controller_.run();
    const int count = int(run.tasks.size());
    const int total = run.state == StationController::State::Idle ? previewTotal_ : run.total;
    bar_->setRange(0, std::max(1, total));
    bar_->setValue(count);
    progressText_->setText(QString("%1 / %2    %3%").arg(count).arg(total).arg(total ? 100*count/total : 0));
    const int values[] = {total, run.ok, run.ng, run.failed};
    for (int i = 0; i < 4; ++i) metrics_[i]->setNum(values[i]);
}

void StationWindow::showTask(const vision::TaskRecord &task)
{
    // 同一个函数用于运行时刷新和结束后回看。状态由管理器给出，界面只负责翻译成文字和颜色。
    const QStringList names{"读图","检测","保存"};
    const StepState values[]{task.read,task.inspect,task.save};
    for (int i=0;i<3;++i) {
        QString text, style;
        switch (values[i]) {
        case StepState::Succeeded: text="成功";style="color:#087554;background:#f4f8f6;";break;
        case StepState::Failed: text="失败";style="color:#bc3446;background:#fdedef;";break;
        case StepState::Running: text="进行中";style="color:#161616;background:#ebebeb;font-weight:bold;";break;
        case StepState::Skipped: text="跳过";break;
        case StepState::Pending: text="等待";break;
        }
        if (style.isEmpty()) style="color:#626262;background:#f5f5f5;";
        steps_[i]->setStyleSheet(style+"border-radius:8px;padding:6px;font-size:13px;");
        steps_[i]->setText(names[i]+"  ·  "+text);
    }
    QString detail = "等待检测";
    if (task.verdict==Verdict::Error)
        detail = task.read==StepState::Failed ? "整盘读图失败" : "检测失败";
    else if (!task.frames.empty() && (task.verdict==Verdict::Ok || task.verdict==Verdict::Ng))
        detail = QString("%1    实有 %2 / %3 件    ·    不合格 %4 件").arg(task.verdict==Verdict::Ok ? "OK" : "NG")
            .arg(task.partCount).arg(task.frames.size()).arg(task.rejected.size());
    else if (task.verdict==Verdict::Ok)
        detail = "OK    4 个槽位齐全";
    else if (task.verdict==Verdict::Ng)
        detail = QString("NG    检出 %1 件    ·    缺件槽位 %2").arg(task.partCount).arg(slotList(task.missing));
    else if (!task.input.empty())
        detail = "正在处理  "+textPath(task.input.filename());
    if (task.save==StepState::Failed) detail+="    ·    标注图保存失败";
    description_->setText(detail);
    description_->setToolTip(QString::fromStdString(task.error));
}

void StationWindow::addRow(const vision::TaskRecord &task)
{
    QString verdict, color;
    if (task.verdict==Verdict::Ok) { verdict="OK"; color="#087554"; }
    else if (task.verdict==Verdict::Ng) { verdict="NG"; color="#bc3446"; }
    else {
        verdict="异常"; color="#955307";
        if (!electronics()) {
            preview_->showImage({});
            filename_->setText(textPath(task.input.filename()));
            size_->clear();
        }
    }
    // ! 表示未能保存标注图。检测结论仍保留，避免把有效的 NG 误算成检测异常。
    if (task.save==StepState::Failed) verdict+="  !";
    updateProgress();
    if (electronics()) {
        appendTray(task,verdict,color);
        if (follow_->isChecked() || reviewRow_<0)
            reviewTray(int(controller_.run().tasks.size())-1,-1,true);
        return;
    }
    const int row=table_->rowCount();
    table_->insertRow(row);
    const auto &bad=task.missing;
    const QStringList cells{textPath(task.input.filename()),verdict,bad.empty() ? "—" : slotList(bad)};
    for (int col=0;col<3;++col) {
        auto *item = new QTableWidgetItem(cells[col]);
        item->setTextAlignment(Qt::AlignCenter);
        item->setToolTip(task.error.empty() ? textPath(task.input) : QString::fromStdString(task.error));
        if (col==1) {
            item->setForeground(QColor(color));
            auto f = item->font(); f.setBold(true); item->setFont(f);
        }
        table_->setItem(row,col,item);
    }
    table_->scrollToBottom();
    showTask(task);
}

void StationWindow::selectRow(int row)
{
    if (running() || row<0 || row>=int(controller_.run().tasks.size())) return;
    if (electronics()) { reviewTray(row,-1,true); return; }
    const QSignalBlocker block(table_);
    table_->selectRow(row);
    display(false);
}

void StationWindow::display(bool original,bool keepView)
{
    // 回看只读取已保存的文件。图层切换与切换产品分开，前者保留缩放和拖动位置。
    const auto row=table_->currentRow();
    const auto &tasks = controller_.run().tasks;
    const auto *current=electronics() ? activeTray() :
                       row>=0 && row<int(tasks.size()) ? &tasks[row] : nullptr;
    if (!current) return;
    const auto &task=*current;
    showTask(task);
    fs::path input=task.input,marked=task.marked;
    const auto *source=&task.source;
    QString name=textPath(task.input.filename());
    std::optional<QPointF> target;
    if (!task.frames.empty()) {
        const int selected=map_->currentIndex();
        if (selected<0 || selected>=int(task.frames.size())) return;
        const auto &frame=task.frames[selected];
        if (auto *tray=tree_->topLevelItem(reviewRow_);tray && tray->data(0,Qt::UserRole).isValid())
            name=QString("%1 盘   /   %2").arg(QChar('A'+tray->data(0,Qt::UserRole).toInt()-1)).arg(name);
        name+=QString("   /   槽 %1").arg(frame.slot,2,10,QChar('0'));
        input=frame.input;
        source=&frame.source;
        marked=frame.marked;
        showMeasurements(frame);
        QString detail;
        if (frame.verdict==Verdict::Ng || frame.verdict==Verdict::Ok) {
            const auto text=frame.verdict==Verdict::Ok && selectedRecipe().mode==vision::InspectionMode::Both ?
                        QString("外观及尺寸合格") : QString::fromStdString(frame.result.summary());
            detail=(frame.verdict==Verdict::Ok ? "OK    " : "NG    ")+text;
            if (frame.result.present && !frame.result.findings.empty()) {
                const auto point=frame.result.findings.front().pixel;
                target=QPointF(point.x,point.y);
            }
        } else if (frame.verdict==Verdict::Error) detail="异常    "+QString::fromStdString(frame.error);
        else if (task.verdict==Verdict::Pending) detail="待检    "+textPath(input.filename());
        else detail="未检测    "+QString::fromStdString(task.error);
        if (task.save==StepState::Failed && frame.marked.empty()) detail+="    ·    标注图保存失败";
        description_->setStyleSheet(frame.verdict==Verdict::Ng ? "color:#bc3446;font-weight:600;" :
                                    frame.verdict==Verdict::Ok ? "color:#087554;" : "");
        description_->setToolTip(detail);
        // 标注图下方先显示主要缺陷。超差项在量测表逐条列出，悬停或大图可读完整文本。
        const auto shortText=frame.verdict==Verdict::Ng && frame.result.findings.size()==1 &&
                        frame.error.empty() ? "NG    "+QString::fromStdString(frame.result.findings[0].text) : detail;
        description_->setText(description_->fontMetrics().elidedText(shortText,Qt::ElideRight,
                                     std::max(260,description_->width()-4)));
    }
    filename_->setText(name);
    filename_->setToolTip(textPath(input));
    original_->setEnabled(true);
    marked_->setEnabled(!marked.empty());
    original=original || marked.empty();
    (original ? original_ : marked_)->setChecked(true);
    bool changed=false;
    try {
        const auto image=vision::readImage(original ? input : marked,[&](const auto &data) {
            if (!original || source->sha256.empty()) return;
            changed=station::sourceStamp(input,data).sha256!=source->sha256;
            if (changed) throw std::runtime_error("原图校验失败");
        });
        const QImage view(image.pixels.data(),image.width,image.height,image.width*3,QImage::Format_BGR888);
        preview_->showImage(view.copy(),keepView,target);
        size_->setText(QString("%1 × %2 px").arg(image.width).arg(image.height));
    } catch (const std::exception &e) {
        preview_->showImage({});
        size_->clear();
        description_->setText(changed ? QString("原图内容已改变，已隐藏当前文件") :
                              "图片无法显示，请检查 "+textPath((original ? input : marked).filename()));
        description_->setToolTip(description_->text()+"    "+QString::fromUtf8(e.what()));
    }
    enlarge_->setEnabled(!preview_->image().isNull());
    if (dialog_ && dialog_->isVisible()) syncDialog(keepView);
}

void StationWindow::setStationState(const QString &text,Tone tone)
{
    QString style;
    switch (tone) {
    case Tone::Ready: style="color:#087554;background:#e6f6ee;"; break;
    case Tone::Busy: style="color:#212121;background:#ededed;"; break;
    case Tone::Warning: style="color:#955307;background:#fff4dd;"; break;
    case Tone::Error: style="color:#bc3446;background:#fdedef;"; break;
    }
    state_->setText("●  "+text);
    state_->setStyleSheet(style+"font-size:13px;font-weight:600;border-radius:15px;padding:6px 13px;");
}

void StationWindow::showError(const QString &text)
{
    setStationState("运行异常",Tone::Error);
    footer_->setText(text);
    footer_->setToolTip(text);
}

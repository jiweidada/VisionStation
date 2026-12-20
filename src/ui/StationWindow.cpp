#include "StationWindow.h"
#include "ManualDialog.h"
#include "PlcProtocol.h"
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

QLabel *label(const QString &text, const QString &style = {})
{
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    if (!style.isEmpty())
        l->setStyleSheet(style);
    return l;
}

QPushButton *button(const QString &text, const QString &id = {})
{
    auto *b = new QPushButton(text);
    b->setObjectName(id);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QFrame *panel()
{
    auto *frame = new QFrame;
    frame->setObjectName("panel");
    return frame;
}

QString slotList(const std::vector<int> &ids)
{
    QStringList values;
    for (const auto id : ids)
        values << QString::number(id);
    return values.join("、");
}

QIcon logo()
{
    QPixmap icon(72,72);
    icon.fill(Qt::transparent);
    QPainter p(&icon);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#34d3bb"));
    p.drawRoundedRect(1,1,70,70,18,18);
    p.translate(36,36);
    p.setPen(QPen(QColor("#102535"),5,Qt::SolidLine,Qt::RoundCap));
    for(int i=0;i<4;++i) {
        p.drawLine(-19,-8,-19,-19);
        p.drawLine(-19,-19,-8,-19);
        p.rotate(90);
    }
    p.setBrush(QColor("#102535"));
    p.drawEllipse(QPoint(0,0),7,7);
    return QIcon(icon);
}
}

// 只在界面层把标准 C++ 像素缓冲区转换成 QImage。
class Preview : public QWidget {
    QImage image_;
public:
    Preview() { setMinimumSize(300,200); setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding); }
    void showImage(const QImage &image) { image_ = image; update(); }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor("#142132"));
        painter.setPen(QColor("#26364a"));
        for(int x=8;x<width();x+=16)
            for(int y=8;y<height();y+=16)
                painter.drawPoint(x,y);
        if (image_.isNull()) {
            painter.setPen(QColor("#afbdce"));
            painter.drawText(rect(),Qt::AlignCenter,"暂无图像");
            return;
        }
        const QSize fit = image_.size().scaled(size()-QSize(40,36), Qt::KeepAspectRatio);
        QRect box(QPoint(),fit);
        box.moveCenter(rect().center());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(box,image_);
        painter.setPen(QPen(QColor("#4cdac5"),2));
        for (int dx : {-1,1}) for (int dy : {-1,1}) {
            QPoint corner(dx<0 ? box.left()-5 : box.right()+5,dy<0 ? box.top()-5 : box.bottom()+5);
            painter.drawLine(corner,corner-QPoint(dx*14,0));
            painter.drawLine(corner,corner-QPoint(0,dy*14));
        }
    }
};

StationWindow::StationWindow(QString outputRoot, QWidget *parent)
    : QWidget(parent), outputRoot_(std::move(outputRoot))
{
    setWindowTitle("VisionStation   |   载盘缺件检测");
    setWindowIcon(logo());
    setMinimumSize(1020,650);
    const auto available = screen()->availableGeometry().size();
    resize(std::min(1280,available.width()-40), std::min(844,available.height()-65));
    setStyleSheet(R"(
        QWidget {color:#182d42;font:14px "Microsoft YaHei UI";}
        QWidget#station {background:#eef2f6;}
        QFrame#header {background:#102034;}
        QFrame#panel {background:white;border:1px solid #dbe3eb;border-radius:10px;}
        QLineEdit,QComboBox,QPushButton {background:white;border:1px solid #cfdae5;
            border-radius:6px;padding:0 12px;min-height:36px;}
        QLineEdit:focus,QComboBox:focus,QPushButton:hover {border-color:#138a86;background:#f1fcfa;}
        QPushButton:pressed {background:#d6f4ef;}
        QPushButton:disabled,QLineEdit:disabled,QComboBox:disabled {background:#f1f4f8;color:#8292a3;}
        QPushButton#primary {background:#007e76;border:0;color:white;font-weight:600;padding:0 23px;min-height:40px;}
        QPushButton#primary:hover {background:#006b65;}
        QPushButton#toggle {min-height:28px;font-size:13px;padding:0 11px;}
        QPushButton#toggle:checked {color:#006f67;background:#def6f1;border-color:#9bdbd1;}
        QProgressBar {border:0;background:#e4edf3;border-radius:4px;max-height:8px;min-height:8px;}
        QProgressBar::chunk {background:#07968a;border-radius:4px;}
        QTableWidget {border:none;background:white;alternate-background-color:#f7f9fc;outline:0;}
        QTableWidget::item {padding:0 5px;border:0;}
        QTableWidget::item:selected {background:#dcf5f1;color:#075951;}
        QHeaderView::section {background:#edf2f7;color:#526477;border:none;padding:8px 4px;font-size:13px;}
        QScrollBar:vertical {width:9px;background:#f2f5f8;}
        QScrollBar::handle:vertical {background:#b6c5d5;min-height:28px;border-radius:4px;}
        QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
    )");
    setObjectName("station");
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    auto *header = new QFrame;
    header->setObjectName("header");
    auto *head = new QHBoxLayout(header);
    head->setContentsMargins(24,14,24,14);
    head->setSpacing(13);
    auto *brand = label("");
    brand->setPixmap(windowIcon().pixmap(34,34));
    head->addWidget(brand);
    head->addWidget(label("VisionStation","font: bold 21px 'Segoe UI';color:white;"));
    head->addWidget(label("  /   载盘缺件检测","font-size:16px;color:#c9d7e8;"));
    head->addStretch();
    source_ = new QComboBox;
    source_->setObjectName("source");
    source_->addItems({"离线批量检测","Webots 联机分拣"});
    head->addWidget(source_);
    count_ = new QSpinBox;
    count_->setRange(1, plc::MaxTrays);
    count_->setValue(3);
    count_->setSuffix(" 盘");
    count_->setToolTip("本批盘数不能超过输送带余料。每盘检测完成后按判定分拣。");
    count_->setStyleSheet("QSpinBox{background:white;border-radius:5px;padding:6px;min-width:82px;}");
    count_->hide();
    head->addWidget(count_);
    debug_ = button("设备调试","manualDebug");
    debug_->hide();
    head->addWidget(debug_);
    connect(debug_, &QPushButton::clicked, this, [this]{
        ManualDialog dialog(this);
        dialog.exec();
    });
    state_ = label("●  就绪","background:#143e47;color:#75ead2;border-radius:13px;padding:5px 13px;");
    head->addWidget(state_);
    root->addWidget(header);

    auto *body = new QVBoxLayout;
    body->setContentsMargins(20,16,20,12);
    body->setSpacing(14);
    root->addLayout(body,1);
    auto *toolbar = panel();
    auto *tools = new QHBoxLayout(toolbar);
    tools->setContentsMargins(16,14,16,14);
    tools->setSpacing(10);
    folder_ = new QLineEdit;
    folder_->setReadOnly(true);
    folder_->setMinimumWidth(145);
    browse_ = button("浏览…");
    recipe_ = new QComboBox;
    recipe_->setMinimumWidth(190);
    recipe_->setMaximumWidth(240);
    recipe_->addItem("四工位载盘 · 标准", QCoreApplication::applicationDirPath()+"/tray_001.png");
    recipe_->addItem("四工位 · 气缸载台", QCoreApplication::applicationDirPath()+"/webots_full.png");
    recipe_->addItem("选择满盘参考图…");
    recipe_->setToolTip("用满盘图标定四个标准槽位，每批只标定一次");
    start_ = button("▶   启动检测","primary");
    start_->setMinimumWidth(128);
    auto *folderLabel = label("图片目录");
    tools->addWidget(folderLabel);
    tools->addWidget(folder_,1);
    tools->addWidget(browse_);
    tools->addSpacing(8);
    tools->addWidget(label("检测配方"));
    tools->addWidget(recipe_);
    tools->addSpacing(8);
    tools->addWidget(start_);
    body->addWidget(toolbar);

    auto *work = new QHBoxLayout;
    work->setSpacing(14);
    body->addLayout(work,1);
    auto *left = panel();
    work->addWidget(left,3);
    auto *view = new QVBoxLayout(left);
    view->setContentsMargins(1,1,1,1);
    view->setSpacing(0);
    auto *viewHead = new QHBoxLayout;
    viewHead->setContentsMargins(16,11,16,11);
    filename_ = label("图像预览","font-size:16px;font-weight:600;");
    filename_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    viewHead->addWidget(filename_,1);
    original_ = button("原图","toggle");
    marked_ = button("标注图","toggle");
    auto *switcher = new QButtonGroup(this);
    for (auto *b : {original_,marked_}) {
        b->setCheckable(true);
        switcher->addButton(b);
        viewHead->addWidget(b);
    }
    view->addLayout(viewHead);
    preview_ = new Preview;
    view->addWidget(preview_,1);
    auto *info = new QHBoxLayout;
    info->setContentsMargins(16,11,16,9);
    description_ = label("等待检测");
    description_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    info->addWidget(description_,1);
    size_ = label("","color:#63758c;font:13px 'Consolas';");
    info->addWidget(size_);
    view->addLayout(info);
    auto *states = new QHBoxLayout;
    states->setContentsMargins(14,0,14,13);
    for (auto &s : steps_) {
        s = label("");
        s->setAlignment(Qt::AlignCenter);
        states->addWidget(s,1);
    }
    view->addLayout(states);

    auto *right = panel();
    right->setMinimumWidth(405);
    work->addWidget(right,2);
    auto *side = new QVBoxLayout(right);
    side->setContentsMargins(15,15,15,12);
    side->setSpacing(12);
    auto *top = new QHBoxLayout;
    top->addWidget(label("批次进度","font-weight:600;font-size:16px;"));
    progressText_ = label("","font: bold 15px 'Segoe UI';color:#147c75;");
    top->addStretch();
    top->addWidget(progressText_);
    side->addLayout(top);
    bar_ = new QProgressBar;
    bar_->setTextVisible(false);
    side->addWidget(bar_);
    auto *numbers = new QHBoxLayout;
    numbers->setSpacing(6);
    const QStringList names{"总数","合格 OK","缺件 NG","异常"};
    const QStringList colors{"#264560","#00826d","#c6463b","#9c6200"};
    const QStringList bgs{"#eef3fa","#e6f7f1","#fff0ed","#fff6e3"};
    for(int i=0;i<4;++i) {
        auto *card = new QFrame;
        card->setStyleSheet("QFrame{background:"+bgs[i]+";border-radius:6px;color:"+colors[i]+";}");
        auto *metric = new QVBoxLayout(card);
        metric->setContentsMargins(6,8,6,8);
        metric->setSpacing(1);
        metrics_[i] = label("0","font: bold 24px 'Segoe UI';");
        metric->addWidget(metrics_[i],0,Qt::AlignCenter);
        metric->addWidget(label(names[i],"font-size:12px;"),0,Qt::AlignCenter);
        numbers->addWidget(card,1);
    }
    side->addLayout(numbers);
    side->addWidget(label("检测明细","font-size:15px;font-weight:600;padding-top:3px;"));
    table_ = new QTableWidget(0,3);
    table_->setHorizontalHeaderLabels({"图片名称","判定","缺件槽位"});
    table_->setShowGrid(false);
    table_->setAlternatingRowColors(true);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(32);
    table_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    table_->setColumnWidth(1,78);
    table_->setColumnWidth(2,119);
    table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    side->addWidget(table_,1);

    auto *bottom = new QHBoxLayout;
    footer_ = label("","color:#50667b;font-size:13px;");
    footer_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(footer_,1);
    open_ = button("打开结果目录");
    bottom->addWidget(open_);
    body->addLayout(bottom);

    connect(source_, &QComboBox::currentIndexChanged, this, [this,folderLabel](int index){
        const bool online = index == 1;
        count_->setVisible(online);
        debug_->setVisible(online);
        browse_->setVisible(!online);
        folderLabel->setText(online ? "采集目录" : "图片目录");
        recipe_->setCurrentIndex(index);
        if (online) offlineFolder_=folder_->text();
        setFolder(online ? plc::captureRoot() : offlineFolder_);
    });
    connect(&plc_, &PlcClient::progress, this, [this](int,int,const QString &status){
        // 拍照数、已检测数和已放盘数是不同的进度，进度条只统计检测结果。
        footer_->setText(status);
    });
    connect(&plc_, &PlcClient::imageReady, this, [this](int sequence){
        if (worker_) worker_->imageReady(sequence);
    });
    connect(&plc_, &PlcClient::sorted, this, [this](int stored){
        stored_ = stored;
        finishRun();
    });
    connect(&plc_, &PlcClient::failed, this, [this](const QString &error){
        runError_ = error;
        if (worker_) worker_->endInput();
        finishRun();
    });
    connect(&plc_, &PlcClient::stopped, this, [this]{
        stopped_ = true;
        if (worker_) worker_->endInput();
        finishRun();
    });
    connect(browse_, &QPushButton::clicked, this, [this]{
        auto path = QFileDialog::getExistingDirectory(this,"选择待检图片目录",folder_->text());
        if (!path.isEmpty()) setFolder(path);
    });
    connect(recipe_, &QComboBox::activated, this, [this](int i){
        if (!recipe_->itemData(i).isValid()) chooseReference();
        clearBatch();
    });
    connect(start_, &QPushButton::clicked, this, [this]{
        if (!running()) { start(); return; }
        if (plc_.busy()) plc_.stop();
        else if (worker_) { worker_->requestInterruption(); worker_->endInput(); }
        start_->setText("停止中…");
        start_->setEnabled(false);
    });
    connect(original_, &QPushButton::clicked, this, [this]{ display(true); });
    connect(marked_, &QPushButton::clicked, this, [this]{ display(false); });
    connect(open_, &QPushButton::clicked, this, [this]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(resultDir_));
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row){
        if (!running() && row >= 0 && row < int(tasks_.size()))
            display(original_->isChecked());
    });
    setFolder(QString::fromUtf8(SAMPLE_DIR));
}

StationWindow::~StationWindow()
{
    // 退出时让后台完成当前图片及明细落盘，避免在线程运行时销毁窗口。
    if (worker_) {
        worker_->requestInterruption();
        worker_->endInput();
        worker_->wait();
    }
}

void StationWindow::setFolder(const QString &path)
{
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
    tasks_.clear();
    stopped_ = false;
    runError_.clear();
    stored_ = 0;
    table_->setRowCount(0);
    resultDir_.clear();
    open_->setEnabled(false);
    total_ = ok_ = ng_ = failed_ = saveErrors_ = 0;
    original_->setChecked(true);
    original_->setEnabled(false);
    marked_->setEnabled(false);
    preview_->showImage({});
    size_->clear();
    filename_->setText("图像预览");
    state_->setText("●  就绪");
    showTask({});
    updateProgress();
    footer_->setText("按文件名顺序检测，单张失败后自动继续。");
    footer_->setToolTip({});
    start_->setEnabled(true);
    if (source_->currentIndex()==1) {
        footer_->setText("逐盘拍照检测，OK 放回传送带，NG 搬到暂存台。余料用完后重置 Webots 仿真。");
        return;
    }
    if (!previewFirst) return;
    try {
        const auto files = vision::listImages(filePath(folder_->text()));
        if (files.empty()) { showError("目录里没有可检测的图片"); return; }
        total_ = int(files.size());
        updateProgress();
        // 开始前只显示第一张原图。预览不可读时仍允许启动，由后台登记坏图。
        filename_->setText(textPath(files.front().filename()));
        const auto image = vision::readImage(files.front());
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
    debug_->setEnabled(!busy);
    source_->setEnabled(!busy);
    count_->setEnabled(!busy);
    folder_->setEnabled(!busy);
    browse_->setEnabled(!busy);
    recipe_->setEnabled(!busy);
    table_->setEnabled(!busy);
    start_->setText(busy ? "■   停止检测" : "▶   启动检测");
    start_->setEnabled(true);
    start_->setStyleSheet(busy ? "QPushButton#primary {background:#b6443c;}" : "");
    open_->setEnabled(!busy && !resultDir_.isEmpty());
}

void StationWindow::start()
{
    // 启动一次只创建一个后台任务。运行中重复点击由按钮逻辑转为停止请求。
    if (running()) return;
    if (source_->currentIndex()==1) {
        const auto folder = plc_.prepare(count_->value());
        folder_->setText(QDir::toNativeSeparators(folder));
        folder_->setToolTip(folder_->text());
    }
    runDetection();
}

void StationWindow::runDetection()
{
    clearBatch(false);
    setBusy(true);
    const bool online = source_->currentIndex() == 1;
    state_->setText(online ? "●  联机分拣" : "●  检测中");
    footer_->setText("正在加载清单并标定参考槽位…");
    vision::BatchRequest request{filePath(folder_->text()),filePath(recipe_->currentData().toString()),
                                 filePath(outputRoot_)};
    if (online) request.expected = static_cast<std::size_t>(count_->value());
    worker_ = new BatchWorker(std::move(request),this);
    // 工作线程只发信号。所有控件和表格均由主线程更新。
    connect(worker_,&BatchWorker::batchStarted,this,[this,online](int count){
        total_=count;
        updateProgress();
        if (online) {
            if (worker_->isInterruptionRequested()) return;
            footer_->setText("连接 Webots 并检查余料…");
            plc_.start();
        } else {
            footer_->setText("正在逐张检测，停止后会保留已完成的结果。");
        }
    });
    // 读图、检测、保存都会触发此信号。这里仅刷新三个步骤的显示。
    connect(worker_,&BatchWorker::stepChanged,this,[this](const vision::TaskRecord &task){
        showTask(task);
    });
    connect(worker_,&BatchWorker::previewReady,this,[this](const QString &name,const QImage &image){
        filename_->setText(name);
        preview_->showImage(image);
        size_->setText(QString("%1 × %2 px").arg(image.width()).arg(image.height()));
        marked_->setChecked(true);
    });
    // 一张图结束后再记入汇总。即使图像读取失败，也应在表格里占一行。
    connect(worker_,&BatchWorker::taskDone,this,[this,online](const vision::TaskRecord &task){
        addRow(task);
        if (!online) return;
        using plc::Command;
        const auto code = task.verdict == Verdict::Ok ? Command::Ok :
                          task.verdict == Verdict::Ng ? Command::Ng : Command::Error;
        plc_.submit(int(tasks_.size()),code);
    });
    connect(worker_,&BatchWorker::batchDone,this,[this](const QString &dir,bool stopped){
        resultDir_=dir;
        stopped_ = stopped_ || stopped;
    });
    connect(worker_,&BatchWorker::batchFailed,this,[this](const QString &error){
        runError_ = error;
        if (plc_.busy()) plc_.stop();
    });
    connect(worker_,&QThread::finished,this,[this]{
        worker_->deleteLater();
        worker_=nullptr;
        finishRun();
    });
    worker_->start();
}

void StationWindow::finishRun()
{
    // 最后一张结果通常先于机械臂到位。等两个环节都结束才解锁启动按钮。
    if (running()) return;
    setBusy(false);
    if (!runError_.isEmpty()) {
        showError(runError_);
    } else {
        const bool online = source_->currentIndex()==1;
        state_->setText(stopped_ ? "●  已停止" : online ? "●  分拣完成" : "●  检测完成");
        auto summary = QString("批次 %1    ·    已处理 %2 / %3 张    ·    存图失败 %4 张")
                           .arg(QFileInfo(resultDir_).fileName()).arg(tasks_.size()).arg(total_).arg(saveErrors_);
        if (online && !stopped_)
            summary += QString("    ·    本批回线 %1 盘，暂存 %2 盘    ·    NG 台共 %3 盘").arg(ok_).arg(ng_).arg(stored_);
        footer_->setText(summary);
        footer_->setToolTip(resultDir_);
    }
    if (!tasks_.empty()) {
        int row=0;
        for (int i=0;i<int(tasks_.size());++i)
            if (!tasks_[i].error.empty()) { row=i; break; }
        selectRow(row);
    }
}

void StationWindow::updateProgress()
{
    const int count = int(tasks_.size());
    bar_->setRange(0,std::max(1,total_));
    bar_->setValue(count);
    progressText_->setText(QString("%1 / %2    %3%").arg(count).arg(total_).arg(total_ ? 100*count/total_ : 0));
    const int values[] = {total_,ok_,ng_,failed_};
    for(int i=0;i<4;++i) metrics_[i]->setNum(values[i]);
}

void StationWindow::showTask(const vision::TaskRecord &task)
{
    // 同一个函数用于运行时刷新和结束后回看。状态由管理器给出，界面只负责翻译成文字和颜色。
    const QStringList names{"读图","检测","保存"};
    const StepState values[]{task.read,task.inspect,task.save};
    for (int i=0;i<3;++i) {
        QString text, style;
        switch (values[i]) {
        case StepState::Succeeded: text="成功";style="color:#006e5d;background:#e1f6ef;";break;
        case StepState::Failed: text="失败";style="color:#bc3329;background:#ffede8;";break;
        case StepState::Running: text="进行中";style="color:#165aae;background:#e7f0ff;";break;
        case StepState::Skipped: text="跳过";break;
        case StepState::Pending: text="等待";break;
        }
        if (style.isEmpty()) style="color:#60748b;background:#eef3f8;";
        steps_[i]->setStyleSheet(style+"border-radius:5px;padding:7px;font-size:13px;");
        steps_[i]->setText(names[i]+"  ·  "+text);
    }
    QString detail = "等待检测";
    if (task.verdict==Verdict::Error)
        detail = task.read==StepState::Failed ? "图片读取失败" : "检测失败";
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
    // 表格行号和 tasks_ 下标一一对应。只保存任务记录，回看时再从磁盘取图。
    tasks_.push_back(task);
    const int row = table_->rowCount();
    table_->insertRow(row);
    QString verdict, color;
    if (task.verdict==Verdict::Ok) { ++ok_; verdict="OK"; color="#007962"; }
    else if (task.verdict==Verdict::Ng) { ++ng_; verdict="NG"; color="#c63831"; }
    else {
        ++failed_; verdict="异常"; color="#ac6200";
        preview_->showImage({});
        filename_->setText(textPath(task.input.filename()));
        size_->clear();
    }
    // ! 表示未能保存标注图。检测结论仍保留，避免把有效的 NG 误算成检测异常。
    if (task.save==StepState::Failed) { ++saveErrors_; verdict+="  !"; }
    const QStringList cells{textPath(task.input.filename()),verdict,
                            task.missing.empty() ? "—" : slotList(task.missing)};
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
    updateProgress();
}

void StationWindow::selectRow(int row)
{
    if (running() || row<0 || row>=int(tasks_.size())) return;
    const QSignalBlocker block(table_);
    table_->selectRow(row);
    display(false);
}

void StationWindow::display(bool original)
{
    // 点选历史行时恢复当时的状态和图片，不重新执行检测，也不改变计数。
    const auto row = table_->currentRow();
    if (row<0 || row>=int(tasks_.size())) return;
    const auto &task=tasks_[row];
    showTask(task);
    filename_->setText(textPath(task.input.filename()));
    original_->setEnabled(true);
    marked_->setEnabled(!task.marked.empty());
    // 没有标注文件时只能回看原图，不能继续显示上一张的检测画面。
    original = original || task.marked.empty();
    (original ? original_ : marked_)->setChecked(true);
    try {
        const auto image = vision::readImage(original ? task.input : task.marked);
        const QImage view(image.pixels.data(),image.width,image.height,image.width*3,QImage::Format_BGR888);
        preview_->showImage(view.copy());
        size_->setText(QString("%1 × %2 px").arg(image.width).arg(image.height));
    } catch (const std::exception &e) {
        preview_->showImage({});
        size_->clear();
        description_->setText("图片无法显示，请检查文件");
        description_->setToolTip(QString::fromUtf8(e.what()));
    }
}

void StationWindow::showError(const QString &text)
{
    state_->setText("●  运行异常");
    footer_->setText(text);
    footer_->setToolTip(text);
}

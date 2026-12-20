#include "StationWindow.h"
#include "ManualDialog.h"
#include "TrayMap.h"
#include "ImageViewer.h"
#include "ProductDialog.h"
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

StationWindow::StationWindow(QString outputRoot, QWidget *parent)
    : QWidget(parent), outputRoot_(std::move(outputRoot))
{
    setWindowTitle("VisionStation   |   工业视觉检测与分拣");
    setWindowIcon(logo());
    setMinimumSize(1020,650);
    const auto available = screen()->availableGeometry().size();
    resize(std::min(1370,available.width()-40), std::min(874,available.height()-65));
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
    head->addWidget(label("  /   视觉检测与分拣","font-size:16px;color:#c9d7e8;"));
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
        ManualDialog dialog(this,product());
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
    recipe_->setObjectName("recipe");
    recipe_->setMinimumWidth(188);
    recipe_->setMaximumWidth(216);
    recipe_->addItem("四工位载盘 · 标准", QCoreApplication::applicationDirPath()+"/tray_001.png");
    recipe_->addItem("四工位 · 气缸载台", QCoreApplication::applicationDirPath()+"/webots_full.png");
    folders_[0]=QString::fromUtf8(SAMPLE_DIR);
    for (int code=1; code<=4; ++code) {
        const auto p=vision::Product(code);
        const auto &s=vision::spec(p);
        recipe_->addItem(QString("%1 · %2 件").arg(s.name).arg(s.capacity),QString::fromLatin1(s.key));
        recipe_->setItemData(recipe_->count()-1,code,Qt::UserRole+1);
        folders_[code]=QDir(QString::fromUtf8(ELECTRONIC_SAMPLES)).filePath(s.key);
        tolerances_[code]=vision::defaultsFor(p);
    }
    recipe_->addItem("四工位 · 选择参考图…");
    mode_=new QComboBox;
    mode_->setObjectName("inspectionMode");
    mode_->addItem("缺陷 + 量测",int(vision::InspectionMode::Both));
    mode_->addItem("缺陷检测",int(vision::InspectionMode::Defect));
    mode_->addItem("尺寸量测",int(vision::InspectionMode::Measure));
    mode_->setMinimumWidth(132);
    limits_=button("公差","limits");
    limits_->setToolTip("编辑当前产品的仿真公差，单位 mm");
    start_ = button("▶   启动检测","primary");
    start_->setMinimumWidth(128);
    auto *folderLabel = label("图片目录");
    tools->addWidget(folderLabel);
    tools->addWidget(folder_,1);
    tools->addWidget(browse_);
    tools->addSpacing(8);
    tools->addWidget(label("检测配方"));
    tools->addWidget(recipe_);
    tools->addWidget(mode_);
    tools->addWidget(limits_);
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
    viewHead->setSpacing(5);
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
    enlarge_=button("查看大图","enlarge");
    enlarge_->setStyleSheet("QPushButton{min-height:28px;font-size:13px;padding:0 10px;}");
    viewHead->addWidget(enlarge_);
    view->addLayout(viewHead);
    auto *images=new QHBoxLayout;
    images->setSpacing(0);
    map_=new TrayMap;
    images->addWidget(map_,2);
    preview_=new ImageViewer;
    preview_->setObjectName("embeddedViewer");
    images->addWidget(preview_,3);
    view->addLayout(images,1);
    auto *info = new QHBoxLayout;
    info->setContentsMargins(16,11,16,9);
    info->setSpacing(12);
    description_ = label("等待检测");
    description_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    info->addWidget(description_,1);
    size_ = label("","color:#63758c;font:13px 'Consolas';");
    info->addWidget(size_);
    view->addLayout(info);
    reading_=label("", "color:#264560;background:#f1f6fa;border-radius:5px;padding:6px 9px;font-size:13px;");
    reading_->setObjectName("reading");
    reading_->setTextFormat(Qt::RichText);
    reading_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto *readings = new QHBoxLayout;
    readings->setContentsMargins(14,0,14,6);
    readings->addWidget(reading_);
    view->addLayout(readings);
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
    side->setSpacing(9);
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
    const QStringList names{"总盘数","合格 OK","不合格 NG","异常"};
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
    buildTrayTree(side);
    table_ = new QTableWidget(0,3);
    table_->setObjectName("trays");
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
    // 小屏优先给缩略图和检测图留空间，不通过隐藏槽位、缩小文字来压缩界面。
    connect(this,&StationWindow::compactChanged,this,[=](bool compact){
        const int pad=compact ? 6 : 14;
        head->setContentsMargins(24,pad,24,pad);
        body->setContentsMargins(20,compact ? 8 : 16,20,compact ? 6 : 12);
        body->setSpacing(compact ? 8 : 14);
        tools->setContentsMargins(16,pad,16,pad);
        viewHead->setContentsMargins(16,compact ? 6 : 11,16,compact ? 6 : 11);
        info->setContentsMargins(16,compact ? 5 : 11,16,compact ? 5 : 9);
        states->setContentsMargins(14,0,14,compact ? 6 : 13);
        side->setSpacing(compact ? 6 : 9);
    });

    connect(source_, &QComboBox::currentIndexChanged, this, [this,folderLabel](int index){
        const bool online = index == 1;
        count_->setVisible(online);
        debug_->setVisible(online);
        browse_->setVisible(!online);
        folderLabel->setText(online ? "采集目录" : "图片目录");
        if (!electronics()) {
            const QSignalBlocker block(recipe_);
            recipe_->setCurrentIndex(index);
        }
        switchRecipe();
    });
    connect(&plc_, &PlcClient::progress, this, [this](int,int,const QString &status){
        // 拍照数、已检测数和已放盘数是不同的进度，进度条只统计检测结果。
        footer_->setText(status);
    });
    connect(&plc_, &PlcClient::imageReady, this, [this](int sequence){
        if (worker_) worker_->imageReady(sequence);
    });
    connect(&plc_,&PlcClient::placed,this,[this](quint32 batch,int sequence,int carrier,int ngSlot) {
        // 用批内盘序号定位父节点。展开多少个子项都不能改变分拣回执的归属。
        auto *tray=tree_->topLevelItem(sequence-1);
        if (!tray || tray->data(0,Qt::UserRole).isValid()) return;
        placements_.push_back({batch,sequence,carrier,ngSlot});
        tray->setData(0,Qt::UserRole,carrier);
        tray->setText(3,ngSlot ? QString("NG %1").arg(ngSlot,2,10,QChar('0')) : "已回线");
        tray->setForeground(3,QColor(ngSlot ? "#bd482f" : "#007962"));
        tray->setText(0,QString("%1  ·  %2").arg(QChar('A'+carrier-1)).arg(tray->text(0)));
        tray->setToolTip(3,"PLC 已确认进给完成及暂存台占位状态");
        if (reviewRow_==sequence-1) {
            filename_->setText(QString("%1 盘   /   %2").arg(QChar('A'+carrier-1)).arg(filename_->text()));
            if (dialog_ && dialog_->isVisible()) syncDialog(true);
        }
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
    });
    connect(recipe_,&QComboBox::currentIndexChanged,this,[this](int i){
        if (recipe_->itemData(i).isValid()) switchRecipe();
    });
    connect(mode_,&QComboBox::currentIndexChanged,this,[this]{ switchRecipe(); });
    connect(limits_,&QPushButton::clicked,this,[this]{ editLimits(); });
    connect(start_, &QPushButton::clicked, this, [this]{
        if (!running()) { start(); return; }
        if (plc_.busy()) plc_.stop();
        else if (worker_) { worker_->requestInterruption(); worker_->endInput(); }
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
        QDesktopServices::openUrl(QUrl::fromLocalFile(resultDir_));
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row){
        if (!running() && !electronics() && row>=0 && row<int(tasks_.size()))
            display(original_->isChecked());
    });
    switchRecipe();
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
    tasks_.clear();
    placements_.clear();
    stopped_ = false;
    runError_.clear();
    stored_ = 0;
    table_->setRowCount(0);
    tree_->clear();
    expand_->setEnabled(false);
    expand_->setText("全部收起");
    map_->clearBatch();
    map_->hide();
    enlarge_->setEnabled(false);
    reading_->hide();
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
    if (electronics())
        footer_->setText(QString("每盘 %1 张    ·    %2    ·    选中载盘后可逐槽回看")
                         .arg(vision::spec(product()).capacity).arg(mode_->toolTip()));
    footer_->setToolTip({});
    start_->setEnabled(true);
    if (source_->currentIndex()==1) {
        footer_->setText("逐盘拍照检测，OK 放回传送带，NG 搬到暂存台。余料用完后重置 Webots 仿真。");
        if (electronics())
            footer_->setText(QString("Webots  127.0.0.1:%1    ·    每盘拍齐 %2 张后检测    ·    OK 回线，NG 暂存")
                .arg(plc::port(product())).arg(vision::spec(product()).capacity));
        return;
    }
    if (!previewFirst) return;
    try {
        const auto files = electronics() ? vision::listTrays(filePath(folder_->text())) :
                                          vision::listImages(filePath(folder_->text()));
        if (files.empty()) { showError("目录里没有可检测的图片"); return; }
        total_ = int(files.size());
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
    debug_->setEnabled(!busy);
    source_->setEnabled(!busy);
    count_->setEnabled(!busy);
    folder_->setEnabled(!busy);
    browse_->setEnabled(!busy);
    recipe_->setEnabled(!busy);
    mode_->setEnabled(!busy);
    limits_->setEnabled(!busy);
    follow_->setVisible(busy && electronics());
    if (busy) follow_->setChecked(true);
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
        const auto folder = plc_.prepare(count_->value(),product());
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
    footer_->setText(electronics() ? "正在核对载盘清单和相机配方…" : "正在加载清单并标定参考槽位…");
    vision::BatchRequest request{filePath(folder_->text()),filePath(recipe_->currentData().toString()),
                                 filePath(outputRoot_)};
    request.recipe=selectedRecipe();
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
            footer_->setText("正在逐盘检测，停止后会保留已完成的结果。");
        }
    });
    // 读图、检测、保存都会触发此信号。这里仅刷新三个步骤的显示。
    connect(worker_,&BatchWorker::stepChanged,this,[this](const vision::TaskRecord &task){
        // 有已完成的载盘时，保留该盘测量表和图片，避免与下一盘的中间状态混在一起。
        if (!electronics() || !activeTray()) showTask(task);
    });
    connect(worker_,&BatchWorker::previewReady,this,[this](const QString &name,const QImage &image){
        if (electronics() && activeTray()) return;
        filename_->setText(name);
        preview_->showImage(image);
        size_->setText(QString("%1 × %2 px").arg(image.width()).arg(image.height()));
        marked_->setChecked(true);
    });
    // 每盘只回写一次。全部槽位都通过才能回线，图像异常回写 Error 保持夹紧。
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
    // 最后一盘的检测结论通常先于放盘完成。等两个环节都结束才解锁启动按钮。
    if (running()) return;
    setBusy(false);
    if (!resultDir_.isEmpty() && !placements_.empty()) {
        try { vision::writePlacements(filePath(resultDir_),placements_); }
        catch (const std::exception &e) { runError_+="  "+QString::fromUtf8(e.what()); }
    }
    if (!runError_.isEmpty()) {
        showError(runError_);
    } else {
        const bool online = source_->currentIndex()==1;
        state_->setText(stopped_ ? "●  已停止" : online ? "●  分拣完成" : "●  检测完成");
        auto summary = QString("批次 %1    ·    已处理 %2 / %3 盘    ·    存图失败 %4 盘")
                           .arg(QFileInfo(resultDir_).fileName()).arg(tasks_.size()).arg(total_).arg(saveErrors_);
        if (online && !stopped_)
            summary += QString("    ·    本批回线 %1 盘，暂存 %2 盘    ·    NG 台共 %3 盘").arg(ok_).arg(ng_).arg(stored_);
        footer_->setText(summary);
        footer_->setToolTip(resultDir_);
    }
    if (!tasks_.empty() && (!electronics() || follow_->isChecked() || reviewRow_<0)) {
        // 运行结束优先定位异常和首盘 NG。主动回看的槽位保持不变。
        int row=0;
        bool foundNg=false;
        for (int i=0;i<int(tasks_.size());++i) {
            if (!tasks_[i].error.empty()) { row=i; break; }
            if (electronics() && !foundNg && tasks_[i].verdict==Verdict::Ng) {
                row=i;
                foundNg=true;
            }
        }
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
    // 每盘只计数一次。树中的子项是查看入口，不是新的检测任务。
    tasks_.push_back(task);
    QString verdict, color;
    if (task.verdict==Verdict::Ok) { ++ok_; verdict="OK"; color="#007962"; }
    else if (task.verdict==Verdict::Ng) { ++ng_; verdict="NG"; color="#c63831"; }
    else {
        ++failed_; verdict="异常"; color="#ac6200";
        if (!electronics()) {
            preview_->showImage({});
            filename_->setText(textPath(task.input.filename()));
            size_->clear();
        }
    }
    // ! 表示未能保存标注图。检测结论仍保留，避免把有效的 NG 误算成检测异常。
    if (task.save==StepState::Failed) { ++saveErrors_; verdict+="  !"; }
    updateProgress();
    if (electronics()) {
        appendTray(task,verdict,color);
        if (follow_->isChecked() || reviewRow_<0)
            reviewTray(int(tasks_.size())-1,-1,true);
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
    if (running() || row<0 || row>=int(tasks_.size())) return;
    if (electronics()) { reviewTray(row,-1,true); return; }
    const QSignalBlocker block(table_);
    table_->selectRow(row);
    display(false);
}

void StationWindow::display(bool original,bool keepView)
{
    // 回看只读取已保存的文件。图层切换与切换产品分开，前者保留缩放和拖动位置。
    const auto row=table_->currentRow();
    const auto *current=electronics() ? activeTray() :
                       row>=0 && row<int(tasks_.size()) ? &tasks_[row] : nullptr;
    if (!current) return;
    const auto &task=*current;
    showTask(task);
    fs::path input=task.input,marked=task.marked;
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
        description_->setStyleSheet(frame.verdict==Verdict::Ng ? "color:#b82f2d;font-weight:600;" :
                                    frame.verdict==Verdict::Ok ? "color:#007761;" : "");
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
    try {
        const auto image=vision::readImage(original ? input : marked);
        const QImage view(image.pixels.data(),image.width,image.height,image.width*3,QImage::Format_BGR888);
        preview_->showImage(view.copy(),keepView,target);
        size_->setText(QString("%1 × %2 px").arg(image.width).arg(image.height));
    } catch (const std::exception &e) {
        preview_->showImage({});
        size_->clear();
        description_->setText("图片无法显示，请检查 "+textPath((original ? input : marked).filename()));
        description_->setToolTip(description_->text()+"    "+QString::fromUtf8(e.what()));
    }
    enlarge_->setEnabled(!preview_->image().isNull());
    if (dialog_ && dialog_->isVisible()) syncDialog(keepView);
}

void StationWindow::showError(const QString &text)
{
    state_->setText("●  运行异常");
    footer_->setText(text);
    footer_->setToolTip(text);
}

#include "StationWindow.h"
#include "Theme.h"
#include "ImageViewer.h"
#include "TrayMap.h"
#include <QtWidgets>
#include <algorithm>

namespace {
// 小窗口保留盘符和末级目录，聚焦、选择或复制时仍使用完整的真实路径。
class FolderField final : public QLineEdit {
protected:
    void paintEvent(QPaintEvent *event) override
    {
        QStyleOptionFrame frame;
        initStyleOption(&frame);
        const auto area=style()->subElementRect(QStyle::SE_LineEditContents,&frame,this).adjusted(2,0,-2,0);
        if (hasFocus() || hasSelectedText() || fontMetrics().horizontalAdvance(text())<=area.width()) {
            QLineEdit::paintEvent(event);
            return;
        }
        QStylePainter painter(this);
        painter.drawPrimitive(QStyle::PE_PanelLineEdit,frame);
        painter.drawItemText(area,Qt::AlignVCenter|Qt::AlignLeft,frame.palette,isEnabled(),
                             fontMetrics().elidedText(text(),Qt::ElideMiddle,area.width()),QPalette::Text);
    }
};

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
    stationui::decorateAction(b);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QFrame *panel()
{
    auto *frame = new QFrame;
    frame->setObjectName("panel");
    return frame;
}

void showWhenEmpty(QAbstractItemView *view)
{
    auto *center=new QVBoxLayout(view->viewport());
    auto *message=new QWidget;
    message->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *stack=new QVBoxLayout(message);
    stack->setSpacing(7);
    stack->addWidget(stationui::symbol("scan-line","#909090",32),0,Qt::AlignCenter);
    stack->addWidget(label("等待检测结果","font-weight:600;color:#414141;"),0,Qt::AlignCenter);
    stack->addWidget(label("每完成一盘，这里会显示判定和槽位信息","font-size:13px;color:#696969;"),0,Qt::AlignCenter);
    center->addWidget(message,0,Qt::AlignCenter);
    auto *model=view->model();
    auto update=[message,model]{message->setVisible(!model->rowCount());};
    QObject::connect(model,&QAbstractItemModel::modelReset,message,update);
    QObject::connect(model,&QAbstractItemModel::rowsRemoved,message,update);
    QObject::connect(model,&QAbstractItemModel::rowsInserted,message,update);
    update();
}

QIcon logo()
{
    QPixmap icon(72,72);
    icon.fill(Qt::transparent);
    QPainter p(&icon);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#0d0d0d"));
    p.drawRoundedRect(1,1,70,70,20,20);
    stationui::icon("scan-eye","#ffffff").paint(&p,QRect(11,11,50,50));
    return QIcon(icon);
}
}

void StationWindow::buildLayout()
{
    setWindowTitle("VisionStation   |   工业视觉检测与分拣");
    setWindowIcon(logo());
    setMinimumSize(1020,650);
    const auto available = screen()->availableGeometry().size();
    resize(std::min(1370,available.width()-40), std::min(874,available.height()-65));
    setStyleSheet(stationui::controls()+R"(
        QWidget#station QLineEdit,QWidget#station QComboBox {min-height:36px;}
        QFrame#header QComboBox#source {border-radius:18px;background:#f3f3f3;border:0;padding-left:14px;}
        QFrame#header QComboBox#source:hover {background:#e9e9e9;}
        QFrame#header QPushButton {border-radius:17px;}
        QPushButton#primary {min-height:38px;border-radius:19px;padding:0 18px;font-size:15px;}
        QPushButton#toggle,QPushButton#enlarge {min-height:28px;font-size:13px;padding:0 10px;border-radius:8px;}
        QPushButton#toggle {border:1px solid transparent;}
        QPushButton#toggle:checked {border-color:#e5e5e5;background:#efefef;color:#0d0d0d;}
        QPushButton#toggle:disabled {background:white;color:#a0a0a0;}
        QFrame#footer {background:white;border-top:1px solid #e5e5e5;}
        QFrame#footer QPushButton {border:1px solid transparent;padding:0 10px;border-radius:8px;}
        QFrame#footer QPushButton:hover {background:#f3f3f3;}
    )");
    setObjectName("station");
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    root->addWidget(buildHeader());

    auto *body = new QVBoxLayout;
    body->setContentsMargins(20,16,20,12);
    body->setSpacing(14);
    root->addLayout(body,1);
    body->addWidget(buildToolbar());

    auto *work = new QHBoxLayout;
    work->setSpacing(14);
    body->addLayout(work,1);
    work->addWidget(buildPreview(), 3);
    work->addWidget(buildResults(), 2);

    auto *foot = new QFrame;
    foot->setObjectName("footer");
    auto *bottom = new QHBoxLayout(foot);
    bottom->setContentsMargins(21,7,14,7);
    bottom->setSpacing(7);
    bottom->addWidget(stationui::symbol("activity","#626262",17));
    footer_ = label("","color:#5D5D5D;font-size:13px;");
    footer_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(footer_,1);
    buildManagement(bottom);
    open_ = button("打开结果目录");
    stationui::decorate(open_,"folder-output",stationui::ink);
    bottom->addWidget(open_);
    root->addWidget(foot);
    // 小屏仅调整留白，保证槽位和量测信息完整显示。
    connect(this, &StationWindow::compactChanged, this, [body,bottom](bool compact) {
        bottom->setContentsMargins(19,compact ? 3 : 7,14,compact ? 3 : 7);
        body->setContentsMargins(20, compact ? 8 : 16, 20, compact ? 6 : 12);
        body->setSpacing(compact ? 8 : 14);
    });
}

QWidget *StationWindow::buildHeader()
{
    auto *header = new QFrame;
    header->setObjectName("header");
    auto *head = new QHBoxLayout(header);
    head->setContentsMargins(24,14,24,14);
    head->setSpacing(11);
    auto *brand = label("");
    brand->setPixmap(windowIcon().pixmap(34,34));
    head->addWidget(brand);
    head->addWidget(label("VisionStation","font: bold 22px 'Segoe UI';color:#0d0d0d;"));
    auto *subtitle = label("视觉检测与分拣","font-size:14px;color:#666;border-left:1px solid #dedede;padding-left:14px;");
    subtitle->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Preferred);
    head->addSpacing(4);
    head->addWidget(subtitle);
    head->addStretch();
    source_ = new QComboBox;
    source_->setObjectName("source");
    source_->addItem(stationui::icon("monitor"),"离线批量检测");
    source_->addItem(stationui::icon("camera"),"Webots 联机分拣");
    source_->setIconSize({17,17});
    head->addWidget(source_);
    count_ = new QSpinBox;
    count_->setRange(1, StationController::maxTrays());
    count_->setValue(3);
    count_->setSuffix(" 盘");
    count_->setToolTip("本批盘数不能超过输送带余料。每盘检测完成后按判定分拣。");
    count_->setMinimumWidth(76);
    count_->hide();
    head->addWidget(count_);
    debug_ = button("设备调试","manualDebug");
    debug_->hide();
    head->addWidget(debug_);
    recover_ = button("任务恢复", "recoverBatch");
    recover_->setStyleSheet("QPushButton{background:#ffedc4;color:#7e4010;border-radius:6px;"
                            "padding:6px 11px;font-weight:bold;}");
    recover_->hide();
    head->addWidget(recover_);
    state_ = label("");
    setStationState("就绪");
    head->addWidget(state_);
    connect(this, &StationWindow::compactChanged, this, [head](bool compact) {
        const int pad = compact ? 6 : 14;
        head->setContentsMargins(24, pad, 24, pad);
    });
    return header;
}

QWidget *StationWindow::buildToolbar()
{
    auto *toolbar = panel();
    auto *tools = new QHBoxLayout(toolbar);
    tools->setContentsMargins(16,14,16,14);
    tools->setSpacing(10);
    folder_ = new FolderField;
    folder_->setReadOnly(true);
    folder_->setMinimumWidth(108);
    browse_ = button("浏览");
    stationui::decorate(browse_,"folder-open",stationui::ink,16);
    recipe_ = new QComboBox;
    recipe_->setObjectName("recipe");
    // 路径框吸收剩余空间，给配方、模式和右侧操作保留独立宽度。
    recipe_->setFixedWidth(208);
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
    mode_->setFixedWidth(132);
    limits_=button("公差","limits");
    limits_->setToolTip("编辑当前产品的仿真公差，单位 mm");
    start_ = button("启动检测","primary");
    stationui::decorate(start_,"play","#FFFFFF",16);
    start_->setMinimumWidth(128);
    folderLabel_ = label("图片目录");
    tools->addWidget(folderLabel_);
    tools->addWidget(folder_,1);
    tools->addWidget(browse_);
    tools->addSpacing(8);
    tools->addWidget(label("检测配方"));
    tools->addWidget(recipe_,0);
    tools->addWidget(mode_);
    tools->addWidget(limits_);
    tools->addSpacing(8);
    tools->addWidget(start_);
    connect(this, &StationWindow::compactChanged, this, [tools](bool compact) {
        const int pad = compact ? 6 : 14;
        tools->setContentsMargins(16, pad, 16, pad);
    });
    return toolbar;
}

QWidget *StationWindow::buildPreview()
{
    auto *left = panel();
    auto *view = new QVBoxLayout(left);
    view->setContentsMargins(1,1,1,1);
    view->setSpacing(0);
    auto *viewHead = new QHBoxLayout;
    viewHead->setContentsMargins(16,11,16,11);
    viewHead->setSpacing(5);
    filename_ = label("图像预览","font-size:16px;font-weight:600;");
    filename_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    viewHead->addWidget(stationui::symbol("image",stationui::ink,18));
    viewHead->addSpacing(5);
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
    size_ = label("","color:#676767;font:13px 'Consolas';");
    info->addWidget(size_);
    view->addLayout(info);
    reading_=label("", "color:#303030;background:#f7f7f7;border-radius:9px;padding:6px 9px;font-size:13px;");
    reading_->setObjectName("reading");
    reading_->setTextFormat(Qt::RichText);
    reading_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto *readings = new QHBoxLayout;
    readings->setContentsMargins(14,0,14,6);
    readings->addWidget(reading_);
    view->addLayout(readings);
    auto *states = new QHBoxLayout;
    states->setContentsMargins(14,0,14,13);
    states->setSpacing(8);
    for (auto &s : steps_) {
        s = label("");
        s->setAlignment(Qt::AlignCenter);
        states->addWidget(s,1);
    }
    view->addLayout(states);

    connect(this, &StationWindow::compactChanged, this, [viewHead, info, states](bool compact) {
        viewHead->setContentsMargins(16, compact ? 6 : 11, 16, compact ? 6 : 11);
        info->setContentsMargins(16, compact ? 5 : 11, 16, compact ? 5 : 9);
        states->setContentsMargins(14, 0, 14, compact ? 6 : 13);
    });
    return left;
}

QWidget *StationWindow::buildResults()
{
    auto *right = panel();
    right->setMinimumWidth(405);
    auto *side = new QVBoxLayout(right);
    side->setContentsMargins(15,15,15,12);
    side->setSpacing(9);
    auto *top = new QHBoxLayout;
    top->addWidget(stationui::symbol("scan-line",stationui::ink,19));
    top->addSpacing(3);
    top->addWidget(label("批次进度","font-weight:600;font-size:16px;"));
    progressText_ = label("","font: bold 15px 'Segoe UI';color:#212121;");
    top->addStretch();
    top->addWidget(progressText_);
    side->addLayout(top);
    bar_ = new QProgressBar;
    bar_->setTextVisible(false);
    side->addWidget(bar_);
    auto *numbers = new QHBoxLayout;
    numbers->setSpacing(7);
    const QStringList names{"总盘数","合格 OK","不合格 NG","异常"};
    const QStringList colors{stationui::ink,stationui::positive,stationui::negative,stationui::warning};
    const QStringList icons{"layers","circle-check","circle-x","triangle-alert"};
    for(int i=0;i<4;++i) {
        auto *card = new QFrame;
        card->setObjectName("metric");
        card->setStyleSheet("QFrame#metric{background:#fafafa;border:1px solid #ececec;border-radius:10px;}");
        auto *metric = new QVBoxLayout(card);
        metric->setContentsMargins(3,7,3,7);
        metric->setSpacing(1);
        auto *title=new QHBoxLayout;
        title->setSpacing(4);
        title->addStretch();
        title->addWidget(stationui::symbol(icons[i],colors[i],15));
        title->addWidget(label(names[i],"font-size:12px;color:#515151;"));
        title->addStretch();
        metric->addLayout(title);
        metrics_[i] = label("0","font: bold 25px 'Segoe UI';color:"+colors[i]+";");
        metric->addWidget(metrics_[i],0,Qt::AlignCenter);
        numbers->addWidget(card,1);
    }
    side->addLayout(numbers);
    buildTrayTree(side);
    showWhenEmpty(tree_);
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
    showWhenEmpty(table_);
    side->addWidget(table_,1);

    connect(this, &StationWindow::compactChanged, this, [side](bool compact) {
        side->setSpacing(compact ? 6 : 9);
    });
    return right;
}

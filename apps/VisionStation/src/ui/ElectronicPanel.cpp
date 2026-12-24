#include "StationWindow.h"
#include "Theme.h"
#include "ImageViewer.h"
#include "ProductDialog.h"
#include "TrayMap.h"
#include <QtWidgets>
#include <algorithm>

// 电子件工位新增的配方控件、单件回看及量测表。这里不执行任何视觉算子。
vision::Product StationWindow::product() const {
    return vision::Product(recipe_->currentData(Qt::UserRole+1).toInt());
}

vision::Recipe StationWindow::selectedRecipe() const {
    const auto mode=electronics() ? vision::InspectionMode(mode_->currentData().toInt())
                                  : vision::InspectionMode::Defect;
    const auto values=recipe_->currentData(Qt::UserRole+3).toList();
    if (values.size()==3)
        return {product(),mode,{values[0].toDouble(),values[1].toDouble(),values[2].toDouble()}};
    return {product(),mode,tolerances_[int(product())]};
}

void StationWindow::selectProduct(vision::Product p, vision::InspectionMode mode) {
    if (running()) return;
    const int index=p==vision::Product::Round ? source_->currentIndex() :
                          recipe_->findData(int(p),Qt::UserRole+1);
    if (index<0) return;
    const QSignalBlocker block(recipe_), blockMode(mode_);
    recipe_->setCurrentIndex(index);
    mode_->setCurrentIndex(mode_->findData(int(mode)));
    switchRecipe();
}

void StationWindow::switchRecipe() {
    const auto p=product();
    const bool scan=electronics();
    const bool online=source_->currentIndex()==1;
    const auto &model=vision::spec(p);
    mode_->setVisible(scan);
    limits_->setVisible(scan);
    const bool managed = recipe_->currentData(Qt::UserRole+2).toLongLong()!=0;
    limits_->setEnabled(!managed);
    limits_->setToolTip(managed ? "已保存配方请使用「配方管理」编辑发版" : "调整本次会话的公差");
    table_->setVisible(!scan);
    tree_->setVisible(scan);
    expand_->setVisible(scan);
    enlarge_->setVisible(scan);
    tree_->setColumnHidden(3,!online);
    lotTitle_->setText(scan ? QString("载盘明细    ·    每盘 %1 张").arg(model.capacity) : "检测明细");
    recipe_->setToolTip(scan ? QString("固定相机  %1 × %2 px    Webots  127.0.0.1:%3")
                          .arg(model.width).arg(model.height).arg(StationController::port(p))
                          : "用满盘参考图标定四个槽位，每盘一张");
    const QStringList checks{"缺件","USB 漏装、偏位和 BOOTSEL 漏装","电容、充电芯片漏装和芯片反向",
                             "引脚缺失、弯曲和封装方向","引脚缺失、弯曲和封装方向"};
    const auto mode=selectedRecipe().mode;
    if (managed) recipe_->setToolTip(recipe_->currentText()+"\n"+recipe_->toolTip());
    QStringList items;
    if (mode!=vision::InspectionMode::Measure) items<<checks.value(int(p));
    if (mode!=vision::InspectionMode::Defect)
        items<<(int(p)<=2 ? "安装孔的横纵孔距" : "引脚节距和外跨距");
    mode_->setToolTip(items.join("，"));
    setFolder(online ? StationController::captureRoot(p) : folders_[int(p)]);
}

void StationWindow::editLimits() {
    if (!electronics() || running()) return;
    QDialog dialog(this);
    const auto p=product();
    dialog.setWindowTitle(QString("%1 · 公差设置").arg(vision::spec(p).name));
    auto *form = new QFormLayout(&dialog);
    form->setContentsMargins(22,20,22,20);
    form->setVerticalSpacing(12);
    form->addRow(new QLabel("示例值适用于当前仿真。修改在本次会话的下一批生效。"));
    auto current=tolerances_[int(p)];
    auto initial=vision::defaultsFor(p);
    auto field=[&](const QString &title,double value) -> QDoubleSpinBox * {
        if (value==0) return nullptr;
        auto *spin=new QDoubleSpinBox;
        spin->setDecimals(3);
        spin->setRange(.001,10.0);
        spin->setSingleStep(.005);
        spin->setValue(value);
        spin->setSuffix(" mm");
        spin->setMinimumHeight(32);
        form->addRow(title,spin);
        return spin;
    };
    auto *span=field(int(p)<=2 ? "安装孔距  ±" : "引脚外跨距  ±",current.span);
    auto *pitch=field("引脚节距  ±",current.pitch);
    auto *offset=field(p==vision::Product::Pico ? "USB 最大偏位" : "引脚最大偏移",current.offset);
    auto *actions=new QDialogButtonBox;
    auto *reset=actions->addButton("恢复默认值",QDialogButtonBox::ResetRole);
    actions->addButton("取消",QDialogButtonBox::RejectRole);
    actions->addButton("应用",QDialogButtonBox::AcceptRole);
    form->addRow(actions);
    connect(reset,&QPushButton::clicked,&dialog,[=] {
        span->setValue(initial.span);
        if (pitch) pitch->setValue(initial.pitch);
        if (offset) offset->setValue(initial.offset);
    });
    connect(actions,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(actions,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (dialog.exec()!=QDialog::Accepted) return;
    tolerances_[int(p)]={span->value(),pitch ? pitch->value() : 0,offset ? offset->value() : 0};
    const auto edited = tolerances_[int(p)];
    controller_.logAction("EDIT_LIMITS",vision::spec(p).name,"SUCCESS",
        {{"原孔距或跨距",current.span},{"原节距",current.pitch},{"原偏移",current.offset},
         {"孔距或跨距",edited.span},{"节距",edited.pitch},{"偏移",edited.offset},{"说明","本次会话，下次开批使用"}});
    clearBatch();
}

void StationWindow::showMeasurements(const vision::FrameRecord &frame) {
    const auto &values=frame.result.measurements;
    reading_->setVisible(!values.empty());
    if (values.empty()) return;
    auto number=[](double v){return QString::number(v,'f',3);};
    QString text="<table width='100%' cellspacing='1'><tr style='color:#5d5d5d'>"
                 "<td>量测项</td><td>实测 / mm</td><td>允许范围 / mm</td><td>判定</td></tr>";
    for (const auto &m:values) {
        text+=QString("<tr><td>%1</td><td style='color:%2'><b>%3</b></td>"
                      "<td>%4 – %5</td><td style='color:%2'><b>%6</b></td></tr>")
              .arg(QString::fromStdString(m.name).toHtmlEscaped(),m.passed() ? "#087554" : "#bc3446",
                   m.value ? number(*m.value) : "—",number(m.lower),number(m.upper),
                   m.passed() ? "OK" : m.value ? "NG" : "缺失");
    }
    reading_->setText(text+"</table>");
}

namespace {
using vision::Verdict;
QString slotLabel(int n) { return QString("槽 %1").arg(n,2,10,QChar('0')); }
QString traceText(const vision::FrameRecord &frame) {
    if (frame.verdict==Verdict::Error) return QString::fromStdString(frame.error);
    if (frame.verdict==Verdict::Pending) return "未检测";
    return QString::fromStdString(frame.result.summary());
}

// 树分支单独绘制，保留 QTreeWidget 的鼠标、键盘和可访问性行为。
class TrayTree final : public QTreeWidget {
    void drawBranches(QPainter *p,const QRect &r,const QModelIndex &index) const override {
        p->save();
        const int x=r.left()+indentation()/2, y=r.center().y();
        p->setRenderHint(QPainter::Antialiasing);
        if (index.parent().isValid()) {
            p->setPen(QPen(QColor("#d7d7d7"),1));
            p->drawLine(x,r.top(),x,y);
            if (index.row()+1<model()->rowCount(index.parent()))
                p->drawLine(x,y,x,r.bottom());
            p->drawLine(x,y,r.right()-5,y);
        } else if (model()->hasChildren(index)) {
            p->translate(x,y);
            if (isExpanded(index)) p->rotate(90);
            p->setPen(QPen(QColor("#6b6b6b"),1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            const QPoint arrow[]={{-2,-4},{2,0},{-2,4}};
            p->drawPolyline(arrow,3);
        }
        p->restore();
    }
};
}

// 父节点固定对应一盘，排序不依赖展开后的可见行号。子节点只收录 NG 和读图/检测异常。
void StationWindow::buildTrayTree(QVBoxLayout *side) {
    auto *heading=new QHBoxLayout;
    heading->addWidget(stationui::symbol("list-tree",stationui::ink,17));
    lotTitle_=new QLabel;
    lotTitle_->setStyleSheet("font-size:15px;font-weight:600;");
    heading->addWidget(lotTitle_);
    heading->addStretch();
    follow_=new QCheckBox("跟随最新");
    follow_->setObjectName("follow");
    follow_->setToolTip("查看历史盘时暂停跟随，检测与分拣继续运行");
    follow_->hide();
    heading->addWidget(follow_);
    expand_=new QPushButton("全部收起");
    expand_->setObjectName("expandIssues");
    expand_->setCursor(Qt::PointingHandCursor);
    stationui::decorate(expand_,"chevrons-down-up",stationui::ink,15);
    expand_->setStyleSheet("QPushButton{font-size:12px;min-height:23px;padding:0 4px;border:0;color:#484848;}"
                           "QPushButton:disabled{background:white;color:#999;}");
    heading->addWidget(expand_);
    side->addLayout(heading);
    tree_=new TrayTree;
    tree_->setObjectName("trayTree");
    tree_->setAccessibleName("载盘及不合格产品");
    tree_->setHeaderLabels({"载盘编号","判定","NG 槽位","分拣反馈"});
    tree_->setIndentation(18);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto *header=tree_->header();
    header->setStretchLastSection(false);
    header->setSectionsMovable(false);
    header->setMinimumSectionSize(38);
    header->setSectionResizeMode(QHeaderView::Fixed);
    header->setSectionResizeMode(0,QHeaderView::Stretch);
    header->setDefaultAlignment(Qt::AlignCenter);
    tree_->setColumnWidth(1,55);
    tree_->setColumnWidth(2,73);
    tree_->setColumnWidth(3,78);
    tree_->setStyleSheet(R"(
        QTreeWidget {background:white;border:0;outline:none;}
        QTreeWidget::item {height:30px;border:0;border-bottom:1px solid #eeeeee;padding:0 3px;}
        QTreeWidget::item:hover {background:#f6f6f6;}
        QTreeWidget::item:selected {background:#eaeaea;color:#111111;}
        QHeaderView::section {padding:5px 2px;height:22px;}
    )");
    side->addWidget(tree_,1);
    auto syncToggle=[this]{
        bool expandable=false, expanded=false;
        for(int i=0;i<tree_->topLevelItemCount();++i) {
            auto *parent=tree_->topLevelItem(i);
            if (!parent->childCount()) continue;
            expandable=true;
            if (parent->isExpanded()) {expanded=true;break;}
        }
        expand_->setEnabled(expandable);
        expand_->setText(expanded ? "全部收起" : "全部展开");
        stationui::decorate(expand_,expanded ? "chevrons-down-up" : "chevrons-up-down",stationui::ink,15);
        return expanded;
    };
    connect(tree_,&QTreeWidget::itemExpanded,this,syncToggle);
    connect(tree_,&QTreeWidget::itemCollapsed,this,syncToggle);
    connect(expand_,&QPushButton::clicked,this,[this,syncToggle]{
        const QSignalBlocker block(tree_);
        if (syncToggle()) tree_->collapseAll();
        else tree_->expandAll();
        syncToggle();
    });
    connect(tree_,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item) {
        if (!item) return;
        auto *parent=item->parent();
        const int row=tree_->indexOfTopLevelItem(parent ? parent : item);
        reviewTray(row,parent ? item->data(0,Qt::UserRole).toInt() : -1);
    });
    connect(tree_,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item){
        if (item && item->parent()) showLarge();
    });
    connect(map_,&TrayMap::activated,this,[this](int index){reviewSlot(index,true);});
    connect(enlarge_,&QPushButton::clicked,this,&StationWindow::showLarge);
    connect(follow_,&QCheckBox::toggled,this,[this](bool on){
        const auto &tasks = controller_.run().tasks;
        if (on && running() && !tasks.empty()) reviewTray(int(tasks.size())-1,-1,true);
    });
}

void StationWindow::appendTray(const vision::TaskRecord &task,const QString &verdict,const QString &color) {
    auto *parent=new QTreeWidgetItem(tree_);
    const auto name=QString::fromStdWString(task.input.filename().wstring());
    QStringList bad;
    for (int n:task.rejected) bad<<QString::number(n);
    parent->setText(0,name);
    parent->setText(1,verdict);
    parent->setText(2,bad.isEmpty() ? "—" : bad.size()>3 ? QString("%1 个").arg(bad.size()) : bad.join("、"));
    parent->setText(3,task.verdict==Verdict::Error ? "未分拣" : "等待放盘");
    parent->setToolTip(0,task.error.empty() ? QString::fromStdWString(task.input.wstring()) :
                       QString::fromStdString(task.error));
    parent->setToolTip(2,bad.join("、"));
    parent->setForeground(1,QColor(color));
    parent->setForeground(3,QColor("#85601d"));
    auto bold=tree_->font();bold.setBold(true);parent->setFont(1,bold);
    for (int c=1;c<4;++c) parent->setTextAlignment(c,Qt::AlignCenter);

    for (int j=0;j<int(task.frames.size());++j) {
        const auto &f=task.frames[j];
        const bool error=f.verdict==Verdict::Error;
        if (!error && f.verdict!=Verdict::Ng) continue;
        auto *child=new QTreeWidgetItem(parent);
        child->setFirstColumnSpanned(true);
        child->setData(0,Qt::UserRole,j);
        const auto title=QString("%1    ·    %2").arg(slotLabel(f.slot),traceText(f));
        auto compact=title;
        const auto failures=std::count_if(f.result.measurements.begin(),f.result.measurements.end(),
                                          [](const auto &m){return !m.passed();});
        if (!error && f.result.findings.size()==1 && failures>0)
            compact=QString("%1    ·    %2，%3 项量测异常").arg(slotLabel(f.slot),
                         QString::fromStdString(f.result.findings[0].text)).arg(failures);
        child->setText(0,error ? "异常   "+title : compact);
        child->setForeground(0,QColor(error ? "#955307" : "#4a4a4a"));
        child->setIcon(0,stationui::icon(error ? "triangle-alert" : "circle-x",
                                         error ? stationui::warning : stationui::negative));
        child->setToolTip(0,name+"  /  "+title+"\n双击查看大图");
    }
    if (parent->childCount()) parent->setExpanded(true);
}

const vision::TaskRecord *StationWindow::activeTray() const {
    const auto &tasks = controller_.run().tasks;
    if (reviewRow_>=0 && reviewRow_<int(tasks.size())) return &tasks[reviewRow_];
    return beforeRun_.frames.empty() ? nullptr : &beforeRun_;
}

// 选盘时先定位到第一个出问题的槽。子项索引取自 FrameRecord，不能拿子项序号当槽号。
void StationWindow::reviewTray(int row,int frame,bool follow) {
    const auto &tasks = controller_.run().tasks;
    if (row<0 || row>=int(tasks.size())) return;
    if (!follow && running()) follow_->setChecked(false);
    auto *root=tree_->topLevelItem(row);
    const auto &task=tasks[row];
    if (!root || task.frames.empty()) return;
    if (reviewRow_!=row) {
        reviewRow_=row;
        map_->load(product(),task);
        map_->show();
    }
    QTreeWidgetItem *selected=root;
    if (frame<0) {
        frame=root->childCount() ? root->child(0)->data(0,Qt::UserRole).toInt() : 0;
    } else {
        for(int j=0;j<root->childCount();++j)
            if (root->child(j)->data(0,Qt::UserRole).toInt()==frame) selected=root->child(j);
        if (selected!=root) root->setExpanded(true);
    }
    if (frame<0 || frame>=map_->count()) return;
    const QSignalBlocker block(tree_);
    tree_->setCurrentItem(selected);
    tree_->scrollToItem(selected);
    if (selected==root && root->childCount() && root->isExpanded())
        tree_->scrollToItem(root->child(0));
    map_->select(frame);
    display(!follow && original_->isEnabled() && marked_->isEnabled() && original_->isChecked());
}

void StationWindow::reviewSlot(int index,bool enlarge) {
    if (index<0 || index>=map_->count()) return;
    if (reviewRow_>=0) reviewTray(reviewRow_,index);
    else {
        map_->select(index);
        display(true);
    }
    if (enlarge) showLarge();
}

void StationWindow::previewTray(const std::filesystem::path &folder) {
    beforeRun_.input=folder;
    for(int i=1;i<=vision::spec(product()).capacity;++i) {
        const auto file=QString("slot_%1.png").arg(i,2,10,QChar('0'));
        vision::FrameRecord frame;
        frame.slot=i;
        frame.input=folder/file.toStdWString();
        beforeRun_.frames.push_back(std::move(frame));
    }
    map_->load(product(),beforeRun_);
    map_->show();
    reviewSlot(0,false);
}

void StationWindow::showLarge() {
    if (!activeTray() || preview_->image().isNull()) return;
    follow_->setChecked(false);
    if (!dialog_) {
        dialog_=new ProductDialog(this);
        if (testAttribute(Qt::WA_DontShowOnScreen))
            dialog_->setAttribute(Qt::WA_DontShowOnScreen);
        connect(dialog_,&ProductDialog::navigate,this,[this](int delta){
            reviewSlot(map_->currentIndex()+delta,false);
        });
        connect(dialog_,&ProductDialog::changeLayer,this,[this](bool original){display(original,true);});
    }
    syncDialog(false);
    dialog_->show();
    if (!testAttribute(Qt::WA_DontShowOnScreen)) {
        dialog_->raise();
        dialog_->activateWindow();
    }
}

void StationWindow::syncDialog(bool keepView) {
    if (!dialog_) return;
    const auto detail=description_->toolTip().isEmpty() ? description_->text() : description_->toolTip();
    dialog_->refresh(filename_->text(),detail,reading_->isHidden() ? QString{} : reading_->text(),
                     map_->currentIndex(),map_->count(),preview_,original_->isChecked(),marked_->isEnabled(),keepView);
}

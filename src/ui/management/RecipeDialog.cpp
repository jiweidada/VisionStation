#include "RecipeDialog.h"
#include "ui/history/HistoryWidgets.h"

using namespace history::ui;
using station::RecipeStore;
using station::Profile;

namespace {
QString tag(const Profile &p)
{
    return QString("%1   V%2").arg(p.name).arg(p.version);
}

class Editor final : public QDialog {
public:
    Editor(Profile profile, bool create, QWidget *parent) : QDialog(parent), profile_(std::move(profile))
    {
        setWindowTitle(create ? "保存新配方" : "发布新版本");
        setMinimumWidth(465);
        auto *form = new QFormLayout(this);
        form->setContentsMargins(23,22,23,22);
        form->setVerticalSpacing(13);
        const auto product = profile_.recipe.product;
        const auto &model = vision::spec(product);
        form->addRow(label(QString("%1     ·     每盘 %2 槽     ·     %3 × %4 px")
                    .arg(model.name).arg(model.capacity).arg(model.width).arg(model.height),
                    "font-weight:bold;font-size:15px;"));
        name_ = new QLineEdit(profile_.name);
        name_->setObjectName("profileName");
        name_->setMaxLength(60);
        name_->setReadOnly(!create);
        name_->setPlaceholderText("请输入配方名称");
        form->addRow("配方名称",name_);
        if (product==vision::Product::Round) {
            auto *line = new QHBoxLayout;
            reference_ = new QLineEdit(profile_.reference);
            auto *choose = button("浏览…","pickReference");
            line->addWidget(reference_,1);
            line->addWidget(choose);
            form->addRow("满盘参考图",line);
            connect(choose,&QPushButton::clicked,this,[this] {
                const auto path=QFileDialog::getOpenFileName(this,"选择四孔满盘参考图",{},
                                                             "图片 (*.png *.jpg *.bmp *.jpeg *.tif *.tiff)");
                if (!path.isEmpty()) reference_->setText(path);
            });
        } else {
            auto field = [&](const QString &title, const QString &id, double value) {
                if (value==0) return static_cast<QDoubleSpinBox *>(nullptr);
                auto *spin = new QDoubleSpinBox;
                spin->setObjectName(id);
                spin->setDecimals(3);
                spin->setRange(.001,10);
                spin->setSingleStep(.005);
                spin->setSuffix(" mm");
                spin->setValue(value);
                spin->setMinimumHeight(34);
                form->addRow(title,spin);
                return spin;
            };
            const auto t=profile_.recipe.limits;
            span_=field(int(product)<=2 ? "安装孔距  ±" : "引脚外跨距  ±","profileSpan",t.span);
            pitch_=field("引脚节距  ±","profilePitch",t.pitch);
            offset_=field(product==vision::Product::Pico ? "USB 最大偏位" : "引脚最大偏移","profileOffset",t.offset);
        }
        reason_=new QLineEdit;
        reason_->setObjectName("changeReason");
        reason_->setPlaceholderText("请填写本次变更的原因");
        reason_->setMaxLength(300);
        form->addRow("变更说明",reason_);
        auto *warning=label("保存后可在主窗口选择配方，检测模式在开批时确定。","color:#5d5d5d;font-size:13px;");
        form->addRow(warning);
        auto *actions=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
        actions->button(QDialogButtonBox::Save)->setText("保存");
        actions->button(QDialogButtonBox::Cancel)->setText("取消");
        actions->button(QDialogButtonBox::Save)->setObjectName("saveProfile");
        connect(actions,&QDialogButtonBox::accepted,this,[this,warning] {
            if (name_->text().trimmed().isEmpty() || reason_->text().trimmed().isEmpty()) {
                warning->setText("请填写配方名称和变更说明。");
                return;
            }
            profile_.name=name_->text().trimmed();
            profile_.reason=reason_->text().trimmed();
            if (reference_) profile_.reference=reference_->text().trimmed();
            else profile_.recipe.limits={span_->value(),pitch_ ? pitch_->value() : 0,offset_ ? offset_->value() : 0};
            accept();
        });
        connect(actions,&QDialogButtonBox::rejected,this,&QDialog::reject);
        form->addRow(actions);
    }

    Profile profile_;
private:
    QLineEdit *name_, *reason_, *reference_=nullptr;
    QDoubleSpinBox *span_=nullptr, *pitch_=nullptr, *offset_=nullptr;
};
} // namespace

RecipeDialog::RecipeDialog(const QString &file, vision::Product product, const QString &reference,
                           qint64 initial, QWidget *parent)
    : QDialog(parent), file_(file), reference_(reference)
{
    setObjectName("recipeWindow");
    setWindowTitle("VisionStation   |   配方管理");
    setMinimumSize(940,590);
    resize(screen()->availableGeometry().size().boundedTo({1250,810})-QSize(30,50));
    setStyleSheet(windowStyle());
    auto *body=new QVBoxLayout(this);
    body->setContentsMargins(18,18,18,15);
    body->setSpacing(12);
    auto *line=new QHBoxLayout;
    line->addWidget(stationui::symbol("layers","#171717",22));
    line->addWidget(label("配方管理","font-weight:bold;font-size:21px;"));
    line->addSpacing(16);
    product_=new QComboBox;
    product_->setObjectName("profileProduct");
    for (int i=0;i<=4;++i)
        product_->addItem(vision::spec(vision::Product(i)).name,i);
    product_->setCurrentIndex(int(product));
    line->addWidget(product_);
    name_=new QComboBox;
    name_->setObjectName("profileList");
    name_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    line->addWidget(name_,1);
    auto *add=button("新建配方","newProfile");
    copy_=button("复制","copyProfile");
    edit_=button("编辑并发版","editProfile");
    line->addWidget(add);
    line->addWidget(copy_);
    line->addWidget(edit_);
    body->addLayout(line);

    body->addWidget(label("历史版本    /    选择一行查看参数","font-weight:bold;font-size:15px;"));
    versions_=table("profileVersions",{"版本","状态","保存时间","变更说明"});
    for (int col=0;col<3;++col) {
        versions_->horizontalHeader()->setSectionResizeMode(col,QHeaderView::Fixed);
        versions_->setColumnWidth(col,col==2 ? 195 : 95);
    }
    body->addWidget(versions_,2);
    auto *comparison=new QHBoxLayout;
    heading_=label("","font-size:15px;font-weight:bold;");
    heading_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    comparison->addWidget(heading_,1);
    comparison->addWidget(label("对比版本"));
    other_=new QComboBox;
    other_->setObjectName("compareVersion");
    other_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    other_->setMinimumWidth(250);
    comparison->addWidget(other_,1);
    body->addLayout(comparison);
    parameters_=table("profileParameters",{"参数","所选版本","对比版本","差异"});
    parameters_->setSelectionMode(QAbstractItemView::NoSelection);
    parameters_->verticalHeader()->setDefaultSectionSize(34);
    body->addWidget(parameters_,3);
    auto *bottom=new QHBoxLayout;
    message_=label();
    message_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(message_,1);
    restore_=button("恢复选中版本","restoreProfile");
    use_=button("用于下一批","applyProfile");
    use_->setProperty("primary",true);
    auto *close=button("关闭","closeProfiles");
    for (auto *b : {restore_,use_,close}) bottom->addWidget(b);
    body->addLayout(bottom);
    connect(close,&QPushButton::clicked,this,&QDialog::reject);
    connect(product_,&QComboBox::currentIndexChanged,this,[this]{refresh();});
    connect(name_,&QComboBox::currentIndexChanged,this,[this]{showVersions();});
    connect(versions_,&QTableWidget::currentCellChanged,this,[this]{compare();});
    connect(other_,&QComboBox::currentIndexChanged,this,[this]{compare();});
    connect(add,&QPushButton::clicked,this,[this]{edit(true,false);});
    connect(copy_,&QPushButton::clicked,this,[this]{edit(true,true);});
    connect(edit_,&QPushButton::clicked,this,[this]{edit(false,false);});
    connect(restore_,&QPushButton::clicked,this,&RecipeDialog::restore);
    connect(use_,&QPushButton::clicked,this,&QDialog::accept);
    refresh(initial);
}

void RecipeDialog::report(const QString &message,bool error)
{
    message_->setStyleSheet(error ? "color:#ae3c27;" : "color:#5d5d5d;");
    message_->setText(message);
    message_->setToolTip(message.toHtmlEscaped());
}

const Profile *RecipeDialog::lookup(qint64 id) const
{
    for (const auto &p : profiles_) if (p.versionId==id) return &p;
    return nullptr;
}

qint64 RecipeDialog::selected() const
{
    auto *cell=versions_->item(versions_->currentRow(),0);
    return cell ? cell->data(Qt::UserRole).toLongLong() : 0;
}

void RecipeDialog::refresh(qint64 version)
{
    const QSignalBlocker names(name_), others(other_);
    profiles_.clear();
    name_->clear();
    other_->clear();
    try {
        profiles_=RecipeStore::list(file_);
        for (const auto &p : std::as_const(profiles_)) {
            if (int(p.recipe.product)!=product_->currentData().toInt()) continue;
            if (p.current) name_->addItem(p.name,p.id);
            other_->addItem(tag(p),p.versionId);
        }
        if (const auto *p=lookup(version)) name_->setCurrentIndex(name_->findData(p->id));
        showVersions(version);
        report(name_->count() ? "选择历史版本后可恢复。恢复会保留所有已发布版本。" :
                               "这个产品还没有配方，可新建或完成一次检测后再查看。",false);
    } catch (const std::exception &e) {
        showVersions();
        report(QString::fromUtf8(e.what()));
    }
}

void RecipeDialog::showVersions(qint64 version)
{
    const QSignalBlocker block(versions_), others(other_);
    versions_->setRowCount(0);
    int selectedRow=-1;
    for (const auto &p : std::as_const(profiles_)) {
        if (p.id!=name_->currentData().toLongLong()) continue;
        const int i=versions_->rowCount();
        versions_->insertRow(i);
        cell(versions_,i,0,QString("V%1").arg(p.version))->setData(Qt::UserRole,p.versionId);
        cell(versions_,i,1,p.current ? "当前" : "历史",p.current ? "OK" : "");
        cell(versions_,i,2,QDateTime::fromString(p.published,Qt::ISODateWithMs).toLocalTime().toString("yyyy-MM-dd HH:mm:ss"));
        cell(versions_,i,3,p.reason);
        if ((version && p.versionId==version) || (!version && p.current)) selectedRow=i;
    }
    if (selectedRow>=0) {
        versions_->setCurrentCell(selectedRow,0);
        const int peer=versions_->rowCount()>1 && selectedRow==0 ? 1 : 0;
        other_->setCurrentIndex(other_->findData(versions_->item(peer,0)->data(Qt::UserRole)));
    }
    compare();
}

void RecipeDialog::compare()
{
    const auto *p=lookup(selected());
    const auto *peer=lookup(other_->currentData().toLongLong());
    copy_->setEnabled(p);
    edit_->setEnabled(p && p->current);
    use_->setEnabled(p && p->current);
    restore_->setEnabled(p && !p->current);
    parameters_->setRowCount(0);
    heading_->setText(p ? tag(*p) : "暂无版本");
    if (!p || !peer) return;
    const auto diff=RecipeStore::compare(*p,*peer);
    parameters_->setRowCount(int(diff.size()));
    int changes=0;
    for (int i=0;i<diff.size();++i) {
        const auto &d=diff[i];
        if (d.different) ++changes;
        cell(parameters_,i,0,d.field);
        cell(parameters_,i,1,d.before,d.different ? "RUNNING" : "");
        cell(parameters_,i,2,d.after,d.different ? "ERROR" : "");
        cell(parameters_,i,3,d.different ? "有变化" : "相同",d.different ? "ERROR" : "");
    }
    heading_->setText(tag(*p)+QString("     ·     %1 项差异").arg(changes));
    heading_->setToolTip(heading_->text().toHtmlEscaped());
}

void RecipeDialog::edit(bool create,bool copy)
{
    Profile p;
    qint64 source=0;
    if (!create || copy) {
        const auto *record=lookup(selected());
        if (!record) return;
        p=*record;
        if (copy) {
            source=p.versionId;
            p.id=p.versionId=0;
            p.name += " 副本";
        }
    } else {
        const auto product=vision::Product(product_->currentData().toInt());
        p.recipe=vision::makeRecipe(product,product==vision::Product::Round ?
                                     vision::InspectionMode::Defect : vision::InspectionMode::Both);
        if (product==vision::Product::Round) p.reference=reference_;
    }
    Editor editor(p,create,this);
    if (editor.exec()!=Accepted) return;
    try {
        const auto &edit=editor.profile_;
        const auto id=RecipeStore::save(file_,edit,edit.reason,source);
        refresh(id);
        report("已保存。点击「用于下一批」切换主窗口配方。",false);
    } catch (const std::exception &e) { report(QString::fromUtf8(e.what())); }
}

void RecipeDialog::restore()
{
    const auto *p=lookup(selected());
    if (!p || p->current) return;
    const auto version=p->versionId;
    bool ok=false;
    const auto reason=QInputDialog::getText(this,"恢复历史版本","恢复到 "+tag(*p)+"\n请输入恢复原因",
                                            QLineEdit::Normal,{},&ok);
    if (!ok) return;
    try {
        RecipeStore::restore(file_,version,reason);
        refresh(version);
        report("已恢复选中版本，历史批次保持原样。",false);
    } catch (const std::exception &e) { report(QString::fromUtf8(e.what())); }
}

#include "ProductDialog.h"
#include "Theme.h"
#include "ImageViewer.h"
#include <QtWidgets>

ProductDialog::ProductDialog(QWidget *parent) : QDialog(parent) {
    setObjectName("productDialog");
    setStyleSheet("QDialog#productDialog {background:#fafafa;}");
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    setMinimumSize(690,460);
    auto available=parent->screen()->availableGeometry().size();
    resize(qMin(1480,available.width()-60),qMin(1010,available.height()-92));
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    auto *header=new QHBoxLayout;
    header->setContentsMargins(16,10,16,10);
    title_=new QLabel;
    title_->setTextFormat(Qt::PlainText);
    title_->setStyleSheet("font-size:16px;font-weight:600;");
    title_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    header->addWidget(title_,1);
    auto make=[&](QString name,QString caption) {
        auto *b=new QPushButton(caption);
        b->setObjectName(name);
        stationui::decorateAction(b);
        b->setCursor(Qt::PointingHandCursor);
        b->setAutoDefault(false);
        header->addWidget(b);
        return b;
    };
    auto *group=new QButtonGroup(this);
    raw_=make("toggle","原图");
    marked_=make("toggle","标注图");
    for (auto *b:{raw_,marked_}) {
        b->setCheckable(true);
        group->addButton(b);
    }
    connect(raw_,&QPushButton::clicked,this,[this]{emit changeLayer(true);});
    connect(marked_,&QPushButton::clicked,this,[this]{emit changeLayer(false);});
    header->addSpacing(8);
    prev_=make("prevSlot","上一件");
    position_=new QLabel;
    position_->setMinimumWidth(60);
    position_->setAlignment(Qt::AlignCenter);
    header->addWidget(position_);
    next_=make("nextSlot","下一件");
    connect(prev_,&QPushButton::clicked,this,[this]{emit navigate(-1);});
    connect(next_,&QPushButton::clicked,this,[this]{emit navigate(1);});
    prev_->setShortcut(QKeySequence(Qt::Key_Left));
    next_->setShortcut(QKeySequence(Qt::Key_Right));
    layout->addLayout(header);
    viewer_=new ImageViewer;
    viewer_->setObjectName("largeViewer");
    layout->addWidget(viewer_,1);
    auto *foot=new QVBoxLayout;
    foot->setContentsMargins(16,9,16,10);
    foot->setSpacing(6);
    summary_=new QLabel;
    summary_->setTextFormat(Qt::PlainText);
    summary_->setWordWrap(true);
    foot->addWidget(summary_);
    metrics_=new QLabel;
    metrics_->setTextFormat(Qt::RichText);
    metrics_->setStyleSheet("color:#313131;background:#f1f1f1;padding:5px 10px;border-radius:6px;");
    foot->addWidget(metrics_);
    auto *hint=new QLabel("滚轮缩放    ·    左键拖动    ·    双击复位    ·    ← → 切换产品    ·    Esc 关闭");
    hint->setStyleSheet("color:#626262;font-size:12px;");
    foot->addWidget(hint);
    layout->addLayout(foot);
}

void ProductDialog::refresh(const QString &title,const QString &detail,const QString &metrics,
                            int index,int count,const ImageViewer *source,bool original,bool hasMarked,bool keepView) {
    setWindowTitle(title+"   |   VisionStation 产品大图");
    title_->setText(title);
    title_->setToolTip(title);
    position_->setText(QString("%1 / %2").arg(index+1).arg(count));
    prev_->setEnabled(index>0);
    next_->setEnabled(index+1<count);
    marked_->setEnabled(hasMarked);
    (original ? raw_ : marked_)->setChecked(true);
    summary_->setText(detail);
    summary_->setStyleSheet(QString("font-size:15px;font-weight:600;color:%1;")
        .arg(detail.startsWith("NG") ? stationui::negative : detail.startsWith("OK") ? stationui::positive : stationui::ink));
    metrics_->setVisible(!metrics.isEmpty());
    metrics_->setText(metrics);
    viewer_->showImage(source->image(),keepView,source->target());
}

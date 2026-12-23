#include "ImageViewer.h"
#include "Theme.h"
#include <QtWidgets>
#include <algorithm>
#include <cmath>

ImageCanvas::ImageCanvas(QWidget *parent) : QWidget(parent) {
    setObjectName("canvas");
    setMinimumSize(164,110);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    setToolTip("滚轮以鼠标为中心缩放，按住左键拖动，双击恢复适应窗口");
    setAccessibleName("图像查看区");
}

double ImageCanvas::fitScale() const {
    if (image_.isNull()) return 1.;
    return std::min((width()-20.)/image_.width(), (height()-20.)/image_.height());
}

double ImageCanvas::scale() const { return fit_ ? fitScale() : zoom_; }

QPointF ImageCanvas::imageAt(QPointF point) const {
    return (point-center()-offset_)/scale() + QPointF(image_.width()*.5,image_.height()*.5);
}

void ImageCanvas::setImage(const QImage &image, bool keepView) {
    keepView = keepView && !image.isNull() && image.size()==image_.size();
    image_=image;
    dragging_=false;
    if (!keepView) fit();
    else updateView();
}

void ImageCanvas::updateView() {
    // 缩小到能完整看到图像时居中，放大后限制拖动范围以免图片拖出视野。
    const auto dx=std::max(0.,(image_.width()*scale()-width())*.5);
    const auto dy=std::max(0.,(image_.height()*scale()-height())*.5);
    offset_.setX(std::clamp(offset_.x(),-dx,dx));
    offset_.setY(std::clamp(offset_.y(),-dy,dy));
    setCursor(dragging_ ? Qt::ClosedHandCursor : (dx || dy) ? Qt::OpenHandCursor : Qt::ArrowCursor);
    emit viewChanged();
    update();
}

void ImageCanvas::fit() {
    fit_=true;
    offset_={};
    updateView();
}

void ImageCanvas::actualSize() {
    if (image_.isNull()) return;
    offset_/=scale();
    zoom_=1.;
    fit_=false;
    updateView();
}

void ImageCanvas::zoomBy(double factor, QPointF anchor) {
    if (image_.isNull()) return;
    const double old=scale();
    const double lower=std::min(1.,fitScale());
    const double next=std::clamp(old*factor,lower,16.);
    // 前后两次投影使用同一个原图像素作锚点，避免滚轮放大时缺陷跑到别处。
    const auto delta=anchor-center();
    offset_=delta-(delta-offset_)*(next/old);
    zoom_=next;
    fit_=next==fitScale();
    updateView();
}

void ImageCanvas::locate(QPointF pixel) {
    if (image_.isNull()) return;
    zoom_=std::clamp(std::max(2.,fitScale()*3.),2.,8.);
    fit_=false;
    offset_=(QPointF(image_.width()*.5,image_.height()*.5)-pixel)*zoom_;
    updateView();
}

void ImageCanvas::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(),QColor("#f5f5f5"));
    if (image_.isNull()) {
        p.setPen(QColor("#696969"));
        p.drawText(rect(),Qt::AlignCenter,"暂无图像");
        return;
    }
    const auto origin=center()+offset_-QPointF(image_.width()*.5,image_.height()*.5)*scale();
    // 不预先缩小原图。高倍率时保留像素边界，便于观察焊脚和标记。
    p.setRenderHint(QPainter::SmoothPixmapTransform,scale()<1.);
    p.drawImage(QRectF(origin,QSizeF(image_.size())*scale()),image_);
}

void ImageCanvas::resizeEvent(QResizeEvent *) { updateView(); }
void ImageCanvas::wheelEvent(QWheelEvent *e) {
    if (image_.isNull()) { e->ignore(); return; }
    const double steps=e->angleDelta().y() ? e->angleDelta().y()/120. : e->pixelDelta().y()/100.;
    zoomBy(std::pow(1.25,steps),e->position());
    e->accept();
}
void ImageCanvas::mousePressEvent(QMouseEvent *e) {
    if (e->button()==Qt::LeftButton && !image_.isNull()) {
        dragging_=true;
        last_=e->position();
        setCursor(Qt::ClosedHandCursor);
    }
}
void ImageCanvas::mouseMoveEvent(QMouseEvent *e) {
    if (!dragging_ || !(e->buttons() & Qt::LeftButton)) return;
    offset_+=e->position()-last_;
    last_=e->position();
    updateView();
}
void ImageCanvas::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button()==Qt::LeftButton) { dragging_=false; updateView(); }
}
void ImageCanvas::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button()==Qt::LeftButton) fit();
}
void ImageCanvas::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
    case Qt::Key_Plus: case Qt::Key_Equal: zoomBy(1.25,center()); break;
    case Qt::Key_Minus: zoomBy(.8,center()); break;
    case Qt::Key_0: fit(); break;
    case Qt::Key_1: actualSize(); break;
    default: QWidget::keyPressEvent(e);
    }
}

ImageViewer::ImageViewer(QWidget *parent) : QWidget(parent) {
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    canvas_=new ImageCanvas(this);
    canvas_->installEventFilter(this);
    layout->addWidget(canvas_,1);
    auto *bar=new QFrame;
    bar->setObjectName("zoomBar");
    bar->setStyleSheet(R"(
        QFrame#zoomBar {background:#f5f5f5;}
        QFrame#zoomTools {background:white;border:1px solid #dedede;border-radius:15px;}
        QPushButton {min-height:22px;padding:0 5px;font-size:12px;background:transparent;
            border:1px solid transparent;color:#272727;border-radius:10px;}
        QPushButton:hover {background:#efefef;}
        QPushButton:pressed {background:#e2e2e2;}
        QPushButton:focus {border-color:#888;}
        QPushButton:disabled,QLabel:disabled {color:#909090;}
        QLabel {font:13px 'Consolas';color:#303030;}
        QFrame#divider {background:#e2e2e2;}
    )");
    auto *row=new QHBoxLayout(bar);
    row->setContentsMargins(2,1,2,8);
    auto *group=new QFrame;
    group->setObjectName("zoomTools");
    row->addWidget(group,0,Qt::AlignCenter);
    auto *tools=new QHBoxLayout(group);
    tools->setContentsMargins(4,2,4,2);
    tools->setSpacing(2);
    auto tool=[&](const char *id, const char *text,const char *hint, auto fn) {
        auto *b=new QPushButton(text);
        b->setObjectName(id);
        const QByteArray toolId(id);
        if (toolId=="minus" || toolId=="plus" || toolId=="fit") {
            b->setText({});
            b->setFixedWidth(29);
            stationui::decorate(b,toolId=="fit" ? "scan" : id,stationui::ink,15);
        } else if (toolId=="locate") {
            stationui::decorate(b,"crosshair",stationui::ink,15);
        }
        b->setToolTip(hint);
        b->setAccessibleName(hint);
        b->setCursor(Qt::PointingHandCursor);
        b->setAutoDefault(false);
        connect(b,&QPushButton::clicked,this,&ImageViewer::interacted);
        connect(b,&QPushButton::clicked,this,fn);
        tools->addWidget(b);
        return b;
    };
    tool("minus","−","缩小",[this]{canvas_->zoomBy(.8,canvas_->rect().center());});
    ratio_=new QLabel;
    ratio_->setFixedWidth(44);
    ratio_->setAlignment(Qt::AlignCenter);
    tools->addWidget(ratio_);
    tool("plus","＋","放大",[this]{canvas_->zoomBy(1.25,canvas_->rect().center());});
    auto *divider=new QFrame;
    divider->setObjectName("divider");
    divider->setFixedSize(1,14);
    tools->addWidget(divider);
    tool("actual","1:1","按原始像素显示",[this]{canvas_->actualSize();});
    tool("fit","适应","完整显示图片，双击图片也可复位",[this]{canvas_->fit();});
    locate_=tool("locate","定位缺陷","放大到算法标出的缺陷位置",[this]{
        if (target_) canvas_->locate(*target_);
    });
    layout->addWidget(bar);
    connect(canvas_,&ImageCanvas::viewChanged,this,[this,bar]{
        const bool loaded=!canvas_->image().isNull();
        bar->setEnabled(loaded);
        ratio_->setText(loaded ? QString("%1%").arg(qRound(canvas_->scale()*100)) : "—");
    });
    showImage({});
}

bool ImageViewer::eventFilter(QObject *object,QEvent *event) {
    if (object==canvas_ && (event->type()==QEvent::MouseButtonPress ||
        event->type()==QEvent::Wheel || event->type()==QEvent::KeyPress))
        emit interacted();
    return QWidget::eventFilter(object,event);
}

void ImageViewer::showImage(const QImage &image,bool keepView,std::optional<QPointF> target) {
    target_=image.isNull() ? std::nullopt : target;
    locate_->setVisible(target_.has_value());
    canvas_->setImage(image,keepView);
}

#include "Canvas.h"
#include "Theme.h"
#include <QMouseEvent>
#include <QPainterPath>
#include <cmath>

namespace viewer {
Canvas::Canvas(QWidget* parent):QWidget(parent) {
    setObjectName("canvas");
    setMouseTracking(true);
    setMinimumSize(340,200);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
}
void Canvas::clear(const QString& title,const QString& hint) {
    image={};heading=title;sub=hint;
    pan={};drag=false;autoFit=true;unsetCursor();
    emit zoomChanged(0);
    emit inspected({});
    update();
}
void Canvas::setImage(const QImage& frame) {
    bool reset=image.size()!=frame.size();
    image=frame;
    if (reset) fit();
    inspect();
    update();
}
double Canvas::fitted() const {
    if (image.isNull()) return 1;
    return std::min((width()-24.)/image.width(),(height()-24.)/image.height());
}
QRectF Canvas::target() const {
    QSizeF size(image.size());
    size*=scale;
    QRectF box(QPointF(),size);
    box.moveCenter(QPointF(width()/2.,height()/2.)+pan);
    return box;
}
void Canvas::clampPan() {
    auto area=target().size();
    auto dx=std::max(0.,(area.width()-width())/2.+12);
    auto dy=std::max(0.,(area.height()-height())/2.+12);
    pan={std::clamp(pan.x(),-dx,dx),std::clamp(pan.y(),-dy,dy)};
    setCursor(drag?Qt::ClosedHandCursor:(dx>0||dy>0)?Qt::OpenHandCursor:Qt::CrossCursor);
}
void Canvas::fit() {
    autoFit=true;pan={};scale=fitted();
    if (!image.isNull()) { clampPan(); emit zoomChanged(scale); }
    inspect();update();
}
void Canvas::zoom(double value,QPointF at) {
    if (image.isNull()) return;
    autoFit=false;
    auto s=std::clamp(value,std::min(0.05,fitted()),std::max(16.,fitted()));
    auto anchor=at-QPointF(width()/2.,height()/2.);
    pan=anchor-(anchor-pan)*(s/scale);
    scale=s;
    clampPan();emit zoomChanged(scale);inspect();update();
}
void Canvas::zoomBy(double factor) { zoom(scale*factor,QPointF(width()/2.,height()/2.)); }
void Canvas::actualSize() { zoom(1,QPointF(width()/2.,height()/2.)); }
void Canvas::setCross(bool on) { cross=on;update(); }
void Canvas::resizeEvent(QResizeEvent*) {
    if (image.isNull()) return;
    if (autoFit) fit(); else { clampPan();inspect(); }
}
void Canvas::wheelEvent(QWheelEvent* e) {
    if (image.isNull()) return;
    zoom(scale*std::pow(1.2,e->angleDelta().y()/120.),e->position());
    e->accept();
}
void Canvas::mousePressEvent(QMouseEvent* e) {
    if (e->button()==Qt::LeftButton && !image.isNull()) {
        drag=true;mouse=e->position();clampPan();
    }
}
void Canvas::mouseMoveEvent(QMouseEvent* e) {
    if (drag) { pan+=e->position()-mouse;clampPan();update(); }
    mouse=e->position();inspect();
}
void Canvas::mouseReleaseEvent(QMouseEvent*) {
    drag=false;
    if (!image.isNull()) clampPan();
}
void Canvas::mouseDoubleClickEvent(QMouseEvent*) { fit(); }
void Canvas::leaveEvent(QEvent*) {
    mouse={-1,-1};emit inspected({});
}
void Canvas::inspect() {
    auto area=target();
    if (image.isNull() || mouse.x()<0 || !area.contains(mouse)) {emit inspected({});return;}
    auto pos=(mouse-area.topLeft())/scale;
    int x=int(pos.x()),y=int(pos.y());
    if (x>=image.width() || y>=image.height()) {emit inspected({});return;}
    QColor color=image.pixelColor(x,y);
    emit inspected(QString("X %1   Y %2    RGB  %3, %4, %5").arg(x).arg(y)
                   .arg(color.red()).arg(color.green()).arg(color.blue()));
}

void Canvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath outline;
    outline.addRoundedRect(QRectF(rect()),10,10);
    p.setClipPath(outline);
    p.fillRect(rect(),QColor("#f1f4f3"));
    p.setPen(QPen(QColor("#dce3e0"),1.55,Qt::SolidLine,Qt::RoundCap));
    for (int x=width()/2%20;x<width();x+=20)
        for (int y=height()/2%20;y<height();y+=20) p.drawPoint(x,y);
    if (image.isNull()) {
        const int cx=width()/2,cy=height()/2-36;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#e3eee9"));p.drawEllipse(QPoint(cx,cy),44,44);
        p.setBrush(QColor("#fcfffe"));p.drawRoundedRect(QRect(cx-33,cy-26,66,52),12,12);
        icon(Glyph::Camera,QColor("#378975")).paint(&p,QRect(cx-18,cy-18,36,36));
        QFont f=font();f.setPixelSize(16);f.setWeight(QFont::DemiBold);p.setFont(f);
        p.setPen(QColor("#35433e"));p.drawText(0,cy+57,width(),26,Qt::AlignCenter,heading);
        f.setPixelSize(13);f.setWeight(QFont::Normal);p.setFont(f);p.setPen(QColor("#6e7a74"));
        p.drawText(8,cy+88,width()-16,24,Qt::AlignCenter,sub);
        return;
    }
    auto area=target();
    p.setRenderHint(QPainter::SmoothPixmapTransform,scale<1);
    p.drawImage(area,image);
    if (cross) {
        p.setClipRect(area,Qt::IntersectClip);
        auto center=area.center();
        p.setPen(QPen(QColor("#25d8a2"),1));
        p.drawLine(QPointF(center.x(),area.top()),QPointF(center.x(),area.bottom()));
        p.drawLine(QPointF(area.left(),center.y()),QPointF(area.right(),center.y()));
        p.setBrush(Qt::NoBrush);p.drawEllipse(center,8,8);
    }
}
}

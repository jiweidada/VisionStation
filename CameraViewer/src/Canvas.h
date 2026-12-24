#pragma once
#include <QWidget>
#include <QImage>

namespace viewer {
class Canvas final: public QWidget {
    Q_OBJECT
public:
    explicit Canvas(QWidget* parent=nullptr);
    void setImage(const QImage &frame);
    void clear(const QString &title,const QString &hint);
    void fit();
    void zoomBy(double factor);
    void actualSize();
    void setCross(bool on);
signals:
    void zoomChanged(double value);
    void inspected(const QString &text);
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
private:
    void inspect();
    void clampPan();
    double fitted() const;
    void zoom(double scale,QPointF at);
    QRectF target() const;
    QImage image;
    QString heading,sub;
    double scale=1;
    bool autoFit=true,drag=false,cross=false;
    QPointF pan,mouse{-1,-1};
};
}

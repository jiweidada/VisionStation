#pragma once

#include <QImage>
#include <QWidget>
#include <optional>

class QPushButton;
class QLabel;

// 单张原图与标注共用同一套坐标。切换叠加层时保留视野，切换产品时复位。
class ImageCanvas final : public QWidget {
    Q_OBJECT
public:
    explicit ImageCanvas(QWidget *parent=nullptr);
    void setImage(const QImage &image, bool keepView=false);
    const QImage &image() const { return image_; }
    double scale() const;
    QPointF imageAt(QPointF widgetPoint) const;
    bool fitted() const { return fit_; }
    void fit();
    void actualSize();
    void zoomBy(double factor, QPointF anchor);
    void locate(QPointF pixel);

signals:
    void viewChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    double fitScale() const;
    QPointF center() const { return QPointF(width()*.5, height()*.5); }
    void updateView();
    QImage image_;
    bool fit_=true, dragging_=false;
    double zoom_=1.0;
    QPointF offset_, last_;
};

// 内嵌预览和产品大图使用相同的查看工具。
class ImageViewer final : public QWidget {
    Q_OBJECT
public:
    explicit ImageViewer(QWidget *parent=nullptr);
    void showImage(const QImage &image, bool keepView=false, std::optional<QPointF> target={});
    const QImage &image() const { return canvas_->image(); }
    std::optional<QPointF> target() const { return target_; }

signals:
    void interacted();
protected:
    bool eventFilter(QObject *object,QEvent *event) override;
private:
    ImageCanvas *canvas_;
    std::optional<QPointF> target_;
    QLabel *ratio_;
    QPushButton *locate_;
};

#pragma once

#include <QDialog>
class QLabel;
class QPushButton;
class ImageViewer;

// 非模态大图。通过主窗口切换槽位和图层，不复制检测状态，不启动新的检测。
class ProductDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ProductDialog(QWidget *parent);
    void refresh(const QString &title,const QString &detail,const QString &metrics, int index,int count,
                 const ImageViewer *source, bool original, bool hasMarked, bool keepView);
signals:
    void navigate(int delta);
    void changeLayer(bool original);

private:
    QLabel *title_, *summary_, *position_, *metrics_;
    QPushButton *prev_, *next_, *raw_, *marked_;
    ImageViewer *viewer_;
};

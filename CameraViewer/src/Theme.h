#pragma once
#include <QPushButton>
#include <QLabel>
#include <QComboBox>
#include <QPainter>
namespace viewer {
enum class Glyph { Lens, Search, Plug, Unplug, Refresh, Camera, Play, Stop, Save, Folder,
                   History, Tune, Fit, Plus, Minus, Cross, Image, Check, Undo, Arrow, Expand };
QIcon icon(Glyph glyph, QColor color=QColor("#434b49"));
QIcon logo();
QPushButton *button(const char* id,const QString& text,Glyph glyph,const char* variant="normal");
QLabel *label(const QString& text,const char* role="text");
void theme();
void variant(QWidget *w,const char *style);

class Combo:public QComboBox {
public:
    explicit Combo(QWidget* parent=nullptr);
protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
};
}

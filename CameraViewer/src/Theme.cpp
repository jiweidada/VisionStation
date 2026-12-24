#include "Theme.h"
#include <QApplication>
#include <QStyle>
#include <QListView>
#include <QWheelEvent>
#include <QPainterPath>

namespace viewer {
static void draw(QPainter &p,Glyph g,QColor c) {
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c,1.75,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    auto line=[&](int a,int b,int x,int y){ p.drawLine(a,b,x,y); };
    auto circle=[&](int x,int y,int radius){ p.drawEllipse(QPoint(x,y),radius,radius); };
    auto path=[&](std::initializer_list<QPoint> points){ p.drawPolyline(points.begin(),int(points.size())); };
    switch(g) {
    case Glyph::Lens:
        circle(12,12,10);
        for (int i=0;i<6;++i) {
            p.translate(12,12); p.rotate(60); p.translate(-12,-12);
            p.drawLine(QPointF(2.85,8),QPointF(14.31,8));
        }
        break;
    case Glyph::Search: circle(10,10,7); line(15,15,21,21); break;
    case Glyph::Plug:
        path({{6,9},{6,13},{8,16},{10,17},{14,17},{16,16},{18,13},{18,9}});
        line(4,9,20,9);line(9,3,9,8);line(15,3,15,8);line(12,17,12,22);break;
    case Glyph::Unplug:
        path({{5,9},{5,6},{8,3},{16,3},{19,6},{19,9}});
        line(3,9,21,9);line(3,15,21,15);path({{5,15},{5,18},{8,21},{16,21},{19,18},{19,15}});break;
    case Glyph::Refresh:
        p.drawArc(QRectF(4,4,16,16),32*16,142*16); p.drawArc(QRectF(4,4,16,16),212*16,142*16);
        path({{19,3},{19,8},{14,8}});path({{5,21},{5,16},{10,16}});break;
    case Glyph::Camera:
        path({{3,7},{7,7},{9,4},{15,4},{17,7},{20,7},{22,9},{22,18},{20,20},
              {4,20},{2,18},{2,9},{3,7}});circle(12,13,4);break;
    case Glyph::Play: p.setBrush(c);p.drawPolygon(QPolygon{{6,4},{20,12},{6,20}});break;
    case Glyph::Stop: p.setBrush(c);p.drawRoundedRect(QRectF(5,5,14,14),2,2);break;
    case Glyph::Save:
        line(12,3,12,15);path({{7,10},{12,15},{17,10}});path({{3,15},{3,19},{5,21},{19,21},{21,19},{21,15}});break;
    case Glyph::Folder:
        path({{2,8},{2,6},{4,4},{9,4},{12,7},{20,7},{22,9},{22,18},{20,20},{4,20},{2,18},{2,8}});line(3,10,21,10);break;
    case Glyph::History:
        p.drawArc(QRectF(3,3,18,18),197*16,321*16);
        path({{3,4},{3,10},{9,10}});path({{12,7},{12,12},{16,14}});break;
    case Glyph::Tune:
        for(int i=0;i<3;++i) {
            int y=5+7*i,x=i==1?16:8;
            line(2,y,x-3,y);circle(x,y,2);line(x+3,y,22,y);
        }
        break;
    case Glyph::Cross:circle(12,12,7);line(12,2,12,8);line(12,16,12,22);line(2,12,8,12);line(16,12,22,12);break;
    case Glyph::Fit:
        for (int i=0;i<4;++i) {
            p.translate(12,12);p.rotate(90);p.translate(-12,-12);
            path({{3,9},{3,3},{9,3}});
        }
        p.drawRoundedRect(QRectF(8,9,8,6),1,1);break;
    case Glyph::Plus:line(12,5,12,19);line(5,12,19,12);break;
    case Glyph::Minus:line(5,12,19,12);break;
    case Glyph::Check:path({{4,12},{10,18},{20,6}});break;
    case Glyph::Undo:path({{9,4},{3,10},{9,16}});line(3,10,14,10);p.drawArc(QRectF(10,10,10,10),90*16,-180*16);line(15,20,12,20);break;
    case Glyph::Arrow:path({{6,9},{12,15},{18,9}});break;
    case Glyph::Expand:
        path({{14,4},{20,4},{20,10}});path({{4,14},{4,20},{10,20}});line(20,4,4,20);break;
    case Glyph::Image:
        p.drawRoundedRect(QRectF(3,3,18,18),3,3);
        circle(9,9,2);path({{4,18},{10,13},{14,16},{18,12},{21,15}});break;
    }
}
QIcon icon(Glyph glyph,QColor color) {
    QIcon result;
    for (auto mode:{QIcon::Normal,QIcon::Disabled}) {
        QPixmap pix(56,56);
        pix.fill(Qt::transparent);
        QPainter p(&pix);
        p.scale(56./24,56./24);
        draw(p,glyph,mode==QIcon::Disabled?QColor("#a9b2af"):color);
        p.end();
        result.addPixmap(pix,mode);
    }
    return result;
}
QIcon logo() {
    QPixmap pix(144,144);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient gradient(0,0,130,144);
    gradient.setColorAt(0,QColor("#16ae89"));gradient.setColorAt(1,QColor("#057960"));
    p.setPen(Qt::NoPen);
    p.setBrush(gradient);
    p.drawRoundedRect(pix.rect(),36,36);
    p.translate(18,18);p.scale(4.5,4.5);
    draw(p,Glyph::Lens,Qt::white);
    return QIcon(pix);
}
void variant(QWidget *w,const char *style) {
    if (w->property("kind").toString()==style) return;
    w->setProperty("kind",style);
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}
QPushButton *button(const char* id,const QString& text,Glyph glyph,const char* kind) {
    auto *b=new QPushButton(text);
    b->setObjectName(id);
    b->setProperty("kind",kind);
    b->setIcon(icon(glyph,QString(kind)=="primary" ? Qt::white:QColor("#38433f")));
    b->setIconSize({17,17});
    b->setCursor(Qt::PointingHandCursor);
    b->setMinimumHeight(34);
    b->setAutoDefault(false);
    if (text.isEmpty()) b->setFixedSize(32,32);
    return b;
}
QLabel *label(const QString& text,const char* role) {
    auto *w=new QLabel(text);
    w->setProperty("role",role);
    w->setTextFormat(Qt::PlainText);
    return w;
}
Combo::Combo(QWidget *parent):QComboBox(parent) {
    setView(new QListView);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(34);
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
}
void Combo::paintEvent(QPaintEvent *event) {
    QComboBox::paintEvent(event);
    QPainter p(this);
    p.translate(width()-25,height()/2-8);
    p.scale(16./24,16./24);
    draw(p,Glyph::Arrow,isEnabled()?QColor("#49544f"):QColor("#9da5a2"));
}
void Combo::wheelEvent(QWheelEvent* event) {
    if (hasFocus()) QComboBox::wheelEvent(event);
    else event->ignore();
}
void theme() {
    QApplication::setStyle("Fusion");
    QFont f("Microsoft YaHei UI");
    f.setPixelSize(14);
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias|QFont::NoSubpixelAntialias));
    QApplication::setFont(f);
    qApp->setStyleSheet(R"(
    QWidget { color:#232a28; selection-background-color:#13896d; selection-color:white; }
    QMainWindow, QDialog { background:#f4f6f5; }
    QFrame#header { background:white; border-bottom:1px solid #e1e6e4; }
    QFrame#bottom { background:white; border-top:1px solid #e1e6e4; }
    QFrame[card="true"] { background:white; border:1px solid #dfe5e2; border-radius:15px; }
    QFrame[line="true"] { background:#e8ecea; border:none; }
    QLabel { background:transparent; border:0; }
    QLabel[role="brand"] { font: 650 21px "Segoe UI"; color:#202724; }
    QLabel[role="title"] { font-size:16px; font-weight:650; color:#202522; }
    QLabel[role="caption"] { font-size:12px; color:#747e7a; }
    QLabel[role="unit"] { font-size:12px; color:#636f6a; }
    QLabel[role="muted"] { font-size:13px; color:#68736f; }
    QLabel[role="number"] { font: 600 19px "Segoe UI"; color:#232c28; }
    QLabel[role="sub"] { font-size:14px; font-weight:600; }
    QLabel[role="pill"] { font-size:12px; color:#64716b; background:#f0f3f2; border-radius:12px; padding:1px 10px; }
    QLabel[kind="live"] { color:#05765b; background:#e3f6ee; }
    QLabel[kind="lost"] { color:#ac4925; background:#fff0e8; }
    QLabel[kind="error"] { color:#b3432c; }
    QLabel[kind="ok"] { color:#097558; }
    QPushButton { background:#fff; border:1px solid #d9dfdc; border-radius:8px; padding:0 12px; font-size:13px; font-weight:500; }
    QPushButton:hover { background:#f3f6f5; border-color:#bfcac4; }
    QPushButton:pressed { background:#e6eeea; }
    QPushButton[kind="flat"] { border:1px solid transparent; background:transparent; padding:0 7px; color:#44504c; }
    QPushButton[kind="flat"]:hover { background:#eff3f1; }
    QPushButton[kind="flat"]:checked { background:#def3eb; color:#00795a; }
    QPushButton[kind="primary"] { color:white; background:#087e61; border:1px solid #087e61; font-weight:600; }
    QPushButton[kind="primary"]:hover { background:#056e54; }
    QPushButton[kind="primary"]:pressed { background:#04573f; }
    QPushButton[kind="active"] { color:#096c55; background:#e8f6f0; border-color:#bfe5d5; }
    QPushButton:focus, QComboBox:focus, QDoubleSpinBox:focus { border:1px solid #119674; }
    QPushButton:disabled, QPushButton[kind="primary"]:disabled { background:#f5f7f6; border:1px solid #e7ebe9; color:#96a09c; }
    QPushButton[kind="flat"]:disabled { background:transparent; border-color:transparent; }
    QPushButton::menu-indicator { width:0; }
    QComboBox, QDoubleSpinBox { background:#fff; border:1px solid #dce2df; border-radius:7px; padding:2px 9px; font-size:13px; }
    QComboBox:hover, QDoubleSpinBox:hover { border-color:#aab9b1; }
    QComboBox::drop-down { width:25px; border:none; }
    QComboBox::down-arrow { image:none; }
    QComboBox:disabled, QDoubleSpinBox:disabled { background:#f7f8f8; color:#99a39f; border-color:#e5e9e7; }
    QComboBox#device:disabled, QComboBox#device QLineEdit:disabled { color:#33473f; }
    QComboBox QAbstractItemView, QMenu { background:white; padding:5px; border:1px solid #dce2df; outline:0; }
    QComboBox QAbstractItemView::item, QMenu::item { padding:7px 12px; min-height:21px; border-radius:5px; }
    QComboBox QAbstractItemView::item:selected, QMenu::item:selected { background:#e8f6f0; color:#086c55; }
    QMenu::separator { height:1px; background:#e4e9e6; margin:5px; }
    QSlider {min-height:20px;}
    QSlider::groove:horizontal { height:4px; background:#e7ece9; border-radius:2px; }
    QSlider::sub-page:horizontal {background:#139574; border-radius:2px;}
    QSlider::handle:horizontal { width:12px; margin:-6px 0; background:white; border:2px solid #128a69; border-radius:8px; }
    QSlider::handle:horizontal:disabled { border-color:#c5ceca; }
    QSlider::sub-page:horizontal:disabled { background:#dce2df; }
    QScrollArea,QScrollArea > QWidget > QWidget { border:none; background:white; }
    QScrollBar:vertical { background:transparent; width:7px; }
    QScrollBar::handle:vertical { background:#ccd5d1; min-height:20px; border-radius:3px; }
    QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical { height:0; }
    QToolTip { background:#fff; border:1px solid #d4dcd8; padding:5px; color:#303b37; }
    QPlainTextEdit { font-size:13px; border:1px solid #dce2df; background:white; padding:8px; }
    )");
}
}

#include "Parameters.h"
#include <QGridLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QLocale>
#include <QWheelEvent>
#include <cmath>

namespace viewer {
namespace {
class ValueBox:public QDoubleSpinBox {
public:
    void wheelEvent(QWheelEvent* e) override {e->ignore();}
};
class Track:public QSlider {
public:
    Track():QSlider(Qt::Horizontal) {setRange(0,1000);}
    void wheelEvent(QWheelEvent* e) override {e->ignore();}
};
QDoubleSpinBox *box(const char *id,int digits=0,const QString& suffix={}) {
    auto *v=new ValueBox;
    v->setObjectName(id);
    v->setDecimals(digits);v->setSuffix(suffix);
    v->setButtonSymbols(QAbstractSpinBox::NoButtons);
    v->setAlignment(Qt::AlignRight);
    v->setRange(0,10000000);v->setMinimumHeight(33);
    v->setKeyboardTracking(true);
    v->setFocusPolicy(Qt::StrongFocus);
    v->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    v->setMinimumWidth(70);
    return v;
}
QFrame* line() {
    auto* f=new QFrame;f->setProperty("line",true);f->setFixedHeight(1);return f;
}
QString number(double value) {
    auto s=QLocale(QLocale::English).toString(value,'f',2);
    if (s.endsWith(".00")) s.chop(3);
    else if (s.endsWith("0")) s.chop(1);
    return s;
}
}
Parameters::Parameters() {
    setProperty("card",true);
    setObjectName("parameters");
    auto *root=new QVBoxLayout(this);
    root->setContentsMargins(1,1,1,1);root->setSpacing(0);
    auto* head=new QHBoxLayout;
    head->setContentsMargins(19,12,13,11);head->setSpacing(9);
    auto *pic=label("");pic->setPixmap(icon(Glyph::Tune).pixmap(19,19));head->addWidget(pic);
    head->addWidget(label("相机参数","title"));head->addStretch();
    reload=button("refresh","读回",Glyph::Refresh,"flat");
    reload->setToolTip("从相机重新读取参数，放弃未应用的编辑");
    head->addWidget(reload);
    root->addLayout(head);root->addWidget(line());
    auto *scroll=new QScrollArea;
    scroll->setWidgetResizable(true);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor=new QWidget;
    auto* body=new QVBoxLayout(editor);
    body->setContentsMargins(19,15,19,15);body->setSpacing(13);
    auto addSlider=[&](const QString& title,QDoubleSpinBox *v,QSlider *s,QLabel *limits,bool log){
        auto* pair=new QVBoxLayout;pair->setSpacing(5);
        auto* row=new QHBoxLayout;
        row->addWidget(label(title,"sub"));row->addStretch();
        v->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
        v->setFixedWidth(141);row->addWidget(v);
        pair->addLayout(row);pair->addWidget(s);pair->addWidget(limits);
        body->addLayout(pair);
        connect(s,&QSlider::valueChanged,this,[=](int x){
            if (loading) return;
            double lo=v->minimum(),hi=v->maximum(),u=x/1000.;
            double value=log && lo>0?lo*std::pow(hi/lo,u):lo+(hi-lo)*u;
            v->setValue(lo+std::round((value-lo)/v->singleStep())*v->singleStep());
        });
    };
    exposure=box("exposure",0,"  µs"); gain=box("gain",1,"  dB");
    exposureSlide=new Track;gainSlide=new Track;
    exposureSlide->setObjectName("exposureSlider");gainSlide->setObjectName("gainSlider");
    exposureRange=label("由设备提供","caption");gainRange=label("由设备提供","caption");
    addSlider("曝光时间",exposure,exposureSlide,exposureRange,true);
    addSlider("增益",gain,gainSlide,gainRange,false);
    fps=box("fps",3,"  FPS");fps->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);fps->setFixedWidth(141);
    formats=new Combo;formats->setObjectName("format");formats->setFixedWidth(141);
    auto addField=[&](const QString& title,QWidget* w) {
        auto* row=new QHBoxLayout;row->addWidget(label(title,"sub"));row->addStretch();row->addWidget(w);
        body->addLayout(row);
    };
    addField("目标帧率",fps);
    addField("像素格式",formats);
    body->addWidget(line());
    auto* headRoi=new QHBoxLayout;
    headRoi->addWidget(label("取图区域","sub"));headRoi->addWidget(label("ROI","caption"));headRoi->addStretch();
    auto *full=button("full","全幅",Glyph::Expand,"flat");headRoi->addWidget(full);
    body->addLayout(headRoi);
    auto *grid=new QGridLayout;
    grid->setHorizontalSpacing(13);grid->setVerticalSpacing(7);
    widthBox=box("roiWidth");heightBox=box("roiHeight");xBox=box("offsetX");yBox=box("offsetY");
    QStringList fields{"宽度  px","高度  px","偏移 X  px","偏移 Y  px"};
    int i=0;
    for (auto *v:{widthBox,heightBox,xBox,yBox}) {
        grid->addWidget(label(fields[i],"unit"),(i/2)*2,i%2);
        grid->addWidget(v,(i/2)*2+1,i%2);++i;
    }
    body->addLayout(grid);
    sensor=label("","caption");body->addWidget(sensor);body->addStretch();
    scroll->setWidget(editor);
    root->addWidget(scroll,1);root->addWidget(line());
    auto* buttons=new QHBoxLayout;
    buttons->setContentsMargins(17,14,17,14);buttons->setSpacing(10);
    revert=button("revert","还原",Glyph::Undo);
    commit=button("apply","应用参数",Glyph::Check,"primary");
    revert->setMinimumHeight(37);commit->setMinimumHeight(37);
    commit->setToolTip("预览中应用会先停流，写入并回读参数后继续预览");
    buttons->addWidget(revert);buttons->addWidget(commit,1);root->addLayout(buttons);
    connect(reload,&QPushButton::clicked,this,&Parameters::refresh);
    connect(full,&QPushButton::clicked,this,[this]{
        xBox->setValue(0);yBox->setValue(0);
        widthBox->setValue(caps.sensorWidth);heightBox->setValue(caps.sensorHeight);
    });
    connect(revert,&QPushButton::clicked,this,[this]{showSettings(caps,actual);});
    connect(commit,&QPushButton::clicked,this,[this]{
        auto p=requested();
        if (p.x+p.width>caps.sensorWidth || p.y+p.height>caps.sensorHeight ||
            p.x%caps.xStep || p.y%caps.yStep || p.width%caps.widthStep || p.height%caps.heightStep) {
            emit invalid("取图区域超出传感器或未对齐，请检查宽高、偏移和步长");
            return;
        }
        emit apply(p);
    });
    for (auto *v:{exposure,gain,fps,widthBox,heightBox,xBox,yBox})
        connect(v,&QDoubleSpinBox::valueChanged,this,[this]{ if (!loading) sync(); });
    connect(formats,&QComboBox::currentIndexChanged,this,[this]{if (!loading) updateActions();});
    clear();
}
void Parameters::clear() {
    loading=true;allow(false);caps={};actual={};
    formats->clear();formats->setPlaceholderText("—");
    for (auto *v:{exposure,gain,fps,widthBox,heightBox,xBox,yBox}) {
        v->setMinimum(0);v->setSpecialValueText("—");v->setValue(0);
    }
    exposureSlide->setValue(0);gainSlide->setValue(0);
    gainRange->setText("连接后读取范围");exposureRange->setText("连接后读取范围");
    sensor->setText("传感器尺寸  —");
    loading=false;
}
void Parameters::allow(bool on) {
    allowed=on;
    editor->setEnabled(on);reload->setEnabled(on);updateActions();
}
void Parameters::showSettings(const CameraCapabilities& limits,const CameraParameters& p) {
    loading=true;
    actual=p;caps=limits;
    auto set=[](QDoubleSpinBox* v,double min,double max,double step,double value){
        v->setSpecialValueText({});v->setRange(min,max);v->setSingleStep(step>0?step:1);
        v->setValue(value);
    };
    auto e=caps.exposureUs,g=caps.gainDb;
    set(exposure,e.min,e.max,e.increment,p.exposureUs);
    exposureRange->setText(QString("%1 – %2 µs").arg(number(e.min),number(e.max)));
    gain->setEnabled(caps.gainInDb);gainSlide->setEnabled(caps.gainInDb);
    if (caps.gainInDb) {
        set(gain,g.min,g.max,g.increment,p.gainDb);
        gainRange->setText(QString("%1 – %2 dB    ·    步长 %3 dB").arg(number(g.min),number(g.max),number(g.increment)));
    } else {
        gain->setValue(gain->minimum());gain->setSpecialValueText("—");gainRange->setText("设备未提供增益单位");
    }
    set(fps,caps.fps.min,std::max(p.fps,caps.fps.max),0.1,p.fps);
    fps->setToolTip(QString("范围 %1 – %2 FPS").arg(number(caps.fps.min),number(caps.fps.max)));
    set(widthBox,caps.widthStep,caps.sensorWidth,caps.widthStep,p.width);
    set(heightBox,caps.heightStep,caps.sensorHeight,caps.heightStep,p.height);
    set(xBox,0,caps.sensorWidth-caps.widthStep,caps.xStep,p.x);
    set(yBox,0,caps.sensorHeight-caps.heightStep,caps.yStep,p.y);
    sensor->setText(QString("传感器 %1 × %2    ·    步长 %3 × %4 px").arg(caps.sensorWidth)
                    .arg(caps.sensorHeight).arg(caps.widthStep).arg(caps.heightStep));
    formats->clear();
    for (uint32_t i=0;i<caps.formatCount;++i)
        formats->addItem(QString::fromUtf8(caps.formats[i].name),caps.formats[i].code);
    formats->setCurrentIndex(formats->findData(p.pixelFormat));
    loading=false;sync();
}
CameraParameters Parameters::requested() const {
    auto p=actual;
    p.exposureUs=exposure->value();
    if (caps.gainInDb) p.gainDb=gain->value();
    if (std::abs(fps->value()-actual.fps)>0.00050001) p.fps=fps->value();
    p.pixelFormat=formats->currentData().toUInt();
    p.width=uint32_t(widthBox->value());p.height=uint32_t(heightBox->value());
    p.x=uint32_t(xBox->value());p.y=uint32_t(yBox->value());
    return p;
}
bool Parameters::dirty() const {
    if (!caps.sensorWidth) return false;
    auto p=requested();
    return p.exposureUs!=actual.exposureUs || (caps.gainInDb && std::abs(p.gainDb-actual.gainDb)>1e-5)
       || p.fps!=actual.fps || p.pixelFormat!=actual.pixelFormat ||
        p.width!=actual.width || p.height!=actual.height || p.x!=actual.x || p.y!=actual.y;
}
void Parameters::updateActions() {
    bool yes=allowed && dirty();
    revert->setEnabled(yes);commit->setEnabled(yes);
}
void Parameters::sync() {
    loading=true;
    auto set=[](QDoubleSpinBox* v,QSlider* s,bool log) {
        double lo=v->minimum(),hi=v->maximum(),x=v->value();
        auto pos=hi<=lo ? 0 : log && lo>0 ? std::log(x/lo)/std::log(hi/lo):(x-lo)/(hi-lo);
        s->setValue(qRound(1000*pos));
    };
    set(exposure,exposureSlide,true);set(gain,gainSlide,false);
    loading=false;updateActions();
}
}

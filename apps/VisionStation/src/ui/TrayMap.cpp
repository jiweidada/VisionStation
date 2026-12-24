#include "TrayMap.h"
#include "Theme.h"
#include "database/SourceEvidence.h"
#include <QtWidgets>
#include <algorithm>

using vision::Verdict;

namespace {
// 和 Webots 载盘的 slot / row / column 一致，按行从左到右编号。
int columnsFor(vision::Product product) {
    switch (product) {
    case vision::Product::Pico: return 1;
    case vision::Product::Charger: return 2;
    case vision::Product::Soic16:
    case vision::Product::Lqfp48: return 4;
    default: return 1;
    }
}

QString stateText(Verdict v) {
    switch (v) {
    case Verdict::Ok: return "OK";
    case Verdict::Ng: return "NG";
    case Verdict::Error: return "异常";
    default: return "—";
    }
}
}

class SlotTile final : public QAbstractButton {
public:
    explicit SlotTile(const vision::FrameRecord &frame) : verdict(frame.verdict),
        number(QString("%1").arg(frame.slot,2,10,QChar('0'))), state(stateText(verdict)) {
        setObjectName("slot_"+number);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        const QString detail=verdict==Verdict::Pending ? "" : QString::fromStdString(
                verdict==Verdict::Error ? frame.error : frame.result.summary());
        const auto description=QString("槽 %1   %2   %3").arg(number,state,detail);
        setAccessibleName(description);
        setToolTip(description+"\n点击查看大图");
    }

    QSize sizeHint() const override { return {66,66}; }
    QSize minimumSizeHint() const override { return {36,30}; }
    Verdict verdict;
    QString number,state;
    QImage image;
    bool selected=false, unavailable=false, changed=false;

protected:
    void paintEvent(QPaintEvent *) override {
        const bool ng=verdict==Verdict::Ng, error=verdict==Verdict::Error;
        const bool ok=verdict==Verdict::Ok;
        const QColor tint(ng ? stationui::negative : error ? stationui::warning :
                          ok ? stationui::positive : stationui::ink);
        const QColor surface(ng ? "#fff1f3" : error ? "#fff5e2" : ok ? "#eaf7f0" : "#efefef");
        const QColor edge(ng ? "#efb1bc" : error ? "#eac689" : "#dfdfdf");
        const auto bounds=QRectF(rect()).adjusted(1,1,-1,-1);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush((selected || ng || error) ? surface : QColor(Qt::white));
        p.setPen(QPen((selected || underMouse() || hasFocus()) ? tint : edge,selected ? 2. : 1.));
        p.drawRoundedRect(bounds,7,7);

        const int caption=height()<50 ? 14 : 18;
        QRect area=rect().adjusted(4,4,-4,-caption);
        if (!image.isNull()) {
            QRect box(QPoint(),image.size().scaled(area.size(),Qt::KeepAspectRatio));
            box.moveCenter(area.center());
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(box,image);
        } else {
            p.setPen(QColor(changed ? stationui::warning : "#666666"));
            auto font=p.font();font.setPixelSize(11);p.setFont(font);
            p.drawText(area,Qt::AlignCenter,changed ? "已换图" : unavailable ? "无图" : "…");
        }
        const auto bar=QRect(4,height()-caption-1,width()-8,caption);
        auto f=p.font();
        f.setPixelSize(width()<58 || height()<50 ? 10 : 12);
        f.setBold(true);
        p.setFont(f);
        p.setPen(tint);
        p.drawText(bar,Qt::AlignCenter,number+" "+state);
    }
    void enterEvent(QEnterEvent *e) override { QAbstractButton::enterEvent(e); update(); }
    void leaveEvent(QEvent *e) override { QAbstractButton::leaveEvent(e); update(); }
};

TrayMap::TrayMap(QWidget *parent) : QWidget(parent) {
    setObjectName("trayMap");
    setAttribute(Qt::WA_StyledBackground,true);
    setStyleSheet("QWidget#trayMap{background:#fafafa;border-right:1px solid #e5e5e5;}"
                  "QWidget#trayMap QLabel{color:#5d5d5d;font-size:12px;}");
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    setMinimumWidth(192);
    decoder_.setMaxThreadCount(2);
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(9,6,10,7);
    layout->setSpacing(5);
    auto *heading=new QHBoxLayout;
    caption_=new QLabel("载盘总览");
    heading->addWidget(caption_);
    heading->addStretch();
    summary_=new QLabel;
    heading->addWidget(summary_);
    layout->addLayout(heading);
    grid_=new QGridLayout;
    grid_->setSpacing(4);
    layout->addLayout(grid_,1);
    auto *hint=new QLabel("点击槽位查看大图");
    hint->setAlignment(Qt::AlignCenter);
    layout->addWidget(hint);
}

TrayMap::~TrayMap() {
    decoder_.clear();
    decoder_.waitForDone();
}

void TrayMap::resetGrid() {
    ++generation_;
    decoder_.clear();
    current_=-1;
    qDeleteAll(tiles_);
    tiles_.clear();
}

void TrayMap::clearBatch() {
    resetGrid();
    cache_.clear();
    summary_->clear();
    caption_->setText("载盘总览");
}

void TrayMap::load(vision::Product product,const vision::TaskRecord &tray) {
    resetGrid();
    const int cols=columnsFor(product), n=int(tray.frames.size());
    caption_->setText(QString("载盘总览   %1 × %2").arg((n+cols-1)/cols).arg(cols));
    summary_->setText(tray.verdict==Verdict::Error ? "异常" :
                      tray.verdict==Verdict::Pending ? "待检" :
                      tray.rejected.empty() ? "全部 OK" : QString("%1 NG").arg(tray.rejected.size()));
    summary_->setStyleSheet(QString("font-weight:600;color:%1").arg(
        tray.verdict==Verdict::Error ? stationui::warning : tray.verdict==Verdict::Pending ? stationui::ink :
        tray.rejected.empty() ? stationui::positive : stationui::negative));
    for (int i=0;i<n;++i) {
        const auto &frame=tray.frames[i];
        auto *tile=new SlotTile(frame);
        tiles_.append(tile);
        grid_->addWidget(tile,(frame.slot-1)/cols,(frame.slot-1)%cols);
        connect(tile,&QAbstractButton::clicked,this,[this,i]{emit activated(i);});
        thumbnail(frame,i);
    }
}

void TrayMap::select(int index) {
    if (index<0 || index>=count()) return;
    if (current_>=0) {
        tiles_[current_]->selected=false;
        tiles_[current_]->update();
    }
    current_=index;
    tiles_[index]->selected=true;
    tiles_[index]->update();
}

bool TrayMap::loaded(int index) const {
    return index>=0 && index<count() && !tiles_[index]->image.isNull();
}

Verdict TrayMap::verdict(int index) const {
    return index>=0 && index<count() ? tiles_[index]->verdict : Verdict::Pending;
}

void TrayMap::thumbnail(const vision::FrameRecord &frame, int index) {
    const auto path=QString::fromStdWString(frame.input.wstring());
    const auto digest=QString::fromStdString(frame.source.sha256);
    const auto *cached=digest.isEmpty() ? nullptr : cache_.object(digest);
    // 每次切盘都先核对当前文件。缓存只省去解码，不跳过校验，待检预览也不会污染缓存。
    decoder_.start([this,path,index,digest,prior=cached ? *cached : QImage{},id=generation_]{
        QFile file(path);
        QImage image;
        bool changed=false;
        if (file.open(QIODevice::ReadOnly)) {
            QBuffer data;
            data.setData(file.readAll());
            changed=!digest.isEmpty() && station::sourceDigest(data.data())!=digest;
            if (!changed && !prior.isNull()) {
                image=prior;
            } else if (!changed && data.open(QIODevice::ReadOnly)) {
                QImageReader reader(&data);
                const auto size=reader.size();
                if (size.isValid()) reader.setScaledSize(size.scaled(272,184,Qt::KeepAspectRatio));
                image=reader.read();
            }
        }
        QMetaObject::invokeMethod(this,[this,id,index,digest,image,changed]{
            if (id!=generation_) return;
            auto *tile=tiles_[index];
            tile->image=image;
            tile->unavailable=image.isNull();
            tile->changed=changed;
            if (changed) {
                tile->setToolTip("原图内容已改变，已隐藏当前文件");
                tile->setAccessibleDescription(tile->toolTip());
            }
            tile->update();
            if (!image.isNull() && !digest.isEmpty() && !cache_.contains(digest))
                cache_.insert(digest,new QImage(image),int(image.sizeInBytes()/1024)+1);
        },Qt::QueuedConnection);
    });
}

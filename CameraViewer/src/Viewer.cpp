#include "Viewer.h"
#include <QCloseEvent>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDialog>
#include <QFileDialog>
#include <QLineEdit>
#include <QMenu>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent>
#include <QApplication>

namespace viewer {
namespace {
QFrame *divider(bool horizontal=false) {
    auto* f=new QFrame;f->setProperty("line",true);
    if (horizontal) f->setFixedHeight(1);else f->setFixedWidth(1);
    return f;
}
QString display(const DeviceInfo &id) {
    return QString("%1   ·   %2").arg(QString::fromUtf8(id.model),QString::fromUtf8(id.address));
}
bool background(Op op) {return op==Op::Read || op==Op::Check;}
}
Viewer::Viewer(QString directory,QWidget* parent):QMainWindow(parent),folder(std::move(directory)) {
    setWindowTitle("CameraViewer  ·  工业相机调试");
    setMinimumSize(995,636);
    resize(1320,846);
    if (folder.isEmpty()) {
        auto base=QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (base.isEmpty()) base=QDir::homePath();
        folder=QSettings().value("saveDirectory",QDir(base).filePath("CameraViewer")).toString();
    }
    auto *central=new QWidget;
    setCentralWidget(central);
    auto *root=new QVBoxLayout(central);
    root->setContentsMargins(0,0,0,0);root->setSpacing(0);
    header(root);
    auto *body=new QHBoxLayout;
    body->setContentsMargins(17,16,17,15);body->setSpacing(15);
    body->addWidget(previewPanel(),1);
    params=new Parameters;
    params->setFixedWidth(323);
    body->addWidget(params);
    root->addLayout(body,1);
    bottom(root);

    worker=new CameraWorker;
    worker->moveToThread(&thread);
    connect(&thread,&QThread::finished,worker,&QObject::deleteLater);
    connect(worker,&CameraWorker::completed,this,&Viewer::completed,Qt::QueuedConnection);
    thread.start();
    next.setSingleShot(true);
    connect(&next,&QTimer::timeout,this,[this]{
        if (closing || running) return;
        if (current==Mode::Lost) {
            Command job(Op::Recover);
            job.resume=wasStreaming;
            ++retries;
            start(job);
        } else if (current==Mode::Streaming) start(Command(Op::Read));
        else if (current==Mode::Idle) start(Command(Op::Check));
    });
    connect(scan,&QPushButton::clicked,this,&Viewer::search);
    connect(device,&QComboBox::editTextChanged,this,[this]{ controls(); });
    connect(device->lineEdit(),&QLineEdit::returnPressed,this,[this]{ if (link->isEnabled()) select(); });
    connect(link,&QPushButton::clicked,this,&Viewer::select);
    connect(recover,&QPushButton::clicked,this,[this]{
        Command job(Op::Recover);job.resume=wasStreaming;retries=0;start(job);
    });
    connect(stream,&QPushButton::clicked,this,[this]{
        start(Command(current==Mode::Streaming?Op::Stop:Op::Preview));
    });
    connect(trigger,&QPushButton::clicked,this,[this]{start(Command(Op::Trigger));});
    connect(store,&QPushButton::clicked,this,&Viewer::save);
    connect(new QShortcut(QKeySequence::Save,this),&QShortcut::activated,this,&Viewer::save);
    connect(&writer,&QFutureWatcher<SaveResult>::finished,this,[this]{
        auto result=writer.result();
        if (result.error.isEmpty()) {
            lastFolder=result.directory;
            message("已保存 PNG、原始数据和帧参数    "+QFileInfo(lastFolder).fileName(),false,lastFolder);
        } else message(result.error,true);
        controls();
        if (closing) finish();
    });
    connect(params,&Parameters::refresh,this,[this]{start(Command(Op::Refresh));});
    connect(params,&Parameters::apply,this,[this](const CameraParameters& p){
        Command job(Op::Apply);job.parameters=p;start(job);
    });
    connect(params,&Parameters::invalid,this,[this](const QString &msg){message(msg,true);});
    resetImage("等待连接相机","选择设备或输入 IPv4 地址，然后点击连接");
    controls();
    QTimer::singleShot(0,this,&Viewer::search);
}
Viewer::~Viewer() {
    next.stop();
    thread.quit();
    thread.wait();
    writer.waitForFinished();
}

void Viewer::header(QVBoxLayout *root) {
    auto* top=new QFrame;top->setObjectName("header");
    auto* row=new QHBoxLayout(top);row->setContentsMargins(21,15,18,15);row->setSpacing(10);
    auto* mark=label("");mark->setPixmap(logo().pixmap(36,36));
    row->addWidget(mark);row->addWidget(label("CameraViewer","brand"));
    row->addSpacing(10);auto* split=divider();split->setFixedHeight(26);row->addWidget(split);row->addSpacing(9);
    device=new Combo;
    device->setObjectName("device");device->setEditable(true);
    device->setInsertPolicy(QComboBox::NoInsert);
    device->setMinimumWidth(235);device->setMaximumWidth(360);
    device->setMinimumHeight(36);
    device->lineEdit()->setPlaceholderText("选择设备或输入 IPv4 地址");
    device->lineEdit()->setClearButtonEnabled(true);
    device->lineEdit()->setMaxLength(96);
    device->setCompleter(nullptr);
    row->addWidget(device,3);
    scan=button("search","搜索",Glyph::Search);
    scan->setToolTip("在本机搜索相机，可直接输入 IP 后点击连接");
    link=button("link","连接",Glyph::Plug,"primary");
    recover=button("recover","重连",Glyph::Refresh,"primary");
    for (auto *b:{scan,link,recover}) { b->setMinimumHeight(36); row->addWidget(b); }
    row->addStretch(1);
    folderButton=button("folder","保存目录",Glyph::Folder,"flat");
    folderButton->setToolTip(QDir::toNativeSeparators(folder));
    connect(folderButton,&QPushButton::clicked,this,&Viewer::storageMenu);
    row->addWidget(folderButton);
    auto* log=button("history","操作记录",Glyph::History,"flat");
    connect(log,&QPushButton::clicked,this,&Viewer::history);
    row->addWidget(log);
    root->addWidget(top);
}
QWidget* Viewer::previewPanel() {
    auto* card=new QFrame;
    card->setProperty("card",true);
    auto* root=new QVBoxLayout(card);
    root->setContentsMargins(16,14,16,15);root->setSpacing(12);
    auto* toolbar=new QHBoxLayout;toolbar->setSpacing(9);
    toolbar->addWidget(label("图像预览","title"));
    status=label("未连接","pill");
    status->setObjectName("status");
    status->setFixedHeight(25);
    status->setAlignment(Qt::AlignCenter);
    toolbar->addWidget(status);toolbar->addStretch();
    stream=button("stream","开始预览",Glyph::Play,"primary");
    trigger=button("trigger","触发拍照",Glyph::Camera);
    store=button("save","保存图像",Glyph::Save);
    store->setToolTip("保存当前帧的 PNG、RAW 和参数文件  (Ctrl+S)");
    for (auto *b:{stream,trigger,store}) toolbar->addWidget(b);
    root->addLayout(toolbar);
    canvas=new Canvas;
    root->addWidget(canvas,1);

    auto* row=new QHBoxLayout;row->setSpacing(4);
    position=label("","muted");position->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    row->addWidget(position,1);
    auto tool=[&](const char* id,Glyph g,const QString& tip) {
        auto b=button(id,"",g,"flat");
        b->setToolTip(tip);b->setAccessibleName(tip);
        tools.append(b);row->addWidget(b);return b;
    };
    auto* cross=tool("cross",Glyph::Cross,"显示中心十字线");
    cross->setCheckable(true);
    connect(cross,&QPushButton::toggled,canvas,&Canvas::setCross);
    auto *split=divider();split->setFixedHeight(18);row->addWidget(split);
    auto* minus=tool("zoomOut",Glyph::Minus,"缩小");
    percent=label("—","unit");percent->setObjectName("percent");percent->setFixedWidth(55);percent->setAlignment(Qt::AlignCenter);
    row->addWidget(percent);
    auto* plus=tool("zoomIn",Glyph::Plus,"放大");
    auto* one=new QPushButton("1:1");one->setObjectName("actual");one->setProperty("kind","flat");
    one->setFixedSize(38,32);one->setCursor(Qt::PointingHandCursor);one->setToolTip("原始大小");
    row->addWidget(one);tools.append(one);
    auto* fit=tool("fit",Glyph::Fit,"适应窗口，也可以双击画面");
    connect(minus,&QPushButton::clicked,this,[this]{canvas->zoomBy(0.8);});
    connect(plus,&QPushButton::clicked,this,[this]{canvas->zoomBy(1.25);});
    connect(one,&QPushButton::clicked,canvas,&Canvas::actualSize);
    connect(fit,&QPushButton::clicked,canvas,&Canvas::fit);
    connect(canvas,&Canvas::zoomChanged,this,[this](double z){
        percent->setText(z>0?QString::number(z*100,'f',z<0.1?1:0)+"%":"—");
    });
    connect(canvas,&Canvas::inspected,this,[this](const QString& str) {
        if (!str.isEmpty()) position->setText(str);
        else if (last.raw) position->setText(QString("%1    ·    帧号 %2    ·    会话 %3")
                .arg(last.format).arg(last.raw->frameId).arg(last.raw->sessionId));
        else position->setText("滚轮缩放  ·  拖动平移  ·  双击适应窗口");
    });
    root->addLayout(row);
    root->addWidget(divider(true));
    auto* strip=new QHBoxLayout;
    strip->setContentsMargins(5,0,5,0);strip->setSpacing(14);
    auto metric=[&](const char* id,const QString& title,int stretch=2){
        auto *pair=new QVBoxLayout;pair->setSpacing(2);
        pair->addWidget(label(title,"caption"));
        auto* value=label("—","number");value->setObjectName(id);
        pair->addWidget(value);
        if (strip->count()) {auto* div=divider();div->setFixedHeight(33);strip->addWidget(div);}
        strip->addLayout(pair,stretch);
        return value;
    };
    metadata=metric("resolution","图像尺寸  /  px",3);
    fps=metric("rate","实际帧率  /  FPS");
    received=metric("received","已收帧数");missed=metric("missing","丢包数");timeouts=metric("timeout","超时次数");
    root->addLayout(strip);
    return card;
}
void Viewer::bottom(QVBoxLayout *root) {
    auto* bar=new QFrame;bar->setObjectName("bottom");
    auto* row=new QHBoxLayout(bar);
    row->setContentsMargins(22,9,22,10);row->setSpacing(12);
    noticeTime=label("","caption");noticeTime->setMinimumWidth(55);
    notice=label("","muted");notice->setObjectName("notice");
    notice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    serial=label("SN  —","unit");serial->setObjectName("serial");serial->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row->addWidget(noticeTime);row->addWidget(notice,1);row->addWidget(serial);row->addSpacing(8);
    row->addWidget(label(QString("Camera SDK  %1").arg(vsc_version()),"caption"));
    root->addWidget(bar);
}

bool Viewer::busy() const { return pending || (running && !background(*running)); }
QString Viewer::selectedAddress() const {
    auto text=device->currentText().trimmed();
    int i=device->currentIndex();
    if (i>=0 && size_t(i)<devices.size() && text==display(devices[size_t(i)])) return {};
    return text;
}
void Viewer::search() {
    if (closing || busy() || current!=Mode::Offline) return;
    start(Command(Op::Search));
}
void Viewer::select() {
    if (busy() || closing) return;
    if (current!=Mode::Offline) {start(Command(Op::Close));return;}
    if (device->currentText().trimmed().isEmpty()) {search();return;}
    Command job(Op::Open);
    job.address=selectedAddress();
    if (job.address.isEmpty()) job.device=devices.at(size_t(device->currentIndex()));
    start(job);
}

void Viewer::start(Command job) {
    next.stop();
    if (running) {
        if (background(*running) && !pending) {pending=job;controls();}
        return;
    }
    if (closing && job.op!=Op::Close) return;
    running=job.op;
    if (!background(job.op)) {
        if (job.op==Op::Trigger)
            resetImage("等待软件触发图像","本次拍照只发送一次触发命令");
        controls();
    }
    QMetaObject::invokeMethod(worker,[w=worker,job]{w->execute(job);},Qt::QueuedConnection);
}
void Viewer::completed(const Reply& r) {
    running.reset();
    if (closing) {
        if (r.op!=Op::Close) start(Command(Op::Close));
        else {current=Mode::Offline;finish();}
        return;
    }
    auto before=current;
    current=r.mode;
    caps=r.caps;
    if (r.mode!=Mode::Offline) {
        stats(r.stats);
        serial->setText(QString("SN  %1").arg(QString::fromUtf8(r.device.serial)));
    }
    if (current!=Mode::Streaming) {
        fpsClock.invalidate();frameCount=0;fps->setText("—");
    }
    if (r.status!=VSC_OK) {
        if (current==Mode::Lost) {
            if (before!=Mode::Lost) {
                wasStreaming=before==Mode::Streaming && r.op!=Op::Stop &&
                             (!pending || pending->op!=Op::Stop);
                retries=0;
                resetImage("相机连接已中断",wasStreaming?"正在等待原设备恢复，恢复后将继续预览":"请确认设备在线，点击重连");
                message("相机连接已中断，未发送任何补拍命令",true,r.detail);
            }
            if (r.op==Op::Recover) {
                if (r.status!=VSC_DISCONNECTED || retries>=12) {
                    retries=12;
                    resetImage("重连已停止","请核对设备地址和序列号，再点击重连");
                    message(describe(r.status),true,r.detail);
                } else if (!wasStreaming || !retries) message("原设备尚未恢复，请稍后重试",true,r.detail);
            }
            if (pending && pending->op!=Op::Close) pending.reset();
        } else {
            if (r.op==Op::Trigger) resetImage("本次拍照未取得图像","请检查相机状态，再次拍照需要手动触发");
            if (r.op==Op::Apply && current!=Mode::Offline)
                params->showSettings(r.caps,r.settings);
            if (r.op==Op::Read) resetImage("预览暂时没有新图","请检查设备状态和帧率设置");
            QString reason=describe(r.status);
            if (r.op==Op::Apply) reason+="，已读回设备当前值";
            message(reason,true,r.detail);
        }
    } else {
        switch(r.op) {
        case Op::Search: {
            QString preferred=device->currentText();
            devices=r.devices;
            QSignalBlocker lock(device);
            device->clear();
            for (const auto& id:devices) {
                auto name=display(id);
                device->addItem(name);
                device->setItemData(device->count()-1,QString("序列号  %1").arg(id.serial),Qt::ToolTipRole);
            }
            if (!devices.empty()) {
                device->setCurrentIndex(std::max(0,device->findText(preferred)));
                resetImage("选择相机并连接","连接后可实时预览、调节参数或触发拍照");
                message(QString("发现 %1 台相机，请选择设备后连接").arg(devices.size()));
            } else {
                device->setEditText({});
                resetImage("未发现相机","请启动 Webots 虚拟相机并重新搜索，或直接输入设备 IP");
                message("未发现本机相机，请检查相机服务是否已启动");
            }
            break;
        }
        case Op::Recover:
        case Op::Open: {
            if (r.op==Op::Open) {
                device->setEditText(display(r.device));
                device->setToolTip(QString("厂商  %1\n型号  %2\n序列号  %3\n地址  %4")
                    .arg(r.device.vendor,r.device.model,r.device.serial,r.device.address));
                for (auto *value:{received,missed,timeouts}) variant(value,"");
            }
            retries=0;
            wasStreaming=false;
            params->showSettings(r.caps,r.settings);
            resetImage(current==Mode::Streaming?"正在恢复预览":"相机已连接",
                current==Mode::Streaming?"等待新会话的第一帧图像":"点击开始预览，或使用软件触发拍摄一张图像");
            message(r.op==Op::Open?QString("已连接 %1").arg(r.device.model):
                    "原相机已恢复连接，设备参数已读回");
            break;
        }
        case Op::Close:
            params->clear();serial->setText("SN  —");device->setToolTip({});
            retries=0;wasStreaming=false;
            for (auto* value:{received,missed,timeouts}) {value->setText("—");variant(value,"");}
            resetImage("已断开相机","重新连接后可以开始预览或触发拍照");
            message("已释放相机控制权");
            break;
        case Op::Preview:
            resetImage("正在启动预览","等待第一帧图像");message("已开始实时预览");
            break;
        case Op::Read:
        case Op::Trigger:
            showFrame(r.frame);
            if (r.op==Op::Trigger) message(QString("拍照成功    帧号 %1    ·    %2 × %3    ·    点击保存图像写入磁盘")
                .arg(r.frame.raw->frameId).arg(r.frame.raw->width).arg(r.frame.raw->height));
            break;
        case Op::Stop: message("预览已停止，保留最后一帧供查看或保存");break;
        case Op::Refresh:
        case Op::Apply: {
            params->showSettings(r.caps,r.settings);
            if (r.op==Op::Apply) {
                resetImage(current==Mode::Streaming?"正在更新预览":"参数已生效","后续图像将采用新的相机参数");
                fpsClock.invalidate();frameCount=0;fps->setText("—");
            }
            const auto& p=r.settings;
            auto gain=r.caps.gainInDb?QString("    ·    %1 dB").arg(p.gainDb):QString();
            message(QString("%1    %2 µs%3    ·    %4 × %5    ·    %6")
                    .arg(r.op==Op::Apply?"参数已应用":"已读回参数").arg(p.exposureUs).arg(gain)
                    .arg(p.width).arg(p.height).arg(pixelName(r.caps,p.pixelFormat)));
            break;
        }
        case Op::Check: break;
        }
    }
    if (pending) {
        auto job=*pending;pending.reset();
        start(job);return;
    }
    if (!background(r.op) || before!=current || r.status!=VSC_OK) controls();
    schedule();
}
void Viewer::schedule() {
    if (closing || running) return;
    if (current==Mode::Streaming) next.start(0);
    else if (current==Mode::Idle) next.start(2500);
    else if (current==Mode::Lost && wasStreaming && retries<12) next.start(1000);
}
void Viewer::controls() {
    bool ready=!closing && !busy();
    bool offline=current==Mode::Offline,live=current==Mode::Streaming,lost=current==Mode::Lost;
    bool connected=!offline && !lost;
    device->setEnabled(offline && ready);
    device->lineEdit()->setClearButtonEnabled(offline);
    scan->setEnabled(offline && ready);
    link->setEnabled(ready && (!offline || !device->currentText().trimmed().isEmpty()));
    QString text=offline?"连接":"断开";
    if (link->text()!=text) {
        link->setText(text);variant(link,offline?"primary":"normal");
        link->setIcon(icon(offline?Glyph::Plug:Glyph::Unplug,offline?Qt::white:QColor("#3e4742")));
    }
    recover->setVisible(lost);recover->setEnabled(ready);
    stream->setEnabled(connected && ready);
    stream->setText(live?"停止预览":"开始预览");
    variant(stream,live?"active":"primary");
    stream->setIcon(icon(live?Glyph::Stop:Glyph::Play,live?QColor("#05775b"):Qt::white));
    trigger->setEnabled(ready && current==Mode::Idle && caps.softwareTrigger);
    trigger->setToolTip(live?"请先停止预览，避免将预览帧误作拍照结果":"用已生效的设备参数发送一次软件触发");
    store->setEnabled(ready && last.raw && !writer.isRunning());
    store->setText(writer.isRunning()?"保存中…":"保存图像");
    params->allow(ready && connected);
    for (auto *b:tools) b->setEnabled(bool(last.raw));
    QString mode=offline?"未连接":live?"●  预览中":lost?"连接中断":!last.raw?"●  已连接":last.trigger?"已拍照":"预览已停";
    if (running && !background(*running)) {
        switch(*running) {
        case Op::Search:mode="搜索中…";break;
        case Op::Open:mode="连接中…";break;
        case Op::Trigger:mode="拍照中…";break;
        case Op::Recover:mode="重连中…";break;
        case Op::Close:mode="断开中…";break;
        case Op::Apply:mode="应用中…";break;
        case Op::Stop:mode="停止中…";break;
        default:break;
        }
    }
    status->setText(mode);
    variant(status,lost?"lost":connected?"live":"");
}
void Viewer::stats(const CameraStats& s) {
    received->setText(QString::number(s.delivered));
    missed->setText(QString::number(s.missingPackets));
    timeouts->setText(QString::number(s.timeouts));
    variant(missed,s.missingPackets?"error":"");
    variant(timeouts,s.timeouts?"error":"");
    received->setToolTip(QString("触发 %1    坏帧 %2    旧帧 %3    重连 %4    流失败 %5    缓冲不足 %6")
        .arg(s.triggers).arg(s.badFrames).arg(s.staleFrames).arg(s.reconnects).arg(s.streamFailures).arg(s.underruns));
}
void Viewer::resetImage(const QString& title,const QString& hint) {
    last={};metadata->setText("—");canvas->clear(title,hint);
    for (auto *b:tools) b->setEnabled(false);
    store->setEnabled(false);
}
void Viewer::showFrame(const Frame& frame) {
    bool first=!last.raw;
    last=frame;
    canvas->setImage(last.rgb);
    metadata->setText(QString("%1 × %2").arg(last.raw->width).arg(last.raw->height));
    position->setToolTip(QString("设备时间戳 %1 ns    原始载荷 %2 字节").arg(last.raw->deviceTimeNs).arg(last.raw->size));
    if (current==Mode::Streaming) {
        if (!fpsClock.isValid()) {fpsClock.start();frameCount=0;}
        else {
            ++frameCount;
            if (fpsClock.elapsed()>=950) {
                fps->setText(QString::number(frameCount*1000./fpsClock.elapsed(),'f',2));
                frameCount=0;fpsClock.restart();
            }
        }
    }
    if (first) controls();
}

void Viewer::save() {
    if (closing || !last.raw || writer.isRunning() || busy()) return;
    writer.setFuture(QtConcurrent::run(&saveFrame,last,folder));
    controls();
}
void Viewer::message(const QString& text,bool error,const QString& detail) {
    QString time=QTime::currentTime().toString("HH:mm:ss");
    noticeTime->setText(time);notice->setText(text);notice->setToolTip(text+"\n"+detail);
    variant(notice,error?"error":"");
    auto row=time+(error?"  [异常]  ":"  ")+text;
    if (!detail.isEmpty()) row+="\n                "+detail;
    entries.append(row);
    if (entries.size()>250) entries.removeFirst();
    if (events) events->appendPlainText(row);
}
void Viewer::history() {
    if (events) {events->window()->raise();events->window()->activateWindow();return;}
    auto* dlg=new QDialog(this);
    dlg->setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle("操作记录  ·  CameraViewer");
    dlg->resize(680,405);
    auto* l=new QVBoxLayout(dlg);
    l->setContentsMargins(16,16,16,16);
    l->addWidget(label("本次运行的操作与异常记录","title"));
    events=new QPlainTextEdit;
    events->setReadOnly(true);events->setMaximumBlockCount(500);
    events->setPlainText(entries.join('\n'));
    events->moveCursor(QTextCursor::End);
    l->addWidget(events,1);
    auto* copy=new QPushButton("复制全部");
    copy->setMinimumHeight(33);
    connect(copy,&QPushButton::clicked,this,[this]{QApplication::clipboard()->setText(entries.join('\n'));});
    l->addWidget(copy,0,Qt::AlignRight);
    connect(dlg,&QObject::destroyed,this,[this]{events=nullptr;});
    dlg->show();
}
void Viewer::storageMenu() {
    QMenu menu(this);
    auto open=[this](const QString& dir){
        if (!QDir().mkpath(dir) || !QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
            message("无法打开保存目录，请检查路径",true,dir);
    };
    menu.addAction("打开保存目录",this,[=]{open(folder);});
    auto* recent=menu.addAction("查看最近保存的图像",this,[=]{open(lastFolder);});
    recent->setEnabled(!lastFolder.isEmpty());
    menu.addSeparator();
    menu.addAction("更改保存目录…",this,[this]{
        QString selected=QFileDialog::getExistingDirectory(this,"选择图像保存目录",folder);
        if (!selected.isEmpty()) {
            folder=selected;QSettings().setValue("saveDirectory",folder);
            folderButton->setToolTip(QDir::toNativeSeparators(folder));
            message("保存目录已更新    "+QDir::toNativeSeparators(folder));
        }
    });
    menu.exec(folderButton->mapToGlobal(QPoint(0,folderButton->height()+3)));
}
void Viewer::closeEvent(QCloseEvent *event) {
    if (finished) {event->accept();return;}
    event->ignore();
    if (closing) return;
    closing=true;pending.reset();next.stop();
    setEnabled(false);
    notice->setText("正在关闭相机并等待文件写入完成…");
    if (!running) start(Command(Op::Close));
}
void Viewer::finish() {
    if (current==Mode::Offline && !running && !writer.isRunning()) {
        finished=true;
        QTimer::singleShot(0,this,&QWidget::close);
    }
}
}

#include "ManualDialog.h"
#include "Theme.h"
#include <QtWidgets>

using plc::Command;
using plc::ManualState;

namespace {
const QStringList actionNames{"取盘上方", "取盘点",   "载台上方", "载台点",   "避让点",
                              "张开夹爪", "闭合夹爪", "四缸夹紧", "四缸松开", "单次拍照",
                              "输送一格", "前左伸出", "前右伸出", "后左伸出", "后右伸出",
                              "前左缩回", "前右缩回", "后左缩回", "后右缩回"};
const QStringList reasons{"",
                          "请先进入手动模式",
                          "请将盘放回、开爪、四缸缩回，机械臂回取盘上方",
                          "输送带仍在运行",
                          "请先将四个气缸全部缩回",
                          "请先抬起机械臂或移到避让点",
                          "载盘未回到取盘点",
                          "请先把载盘放在载台上",
                          "请先张开夹爪",
                          "请先夹紧四个气缸",
                          "请先垂直抬起，再横移。持盘时不能去避让点",
                          "只能在有支撑的取盘点或载台点抓放载盘",
                          "载盘和夹爪状态不匹配",
                          "本盘还没有存图"};
} // namespace

ManualDialog::ManualDialog(QWidget *parent, vision::Product product, Recorder recorder)
    : QDialog(parent),product_(product),record_(std::move(recorder))
{
    setWindowTitle(QString("Webots  ·  %1  ·  设备调试  ·  %2").arg(vision::spec(product).name).arg(plc::port(product)));
    setMinimumWidth(690);
    setStyleSheet(stationui::controls()+R"(
        QDialog {background:#f5f5f5;}
        QWidget {color:#212121;font:14px "Microsoft YaHei UI";}
        QGroupBox {font-weight:600;border:1px solid #dedede;border-radius:8px;margin-top:12px;padding-top:12px;}
        QGroupBox::title {left:12px;}
        QPushButton {background:white;border:1px solid #dbdbdb;border-radius:6px;padding:0 12px;min-height:35px;}
        QPushButton:hover {border-color:#909090;background:#f3f3f3;}
        QPushButton:pressed {background:#efefef;}
        QPushButton:disabled {color:#888888;background:#f7f7f7;}
        QPushButton#enterManual:enabled,QPushButton#enterAuto:enabled {background:#0d0d0d;color:white;}
    )");
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(20, 16, 20, 16);
    box->setSpacing(10);
    auto *top = new QHBoxLayout;
    mode_ = new QLabel("连接工位中…");
    mode_->setStyleSheet("font-weight:600;font-size:17px;color:#212121");
    top->addWidget(mode_, 1);
    manual_ = new QPushButton("进入手动");
    manual_->setObjectName("enterManual");
    stationui::decorateAction(manual_);
    automatic_ = new QPushButton("切回自动");
    automatic_->setObjectName("enterAuto");
    stationui::decorateAction(automatic_);
    top->addWidget(manual_);
    top->addWidget(automatic_);
    box->addLayout(top);
    snapshot_ = new QLabel;
    cylinders_ = new QLabel;
    box->addWidget(snapshot_);
    box->addWidget(cylinders_);

    auto group = [&](const QString &name, int first, int last, int columns) {
        auto *section = new QGroupBox(name);
        auto *grid = new QGridLayout(section);
        grid->setContentsMargins(12, 12, 12, 12);
        for (int id = first; id <= last; ++id) {
            auto *b = new QPushButton(actionNames.at(id - 1));
            b->setObjectName("action" + QString::number(id));
            actions_[id - 1] = b;
            grid->addWidget(b, (id - first) / columns, (id - first) % columns);
            connect(b, &QPushButton::clicked, this, [this, id] { exchange(Command::Action, id); });
        }
        box->addWidget(section);
    };
    group("机械臂预设点位", 1, 5, 5);
    group("夹爪、载台、相机与输送带", 6, 11, 3);
    if (product_!=vision::Product::Round)
        actions_[9]->setText(QString("整盘扫描 · %1 张").arg(vision::spec(product_).capacity));
    group("气缸单独调试", 12, 19, 4);
    result_ = new QLabel;
    result_->setObjectName("manualResult");
    result_->setWordWrap(true);
    result_->setMinimumHeight(44);
    result_->setStyleSheet("background:#eaeaea;padding:8px;border-radius:6px;");
    box->addWidget(result_);
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel("关闭窗口会保留工位模式，自动采集前请切回自动。"), 1);
    folder_ = new QPushButton("打开手动原图");
    stationui::decorate(folder_,"folder-open");
    row->addWidget(folder_);
    box->addLayout(row);
    connect(folder_, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(plc::captureRoot(product_)).filePath("manual")));
    });
    connect(manual_, &QPushButton::clicked, this, [this] { exchange(Command::Manual); });
    connect(automatic_, &QPushButton::clicked, this, [this] { exchange(Command::Auto); });
    disableControls();
    folder_->setEnabled(false);

    plc::configure(client_,product_);
    poll_.setSingleShot(true);
    connect(&poll_, &QTimer::timeout, this, [this] { exchange(); });
    connect(&client_, &QModbusDevice::stateChanged, this, [this](QModbusDevice::State state) {
        if (state == QModbusDevice::ConnectedState) {
            online_ = true;
            exchange();
        } else if (state == QModbusDevice::UnconnectedState) {
            offline("连接中断，请检查 Webots 后重新打开调试窗口。");
        }
    });
    if (!client_.connectDevice())
        offline("无法连接 Webots，请检查工位是否已启动。");
}

ManualDialog::~ManualDialog()
{
    if (record_ && tracked_)
        record_(operation_, "UNKNOWN", "调试窗口关闭，指令尚未收到最终反馈", {});
    poll_.stop();
    client_.disconnect(this);
    client_.disconnectDevice();
}

void ManualDialog::disableControls()
{
    manual_->setEnabled(false);
    automatic_->setEnabled(false);
    for (auto *b : actions_)
        b->setEnabled(false);
}

void ManualDialog::offline(const QString &text)
{
    if (record_ && !reported_) {
        record_(tracked_ ? operation_ : "MANUAL_LINK", "UNKNOWN", text, "MANUAL_LINK");
        tracked_ = 0;
        reported_ = true;
    }
    online_ = false;
    poll_.stop();
    disableControls();
    mode_->setText("调试不可用");
    result_->setText(text);
}

void ManualDialog::exchange(Command command, int action)
{
    if (!online_)
        return;
    const bool writing = command != Command::Poll;
    // 只允许一个在途请求。点击时若恰好在读状态，等应答后再检查是否仍可操作。
    if (inFlight_) {
        if (writing) {
            disableControls();
            queuedOp_ = command;
            queuedAction_ = action;
        }
        return;
    }
    poll_.stop();
    QModbusReply *reply = nullptr;
    if (writing) {
        disableControls();
        pendingId_ = plc::nextRequest(lastId_);
        tracked_ = pendingId_;
        operation_ = command == Command::Manual ? "MANUAL_MODE" :
                     command == Command::Auto ? "AUTO_MODE" : "MANUAL_ACTION";
        if (record_) record_(operation_,"REQUESTED",QString("请求 %1  %2").arg(tracked_)
                             .arg(actionNames.value(action-1,"模式切换")), {});
        reply =
            client_.sendWriteRequest(plc::writeCommand(command, pendingId_, quint16(action)), plc::UnitId);
    } else
        reply = client_.sendReadRequest(plc::readStation(product_), plc::UnitId);
    if (!reply) {
        offline(client_.errorString());
        return;
    }
    inFlight_ = true;
    connect(reply, &QModbusReply::finished, this, [this, reply, writing] {
        inFlight_ = false;
        reply->deleteLater();
        if (!online_)
            return;
        if (reply->error() != QModbusDevice::NoError) {
            if (!writing && reply->rawResult().exceptionCode() == QModbusPdu::IllegalDataAddress)
                offline("控制器尚未提供手动调试区，请重新加载新版 TrayTransfer。");
            else
                offline("请求未确认，请重新打开调试窗口核对工位状态。 " + reply->errorString());
            return;
        }
        const auto previous = lastId_;
        if (!writing)
            showState(reply->result());
        if (online_ && queuedOp_ != Command::Poll) {
            const auto next = queuedOp_;
            queuedOp_ = Command::Poll;
            if (previous != lastId_ || !(manual_->isEnabled() || automatic_->isEnabled())) {
                result_->setText("工位状态已变化，本次操作未发送。");
                if (record_) record_("MANUAL_ACTION","CANCELLED",result_->text(),{});
            } else {
                exchange(next, queuedAction_);
                return;
            }
        }
        if (online_)
            poll_.start(writing ? 0 : 160);
    });
}

void ManualDialog::showState(const QModbusDataUnit &r)
{
    const auto status = plc::decodeStation(r,product_);
    if (!status) {
        offline("PLC 调试协议不匹配。");
        return;
    }
    lastId_ = status->request;
    if (pendingId_ && pendingId_ != lastId_) {
        offline("调试请求号已改变，请检查是否有其他客户端正在操作。");
        return;
    }
    pendingId_ = 0;
    const bool manual = status->manual;
    const bool fault = status->batch.state == plc::BatchState::Fault;
    const bool busy = status->batch.running() || status->state == ManualState::Running;
    mode_->setText(fault ? "工位故障" : manual ? "手动模式" : "自动模式");
    const QStringList poses{"移动中", "取盘上方", "取盘点", "载台上方", "载台点", "避让点", "NG 上方", "NG 暂存位"};
    const QStringList jaws{"运动中", "张开", "闭合"}, locations{"输送中", "取盘点", "已抓取", "载台", "NG 暂存台"};
    snapshot_->setText(QString("机械臂  %1     |     夹爪  %2     |     载盘 %3  %4     |     输送带  %5")
                           .arg(poses.value(status->arm), jaws.value(status->jaw),
                                QStringList{"—", "A", "B", "C", "D", "E", "F"}.value(status->carrier),
                                locations.value(status->tray), status->movingBelt ? "运行" : "停止"));
    QStringList values;
    for (int i = 0; i < 4; ++i) {
        const QString pos = (status->extendedMask & (1 << i))    ? "已伸出"
                            : (status->retractedMask & (1 << i)) ? "已缩回"
                                                                 : "行程中";
        values << QStringList{"前左", "前右", "后左", "后右"}.at(i) + "  " + pos;
    }
    cylinders_->setText("气缸     " + values.join("     |     "));
    const QString name = actionNames.value(int(status->action) - 1, "模式切换");
    if (fault)
        result_->setText(
            QString("故障码 %1。请检查工位，排除故障后在 Webots 重置。").arg(status->batch.fault));
    else if (status->state == ManualState::Rejected)
        result_->setText("已拒绝 · " + name + "　" + reasons.value(status->reason, "未知原因"));
    else if (busy)
        result_->setText(manual ? "执行中 · " + name : "自动批次运行中，不能切换模式。");
    else if (status->state == ManualState::Completed)
        result_->setText("已完成 · " + name);
    else
        result_->setText("已连接。进入手动模式后，每次点击执行一个动作。");
    if (record_ && fault && !reported_) {
        record_(tracked_ ? operation_ : "MANUAL_LINK", "FAILED", result_->text(),
                QString("PLC_%1").arg(status->batch.fault,2,10,QChar('0')));
        tracked_ = 0;
        reported_ = true;
    }
    if (record_ && tracked_ && !busy) {
        const bool rejected = status->state == ManualState::Rejected;
        const bool accepted = !rejected && lastId_ == tracked_ &&
            (operation_ == "MANUAL_MODE" ? manual : operation_ == "AUTO_MODE" ? !manual :
             status->state == ManualState::Completed);
        record_(operation_, rejected ? "REJECTED" : accepted ? "SUCCESS" : "UNKNOWN",
                QString("请求 %1  %2").arg(tracked_).arg(result_->text()), rejected ? "INTERLOCK" : "");
        tracked_ = 0;
    }
    const bool idle = !busy && !fault;
    manual_->setEnabled(idle && !manual);
    automatic_->setEnabled(idle && manual);
    for (auto *b : actions_)
        b->setEnabled(idle && manual);
    folder_->setEnabled(QDir(QDir(plc::captureRoot(product_)).filePath("manual")).exists());
}

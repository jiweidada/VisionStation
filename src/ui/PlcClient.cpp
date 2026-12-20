#include "PlcClient.h"
#include <QDir>
#include <QRandomGenerator>

using plc::BatchState;
using plc::Command;

namespace {
QString progressLabel(const plc::BatchStatus &status)
{
    if (status.state == BatchState::Stopping)
        return "完成当前盘后停止";
    if (status.paused)
        return "工位暂停，按 P 恢复";
    // 按 TrayInspection 单盘动作表分组显示，步骤号从零开始。
    if (status.step < 4)
        return "取盘";
    if (status.step < 9)
        return "搬运到载台";
    if (status.step == 9)
        return QString("夹紧 %1/4").arg(status.extended);
    if (status.step == 10 && status.product) {
        const QStringList phases{"准备扫描", "移位", "停稳拍照", "回零", "核对原点"};
        return QString("盘 %1 · %2%3 · %4/%5 张").arg(status.saved+1)
            .arg(status.slot ? QString("槽 %1 ").arg(status.slot) : "", phases.value(status.phase))
            .arg(status.frames).arg(status.capacity);
    }
    if (status.step == 10)
        return "拍照";
    if (status.waiting)
        return QString("第 %1 盘已夹紧，等待判定").arg(status.waiting);
    if (status.decision == quint16(Command::Ng))
        return QString("NG → 暂存位 %1").arg(status.stored + 1, 2, 10, QChar('0'));
    if (status.decision == quint16(Command::Ok))
        return "OK → 放回输送带";
    return "等待检测";
}
} // namespace

PlcClient::PlcClient(QObject *parent) : QObject(parent)
{
    plc::configure(client_);
    timer_.setSingleShot(true);
    deadline_.setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, [this] { fail("PLC 响应超时，请检查 Webots 是否在运行。"); });
    connect(&timer_, &QTimer::timeout, this, &PlcClient::nextRequest);
    connect(&client_, &QModbusDevice::stateChanged, this, [this](QModbusDevice::State state) {
        if (!active_)
            return;
        if (state == QModbusDevice::ConnectedState)
            exchange(Command::Poll); // 先检查协议版本和余料，再下发启动
        if (state == QModbusDevice::UnconnectedState)
            fail("PLC 未连接或连接中断，请检查 Webots。已接收的任务可能仍在执行。");
    });
}

QString PlcClient::prepare(int count, vision::Product product)
{
    product_=product;
    plc::configure(client_,product_);
    checked_ = stopping_ = stopSent_ = false;
    pending_ = Command::Poll;
    announced_ = 0;
    tray_={};
    batch_ = QRandomGenerator::global()->generate();
    if (!batch_)
        batch_ = 1;
    count_ = quint16(count);
    return QDir(plc::captureRoot(product_)).filePath(QString("batch_%1").arg(batch_));
}

// 工作线程已完成标定且可以接收图片后，才允许机械臂开始搬盘。
void PlcClient::start()
{
    if (active_)
        return;
    active_ = true;
    deadline_.start(6000);
    if (!client_.connectDevice())
        fail(client_.errorString());
}

void PlcClient::stop() { stopping_ = true; }

void PlcClient::submit(int sequence, Command decision)
{
    if (!active_ || sequence != announced_ || !announced_ ||
        (decision != Command::Ok && decision != Command::Ng && decision != Command::Error))
        return;
    if (product_!=vision::Product::Round) {
        if (!tray_.carrier || tray_.submitted!=Command::Poll) return;
        tray_.submitted=decision;
    }
    pending_ = decision;
    if (timer_.isActive())
        timer_.start(0);
}

void PlcClient::nextRequest()
{
    // 停止只禁止下一盘进站。已夹紧的一盘仍要交付真实结果、完成分拣。
    if (stopping_ && pending_ == Command::Start) {
        finish();
        emit stopped();
    } else if (stopping_ && !stopSent_) {
        exchange(Command::Stop);
    } else if (pending_ != Command::Poll) {
        const auto command = pending_;
        pending_ = Command::Poll;
        exchange(command);
    } else {
        exchange(Command::Poll);
    }
}

void PlcClient::finish()
{
    active_ = false;
    timer_.stop();
    deadline_.stop();
    client_.disconnectDevice();
}

void PlcClient::fail(const QString &message)
{
    if (!active_)
        return;
    finish();
    emit failed(QString("采集批次 %1 · %2").arg(batch_).arg(message));
}

// 保持一个在途请求。FC16 原子写入命令和批次参数，FC03 轮询快照。
void PlcClient::exchange(Command command)
{
    if (!active_)
        return;
    const auto parameter = command == Command::Start || command == Command::Stop ? count_ : announced_;
    auto *reply = command == Command::Poll
                      ? client_.sendReadRequest(plc::readBatch(product_), plc::UnitId)
                      : client_.sendWriteRequest(plc::writeCommand(command, batch_, parameter), plc::UnitId);
    if (!reply) {
        fail(client_.errorString());
        return;
    }
    deadline_.start(6000);
    connect(reply, &QModbusReply::finished, this, [this, reply, command, id = batch_] {
        reply->deleteLater();
        if (!active_ || id != batch_)
            return;
        if (reply->error() != QModbusDevice::NoError) {
            const auto code = reply->rawResult().exceptionCode();
            if (!checked_ && code == QModbusPdu::IllegalDataAddress)
                fail("当前 Webots 控制器不支持该寄存器范围，请核对产品和控制器版本。");
            else
                fail(code == QModbusPdu::ServerDeviceBusy ? "请检查工位是否忙、处于手动模式或故障锁定。"
                                                         : reply->errorString());
            return;
        }
        if (command == Command::Stop)
            stopSent_ = true;
        if (command == Command::Poll)
            receive(reply->result());
        if (active_)
            timer_.start(command == Command::Poll && pending_ == Command::Poll ? 100 : 0);
    });
}

void PlcClient::receive(const QModbusDataUnit &r)
{
    const auto status = plc::decodeBatch(r,product_);
    if (!status) {
        fail("工位与配方不匹配，或收到了未拍齐、未回零的异常交接信号。已停止交接。");
        return;
    }
    if (status->state == BatchState::Fault) {
        const QStringList errors{"未知故障", "原图保存失败", "动作互锁或设备反馈异常",
                                 "气缸到位超时", "相机取帧超时", "动作执行超时",
                                 "等待检测结果超时，载盘仍在载台", "图像无法判定，载盘仍在载台"};
        fail(errors.value(status->fault, "未知故障") + "，请检查工位并在 Webots 重置仿真。");
        return;
    }
    if (!checked_) {
        if (stopping_) {
            finish();
            emit stopped();
            return;
        }
        if (status->running() || r.value(13) != 0) {
            fail("已有批次运行或工位处于手动模式。");
            return;
        }
        if (count_ > status->remaining) {
            fail(QString("仅余 %1 盘，请调小盘数或重置 Webots 仿真补料。").arg(status->remaining));
            return;
        }
        checked_ = true;
        pending_ = Command::Start;
        return;
    }
    if (!status->matches(batch_, count_)) {
        fail("PLC 返回的批次不匹配。");
        return;
    }
    // 发送判定或收到写寄存器应答，都不能当作已放盘。等待机械臂退开、进给结束。
    if (tray_.carrier && status->remaining!=tray_.before) {
        const bool ng=tray_.submitted==Command::Ng;
        if ((!ng && tray_.submitted!=Command::Ok) || status->remaining+1!=tray_.before ||
            status->stored!=tray_.occupied+int(ng)) {
            fail("分拣反馈与本盘判定不一致，请检查输送带及 NG 台。");
            return;
        }
        emit placed(batch_,announced_,tray_.carrier,ng ? status->stored : 0);
        tray_={};
    }
    if (status->state == BatchState::Stopped) {
        finish();
        emit stopped();
        return;
    }
    if (status->running()) {
        emit progress(status->saved, count_,
                      QString("批次 %1    ·    %2    ·    已拍齐 %3 / %4 盘    ·    NG 台 %5 盘")
                          .arg(batch_).arg(progressLabel(*status)).arg(status->saved)
                          .arg(count_).arg(status->stored));
        if (status->waiting && status->waiting != announced_) {
            if (status->waiting != announced_ + 1) {
                fail("PLC 返回的载盘序号不连续。");
                return;
            }
            if (product_!=vision::Product::Round) {
                if (tray_.carrier || !status->remaining || r.value(25)+status->remaining!=plc::MaxTrays+1) {
                    fail("上一盘尚未确认去向，或当前实物盘号与余料不符。");
                    return;
                }
                tray_={r.value(25),status->remaining,status->stored,Command::Poll};
            }
            announced_ = status->waiting;
            emit imageReady(announced_);
        }
        return;
    }
    if (!status->ready() || announced_ != count_ || tray_.carrier) {
        fail("PLC 未完成逐盘分拣。");
        return;
    }
    finish();
    emit sorted(status->stored);
}

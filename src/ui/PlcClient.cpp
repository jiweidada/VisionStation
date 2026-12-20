#include "PlcClient.h"
#include "batch/BatchManager.h"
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
    if (status.step == 10)
        return "拍照";
    if (status.step == 11)
        return QString("松开 %1/4").arg(status.retracted);
    if (status.step < 20)
        return "放回流水线";
    return "输送下一盘";
}
} // namespace

PlcClient::PlcClient(QObject *parent) : QObject(parent)
{
    plc::configure(client_);
    timer_.setSingleShot(true);
    deadline_.setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, [this] { fail("PLC 响应超时，请检查 Webots 是否在运行。"); });
    connect(&timer_, &QTimer::timeout, this,
            [this] { exchange(stopping_ && !stopSent_ ? Command::Stop : Command::Poll); });
    connect(&client_, &QModbusDevice::stateChanged, this, [this](QModbusDevice::State state) {
        if (!active_)
            return;
        if (state == QModbusDevice::ConnectedState)
            exchange(Command::Start);
        if (state == QModbusDevice::UnconnectedState)
            fail("PLC 未连接或连接中断，请检查 Webots。已接收的任务可能仍在执行。");
    });
}

void PlcClient::start(int count)
{
    if (active_)
        return;
    active_ = true;
    stopping_ = stopSent_ = false;
    batch_ = QRandomGenerator::global()->generate();
    if (!batch_)
        batch_ = 1;
    count_ = quint16(count);
    deadline_.start(6000);
    if (!client_.connectDevice())
        fail(client_.errorString());
}

void PlcClient::stop() { stopping_ = true; }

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
    auto *reply = command == Command::Poll
                      ? client_.sendReadRequest(plc::readBatch(), plc::UnitId)
                      : client_.sendWriteRequest(plc::writeCommand(command, batch_, count_), plc::UnitId);
    if (!reply) {
        fail(client_.errorString());
        return;
    }
    deadline_.start(6000);
    connect(reply, &QModbusReply::finished, this, [this, reply, command] {
        reply->deleteLater();
        if (!active_)
            return;
        if (reply->error() != QModbusDevice::NoError) {
            const auto code = reply->rawResult().exceptionCode();
            fail(code == QModbusPdu::ServerDeviceBusy ? "请检查工位是否忙、处于手动模式或故障锁定。"
                                                      : reply->errorString());
            return;
        }
        if (command == Command::Stop)
            stopSent_ = true;
        if (command == Command::Poll)
            receive(reply->result());
        if (active_)
            timer_.start(command == Command::Poll ? 180 : 0);
    });
}

void PlcClient::receive(const QModbusDataUnit &r)
{
    const auto status = plc::decodeBatch(r);
    if (!status || !status->matches(batch_, count_)) {
        fail("PLC 返回的批次或协议不匹配。");
        return;
    }
    if (status->state == BatchState::Fault) {
        const QStringList errors{"未知故障",     "原图保存失败", "动作互锁或设备反馈异常",
                                 "气缸到位超时", "相机取帧超时", "动作执行超时"};
        fail(errors.value(status->fault, "未知故障") + "，请检查工位并在 Webots 重置仿真。");
        return;
    }
    if (status->state == BatchState::Stopped || (status->state == BatchState::Complete && stopping_)) {
        finish();
        emit stopped();
        return;
    }
    if (status->running()) {
        emit progress(status->saved, count_,
                      QString("采集批次 %1    ·    %2    ·    已存 %3 / %4 张")
                          .arg(batch_)
                          .arg(progressLabel(*status))
                          .arg(status->saved)
                          .arg(count_));
        return;
    }
    if (!status->ready()) {
        fail("PLC 未完成整批采集。");
        return;
    }
    handOffImages();
}

void PlcClient::handOffImages()
{
    // 只有完成位、批次、数量和文件清单均匹配才交给原批次管理器。
    const QString folder = QDir(plc::captureRoot()).filePath(QString("batch_%1").arg(batch_));
    try {
        const auto files = vision::listImages(folder.toStdWString());
        if (files.size() != count_) {
            fail("批次图片数量不一致。");
            return;
        }
        for (int i = 0; i < count_; ++i) {
            const auto name = QString("tray_%1.png").arg(i + 1, 3, 10, QChar('0'));
            if (files[i].filename() != name.toStdWString()) {
                fail("批次图片编号不连续。");
                return;
            }
        }
    } catch (const std::exception &) {
        fail("无法读取批次目录 " + folder);
        return;
    }
    finish();
    emit ready(folder);
}

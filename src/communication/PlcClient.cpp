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
        const QStringList phases{"准备扫描", "移位", "停稳", "回零", "核对原点",
                                 "已到位", "相机触发中", "等待原图确认"};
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
    for (auto timer : {&timer_, &deadline_, &retryTimer_})
        timer->setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, [this] { retry("PLC 响应超时"); });
    connect(&timer_, &QTimer::timeout, this, &PlcClient::nextRequest);
    connect(&retryTimer_, &QTimer::timeout, this, &PlcClient::connectLink);
    connect(&client_, &QModbusDevice::stateChanged, this, [this](QModbusDevice::State state) {
        if (!active_ || retryTimer_.isActive())
            return;
        if (state == QModbusDevice::ConnectedState)
            exchange(Command::Poll);
        else if (state == QModbusDevice::UnconnectedState)
            retry("PLC 连接中断");
    });
}

QString PlcClient::prepare(int count, vision::Product product)
{
    point_ = {};
    point_.product = product;
    point_.target = count;
    point_.batch = QRandomGenerator::global()->generate();
    if (!point_.batch)
        point_.batch = 1;
    plc::configure(client_, product);
    // 禁止通信库自行重复 FC16。是否补交判定必须由读取到的现场状态决定。
    client_.setNumberOfRetries(0);
    pending_ = Command::Poll;
    attempts_ = 0;
    started_ = checking_ = storageFailed_ = stopSent_ = savingBaseline_ = baselineSaved_ = false;
    savingCheck_ = checkSaved_ = false;
    cameraBusy_ = cameraOpen_ = armed_ = manualResume_ = false;
    slotSequence_ = slotIndex_ = published_ = 0;
    savedStamp_ = 0;
    return QDir(plc::captureRoot(product)).filePath(QString("batch_%1").arg(point_.batch));
}

void PlcClient::resume(const plc::Checkpoint &checkpoint)
{
    if (active_)
        return;
    point_ = checkpoint;
    manualResume_ = true;
    started_ = checking_ = true; // 恢复只允许读状态，永远不再走启动分支。
    start();
}

void PlcClient::start()
{
    if (!active_) {
        active_ = true;
        connectLink();
    }
}

void PlcClient::connectLink()
{
    if (!active_)
        return;
    if (cameraBusy_) {
        retryTimer_.start(100);
        return;
    }
    deadline_.start(6000);
    if (client_.state() != QModbusDevice::UnconnectedState || !client_.connectDevice())
        retry(client_.errorString());
}

void PlcClient::retry(const QString &message)
{
    if (!active_ || retryTimer_.isActive())
        return;
    timer_.stop();
    deadline_.stop();
    ++generation_; // 忽略断开时才返回的旧请求。
    savingCheck_ = checkSaved_ = false;
    pending_ = Command::Poll;
    if (storageFailed_ || attempts_ >= 3) {
        if (started_)
            interrupt(message + "。未能重新确认工位，已保留本批记录。", {});
        else
            fail(message + "。请检查 Webots 连接。", {});
        return;
    }
    checking_ = started_;
    retryTimer_.start(250 << attempts_);
    ++attempts_;
    client_.disconnectDevice();
    emit reconnecting(attempts_, message);
}

void PlcClient::baselineSaved()
{
    savingBaseline_ = false;
    baselineSaved_ = true;
    if (active_ && !retryTimer_.isActive() && !deadline_.isActive())
        timer_.start(0); // 保存后重新读取，确保没有换盘或切到手动。
}

void PlcClient::recoverySaved(quint64 generation)
{
    if (!active_ || generation_ != generation || !savingCheck_)
        return;
    savingCheck_ = false;
    checkSaved_ = true;
    timer_.start(0); // 写库期间工位可能继续进给。再次读取后才能决定是否补发。
}

void PlcClient::stop()
{
    point_.stopRequested = true;
    if (active_ && !started_) {
        finish();
        emit stopped();
    }
}

void PlcClient::stopAfterStorageFailure()
{
    if (!active_)
        return;
    storageFailed_ = point_.stopRequested = true;
    pending_ = Command::Poll;
    if (cameraBusy_ || checking_ || retryTimer_.isActive() || stopSent_ || !started_) {
        finish();
        emit stopped();
    }
}

void PlcClient::submit(int sequence, Command decision)
{
    if (!active_ || storageFailed_ || !point_.outstanding || sequence != point_.sequence ||
        point_.decision != Command::Poll ||
        (decision != Command::Ok && decision != Command::Ng && decision != Command::Error))
        return;
    point_.decision = decision;
    if (checking_ || retryTimer_.isActive())
        return; // 断线期间完成的检测，先保留判定。
    pending_ = decision;
    if (timer_.isActive())
        timer_.start(0);
}

void PlcClient::nextRequest()
{
    if (cameraBusy_) return;
    if (checking_) {
        exchange(Command::Poll);
    } else if (point_.stopRequested && !stopSent_) {
        // 停止请求优先，但已入库的整盘判定仍须交付。逐槽命令则先重读位置。
        if (pending_ == Command::Arm || pending_ == Command::SlotAck)
            pending_ = Command::Poll;
        exchange(Command::Stop);
    } else {
        const auto command = pending_;
        pending_ = Command::Poll;
        exchange(command);
    }
}

void PlcClient::finish()
{
    ++generation_;
    active_ = false;
    timer_.stop();
    deadline_.stop();
    retryTimer_.stop();
    client_.disconnectDevice();
}

void PlcClient::fail(const QString &message, const QString &code)
{
    if (!active_)
        return;
    finish();
    if (!code.isEmpty()) emit incident(code,message,point_.outstanding ? point_.sequence : 0);
    emit failed(QString("采集批次 %1 · %2").arg(point_.batch).arg(message));
}

void PlcClient::interrupt(const QString &message, const QString &code)
{
    if (!active_)
        return;
    finish();
    if (!code.isEmpty()) emit incident(code,message,point_.outstanding ? point_.sequence : 0);
    emit interrupted(QString("采集批次 %1 · %2").arg(point_.batch).arg(message));
}

void PlcClient::exchange(Command command)
{
    if (!active_ || cameraBusy_)
        return;
    const bool start = command == Command::Start || command == Command::StartSlots;
    const auto parameter = start || command == Command::Stop ?
                           point_.target : point_.sequence;
    if (start)
        started_ = true; // 即便写应答丢失，也不重发启动。
    const auto generation = generation_;
    const bool slotWrite = command == Command::Arm || command == Command::SlotAck;
    if (command == Command::Arm) manualResume_ = false;
    auto *reply = command == Command::Poll
        ? client_.sendReadRequest(plc::readBatch(point_.product), plc::UnitId)
        : client_.sendWriteRequest(slotWrite
            ? plc::writeSlot(command, point_.batch, slotSequence_, slotIndex_, savedStamp_)
            : plc::writeCommand(command, point_.batch, parameter), plc::UnitId);
    if (!reply) {
        retry(client_.errorString());
        return;
    }
    const bool verdict = command == Command::Ok || command == Command::Ng || command == Command::Error;
    if (verdict)
        emit verdictWritten(point_.sequence, int(command));
    deadline_.start(6000);
    connect(reply, &QModbusReply::finished, this, [this, reply, command, verdict, generation, start] {
        reply->deleteLater();
        if (!active_ || generation != generation_)
            return;
        deadline_.stop();
        if (reply->error() != QModbusDevice::NoError) {
            if (reply->error() != QModbusDevice::ProtocolError) {
                retry(reply->errorString());
                return;
            }
            if (started_ && !start)
                interrupt("PLC 拒绝请求，请核对现场。" + reply->errorString());
            else
                fail("工位拒绝启动或协议不匹配，请核对产品、模式和设备状态。" + reply->errorString());
            return;
        }
        if (command == Command::Stop)
            stopSent_ = true;
        if (command == Command::Arm)
            armed_ = true;
        if (command == Command::SlotAck)
            savedStamp_ = 0;
        if (storageFailed_ && stopSent_) {
            finish();
            emit stopped();
            return;
        }
        if (verdict) {
            point_.acknowledged = true;
            emit verdictAcknowledged(point_.sequence, int(command));
        }
        if (command == Command::Poll && !storageFailed_)
            receive(reply->result());
        if (active_ && !cameraBusy_ && !savingBaseline_ && !savingCheck_ && !retryTimer_.isActive())
            timer_.start(command == Command::Poll && pending_ == Command::Poll ? 100 : 0);
    });
}

void PlcClient::requestCamera(plc::CameraOp op, int sequence, int carrier, int slot)
{
    cameraBusy_ = true;
    task_ = {op, point_.product, point_.batch, sequence, carrier, slot};
    emit cameraRequested(task_);
}

void PlcClient::cameraDone(quint64 timestamp, const QString &error, const QString &code)
{
    if (!active_ || !cameraBusy_) return;
    cameraBusy_ = false;
    if (!error.isEmpty() || (task_.op == plc::CameraOp::Shoot && !timestamp)) {
        const auto location = task_.slot ? QString("盘 %1 槽 %2 · ").arg(task_.sequence).arg(task_.slot) : QString();
        if (started_) interrupt(location + error + "。请核对工位后恢复任务。", code);
        else fail("相机预检失败，未启动 PLC。" + error, code);
        return;
    }
    if (task_.op == plc::CameraOp::Open) cameraOpen_ = true;
    if (task_.op == plc::CameraOp::Shoot) savedStamp_ = timestamp;
    if (task_.op == plc::CameraOp::Publish) published_ = task_.sequence;
    // 回调只保留拍照凭据。每次写入前必须重新读取现场。
    if (!retryTimer_.isActive() && !deadline_.isActive()) timer_.start(0);
}

void PlcClient::handleSlot(const plc::BatchStatus &s, int carrier)
{
    if (point_.outstanding || point_.sequence != s.saved || point_.remaining != s.remaining ||
        point_.stored != s.stored || carrier + s.remaining != plc::MaxTrays + 1) {
        interrupt("采集盘序、实物盘号或余料与工位不符。");
        return;
    }
    if (s.paused) return;
    const int sequence = s.saved + 1;
    if (!cameraOpen_) {
        requestCamera(plc::CameraOp::Open, sequence, carrier, s.slot);
        return;
    }
    const bool same = sequence == slotSequence_ && slotIndex_ == s.slot;
    if (savedStamp_) {
        // 确认应答丢失时，只补交原时间戳，或者依据 PLC 的计数确认已经进给。
        if (same && s.phase == 7) {
            pending_ = Command::SlotAck;
            return;
        }
        if (sequence == slotSequence_ && s.frames != slotIndex_) {
            interrupt("槽位与已保存的曝光不符，未发出移位确认。");
            return;
        }
        savedStamp_ = 0;
    }
    if (armed_ && same && s.phase == 6) {
        armed_ = false;
        requestCamera(plc::CameraOp::Shoot, sequence, carrier, s.slot);
    } else if (!armed_ && (s.phase == 5 || manualResume_)) {
        slotSequence_ = sequence;
        slotIndex_ = s.slot;
        pending_ = Command::Arm;
    } else {
        interrupt("当前槽触发状态不明确，已禁止自动重拍。请核对工位后恢复任务。","CAMERA_UNCERTAIN");
    }
}

void PlcClient::receive(const QModbusDataUnit &r)
{
    const auto status = plc::decodeBatch(r, point_.product);
    if (!status) {
        const QString message = "工位与配方不匹配，或收到未拍齐、未回零的异常交接信号。";
        if (started_) interrupt(message); else fail(message);
        return;
    }
    const auto &s = *status;
    if ((started_ || savingBaseline_ || baselineSaved_) && point_.slotMode != s.slotMode) {
        if (started_) interrupt("采集协议已变化，请核对工位。");
        else fail("开批前采集协议已变化。");
        return;
    }
    if (s.state == BatchState::Fault || s.fault) {
        const QStringList errors{"未知故障", "原图保存失败", "动作互锁或设备反馈异常",
                                 "气缸到位超时", "相机取帧超时", "动作执行超时",
                                 "等待检测结果超时，载盘仍在载台", "图像无法判定，载盘仍在载台"};
        const auto error = errors.value(s.fault, "未知故障") + "，请先检查工位。";
        if (started_ && s.matches(point_.batch, point_.target) && s.decision && !point_.echoed &&
            point_.outstanding && s.decision == quint16(point_.decision))
            emit verdictEchoed(point_.sequence, s.decision);
        const auto code = QString("PLC_%1").arg(s.fault,2,10,QChar('0'));
        if (checking_) interrupt(error,code); else fail(error,code);
        return;
    }
    if (!started_) {
        if (s.running() || r.value(13) || s.id == point_.batch || point_.target > s.remaining) {
            fail("工位忙、手动模式、批号冲突或余料不足。请核对现场。");
            return;
        }
        if (attempts_) emit communicationRestored();
        attempts_ = 0;
        if (!baselineSaved_) {
            if (!savingBaseline_) {
                point_.remaining = s.remaining;
                point_.stored = s.stored;
                point_.slotMode = s.slotMode;
                savingBaseline_ = true;
                emit baseline(s.remaining, s.stored);
            }
        } else if (s.remaining == point_.remaining && s.stored == point_.stored) {
            if (s.slotMode && !cameraOpen_)
                requestCamera(plc::CameraOp::Open);
            else
                pending_ = s.slotMode ? Command::StartSlots : Command::Start;
        } else {
            fail("开批前余料或暂存数已变化，未启动。");
        }
        return;
    }
    if (!s.matches(point_.batch, point_.target) || r.value(13) || s.state == BatchState::Idle) {
        interrupt("工位已重置、切到手动或返回了其他批次，请人工核对。");
        return;
    }
    if (checking_) {
        const auto action = plc::RecoveryManager::reconcile(point_, s, r.value(13) != 0, r.value(25));
        if (action.action == plc::RecoveryDecision::Manual) {
            interrupt(action.reason);
            return;
        }
        if (stopSent_ && s.state == BatchState::Running) {
            interrupt("工位已确认停止请求，但返回了运行状态。");
            return;
        }
        if (!checkSaved_) {
            savingCheck_ = true;
            emit recoveryChecked(generation_, action.reason);
            return;
        }
        checking_ = false;
        attempts_ = 0;
        if (action.action == plc::RecoveryDecision::Submit)
            pending_ = point_.decision;
        emit reconciled(action.reason);
    }
    if (s.state == BatchState::Stopping) {
        point_.stopRequested = true;
        stopSent_ = true;
    }
    // 回显可以跨多次轮询，首次匹配后仍须检查后续变化。
    if (point_.outstanding && s.decision) {
        if (s.decision != quint16(point_.decision)) {
            interrupt("PLC 判定回显与本盘不一致。","PLACEMENT_CONFLICT");
            return;
        }
        if (!point_.echoed) {
            point_.echoed = true;
            emit verdictEchoed(point_.sequence, s.decision);
        }
    }
    if (point_.outstanding && s.remaining != point_.remaining) {
        // 正常进给与断线补记必须接受同样的批号、盘序、实物盘号和计数证据。
        const auto proof = plc::RecoveryManager::reconcile(point_, s, r.value(13) != 0, r.value(25));
        if (proof.action != plc::RecoveryDecision::Confirm) {
            interrupt("分拣反馈冲突，未登记放盘。" + proof.reason, "PLACEMENT_CONFLICT");
            return;
        }
        const bool ng = point_.decision == Command::Ng;
        if (point_.product != vision::Product::Round)
            emit placed(point_.batch, point_.sequence, point_.carrier, ng ? s.stored : 0);
        point_.outstanding = false;
        point_.remaining = s.remaining;
        point_.stored = s.stored;
    }
    if (s.state == BatchState::Stopped) {
        if (point_.outstanding) {
            interrupt("停止后仍有未确认的载盘。");
            return;
        }
        finish();
        emit stopped();
        return;
    }
    if (s.running()) {
        emit progress(s.saved, point_.target,
                      QString("批次 %1    ·    %2    ·    已拍齐 %3 / %4 盘    ·    NG 台 %5 盘")
                          .arg(point_.batch).arg(progressLabel(s)).arg(s.saved)
                          .arg(point_.target).arg(s.stored));
        if (s.slotMode && s.phase >= 5) {
            handleSlot(s, r.value(25));
            return;
        }
        if (s.waiting && s.waiting != point_.sequence) {
            if (point_.outstanding || s.waiting != point_.sequence + 1 ||
                s.remaining != point_.remaining || s.stored != point_.stored || !s.remaining ||
                (point_.product != vision::Product::Round && r.value(25) + s.remaining != plc::MaxTrays + 1)) {
                interrupt("上一盘未确认，或当前盘号、余料、暂存数量不符。");
                return;
            }
            if (s.slotMode && published_ != s.waiting) {
                requestCamera(plc::CameraOp::Publish, s.waiting, r.value(25));
                return;
            }
            point_.sequence = s.waiting;
            point_.carrier = point_.product == vision::Product::Round ? 0 : r.value(25);
            point_.decision = Command::Poll;
            point_.outstanding = true;
            point_.acknowledged = point_.echoed = point_.readyRecorded = false;
            emit imageReady(point_.sequence, point_.carrier, s.remaining, s.stored);
        }
        return;
    }
    if (!s.ready() || point_.sequence != point_.target || point_.outstanding) {
        interrupt("PLC 未完成逐盘分拣。");
        return;
    }
    finish();
    emit sorted(s.stored);
}

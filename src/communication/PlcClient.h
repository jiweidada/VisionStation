#pragma once

#include "recovery/RecoveryManager.h"
#include <QModbusTcpClient>
#include <QTimer>

class PlcClient : public QObject {
    Q_OBJECT
public:
    explicit PlcClient(QObject *parent);
    QString prepare(int count, vision::Product product=vision::Product::Round);
    void start();
    void baselineSaved();
    void cameraDone(quint64 timestamp, const QString &error = {}, const QString &code = {});
    bool slotMode() const { return point_.slotMode; }
    void recoverySaved(quint64 generation);
    void resume(const plc::Checkpoint &checkpoint);
    void submit(int sequence, plc::Command decision);
    void stop();
    void stopAfterStorageFailure();
    bool busy() const { return active_; }
    quint32 batchId() const { return point_.batch; }

signals:
    void progress(int saved, int total, QString status);
    void baseline(int remaining, int stored);
    void cameraRequested(plc::CameraTask task);
    void imageReady(int sequence, int carrier, int remaining, int stored);
    void verdictWritten(int sequence, int command);
    void verdictAcknowledged(int sequence, int command);
    void verdictEchoed(int sequence, int command);
    void placed(quint32 batch, int sequence, int carrier, int ngSlot);
    void reconnecting(int attempt, QString reason);
    void communicationRestored();
    void incident(QString code, QString message, int sequence);
    void recoveryChecked(quint64 generation, QString reason);
    void reconciled(QString reason);
    void interrupted(QString reason);
    void sorted(int stored);
    void failed(QString message);
    void stopped();

private:
    void connectLink();
    void retry(const QString &message);
    void exchange(plc::Command command);
    void receive(const QModbusDataUnit &data);
    void nextRequest();
    void requestCamera(plc::CameraOp op, int sequence = 0, int carrier = 0, int slot = 0);
    void handleSlot(const plc::BatchStatus &status, int carrier);
    void finish();
    void fail(const QString &message, const QString &code = "PLC_REJECTED");
    void interrupt(const QString &message, const QString &code = "STATE_CONFLICT");
    QModbusTcpClient client_;
    QTimer timer_, deadline_, retryTimer_;
    plc::Checkpoint point_;
    plc::Command pending_ = plc::Command::Poll;
    quint64 generation_ = 0;
    int attempts_ = 0;
    bool active_ = false, started_ = false, stopSent_ = false;
    bool storageFailed_ = false, checking_ = false, savingBaseline_ = false, baselineSaved_ = false;
    bool savingCheck_ = false, checkSaved_ = false;
    bool cameraBusy_ = false, cameraOpen_ = false, armed_ = false, manualResume_ = false;
    int slotSequence_ = 0, slotIndex_ = 0, published_ = 0;
    quint64 savedStamp_ = 0;
    plc::CameraTask task_{};
};

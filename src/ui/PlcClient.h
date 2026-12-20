#pragma once

#include "PlcProtocol.h"
#include <QModbusTcpClient>
#include <QTimer>

// Qt 联机入口。Modbus 只传任务和进度，图像通过本机批次目录交接。
class PlcClient : public QObject {
    Q_OBJECT
public:
    explicit PlcClient(QObject *parent);
    QString prepare(int count);
    void start();
    void submit(int sequence, plc::Command decision);
    void stop();
    bool busy() const { return active_; }

signals:
    void progress(int saved, int total, QString status);
    void imageReady(int sequence);
    void sorted(int stored);
    void failed(QString message);
    void stopped();

private:
    void exchange(plc::Command command);
    void receive(const QModbusDataUnit &data);
    void nextRequest();
    void finish();
    void fail(const QString &message);
    QModbusTcpClient client_;
    QTimer timer_, deadline_;
    quint32 batch_ = 0;
    quint16 count_ = 0, announced_ = 0;
    plc::Command pending_ = plc::Command::Poll;
    bool checked_ = false;
    bool active_ = false, stopping_ = false, stopSent_ = false;
};

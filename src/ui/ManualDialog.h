#pragma once
#include "PlcProtocol.h"
#include <QDialog>
#include <QModbusTcpClient>
#include <QTimer>
#include <array>

class QLabel;
class QPushButton;

// 调试只发动作号，最终裁决和互锁均在 Webots 控制器。
class ManualDialog final : public QDialog {
public:
    explicit ManualDialog(QWidget *parent, vision::Product product = vision::Product::Round);
    ~ManualDialog() override;

private:
    void exchange(plc::Command command = plc::Command::Poll, int action = 0);
    void showState(const QModbusDataUnit &data);
    void offline(const QString &text);
    void disableControls();
    QModbusTcpClient client_;
    vision::Product product_;
    QTimer poll_;
    QLabel *mode_, *snapshot_, *result_, *cylinders_;
    QPushButton *manual_, *automatic_, *folder_;
    std::array<QPushButton *, plc::ActionCount> actions_{};
    quint32 lastId_ = 0, pendingId_ = 0;
    plc::Command queuedOp_ = plc::Command::Poll;
    int queuedAction_ = 0;
    bool inFlight_ = false, online_ = false;
};

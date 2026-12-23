#include "StationWindow.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

void StationWindow::checkRecovery()
{
    scanRecovery_ = true;
    controller_.checkUnfinished();
}

void StationWindow::bindRecovery()
{
    connect(recover_, &QPushButton::clicked, this, &StationWindow::openRecovery);
    connect(&controller_, &StationController::offlineInterrupted, this, [this](int count) {
        if (running() || !controller_.unfinished().empty()) return;
        footer_->setText(QString("上次有 %1 个离线任务异常中断，已保留完成的盘。可在「历史查询」查看，核对原图后重新检测。").arg(count));
        footer_->setToolTip(footer_->text());
    });
    connect(&controller_, &StationController::recoveryListChanged, this, [this](const QString &error) {
        updateRecovery();
        if (!error.isEmpty()) {
            showError("未能查询上次任务。" + error);
            recover_->setText("重新查询");
            recover_->show();
        } else if (!running() && !controller_.unfinished().empty()) {
            const auto &old = controller_.unfinished().front();
            const auto detail = old.reason.isEmpty() ? QString("上次任务没有正常结束。") : old.reason;
            footer_->setText(detail + "  点击「任务恢复」核对。");
            footer_->setToolTip(footer_->text());
            setStationState("待核对",Tone::Warning);
        } else if (!running() && controller_.unfinished().empty() && state_->text().contains("待核对")) {
            clearBatch(false);
        }
    });
    connect(&controller_, &StationController::recoveryStatus, this, [this](const QString &message) {
        setStationState(message.contains("正在重连") ? "重连中" : "状态核对",Tone::Warning);
        footer_->setText(message);
        footer_->setToolTip(message);
    });
    connect(&controller_, &StationController::progress, this, [this] {
        if (state_->text().contains("状态核对") || state_->text().contains("重连中"))
            setStationState("联机分拣",Tone::Busy);
    });
}

void StationWindow::updateRecovery()
{
    if (!scanRecovery_)
        return;
    const auto &pending = controller_.unfinished();
    recover_->setVisible(!pending.empty());
    recover_->setText(QString("任务恢复 · %1").arg(pending.size()));
    if (running())
        return;
    bool blocked = false;
    for (const auto &item : pending)
        if (item.product == product() && source_->currentIndex() == 1)
            blocked = true;
    for (auto button : {start_, debug_}) {
        button->setEnabled(!blocked);
        button->setToolTip(blocked ? "请先核对该工位未结束的联机批次" : QString());
    }
}

void StationWindow::openRecovery()
{
    if (running())
        return;
    const auto pending = controller_.unfinished();
    if (pending.empty()) {
        checkRecovery();
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle("任务恢复");
    dialog.setMinimumWidth(510);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24,22,24,20);
    layout->setSpacing(15);
    auto *title = new QLabel("核对未结束的联机批次");
    title->setStyleSheet("font-size:18px;font-weight:bold;color:#191919");
    layout->addWidget(title);
    auto *list = new QComboBox;
    for (const auto &item : pending)
        list->addItem(QString("%1    ·    %2").arg(vision::spec(item.product).name, item.number));
    layout->addWidget(list);
    auto *info = new QLabel;
    info->setWordWrap(true);
    info->setTextFormat(Qt::PlainText);
    info->setStyleSheet("background:#f2f2f2;color:#303030;border-radius:6px;padding:14px;");
    layout->addWidget(info);
    auto render = [=](int i) {
        const auto &item = pending.at(i);
        const auto receipts = item.product == vision::Product::Round ? QString("仅有累计数") :
                              QString("%1 条放盘回执").arg(item.confirmed);
        info->setText(QString("PLC 批号 %1    ·    已处理 %2 / %3 盘    ·    %4\n%5")
            .arg(item.plcBatch).arg(item.processed).arg(item.planned).arg(receipts)
            .arg(item.reason.isEmpty() ? "上次未保存结束状态。" : item.reason));
    };
    connect(list, &QComboBox::currentIndexChanged, &dialog, render);
    render(0);
    auto *note = new QLabel("请核对工位、夹紧状态、当前槽位、余料和 NG 台。核对通过后，可能重拍尚未确认的当前槽，或补交已保存的整盘判定并继续分拣。终止记录不会停止设备。");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *buttons = new QDialogButtonBox;
    auto *resume = buttons->addButton("核对并继续", QDialogButtonBox::AcceptRole);
    resume->setObjectName("confirmResume");
    auto *close = buttons->addButton("终止本地记录", QDialogButtonBox::DestructiveRole);
    auto *cancel = buttons->addButton("稍后处理", QDialogButtonBox::RejectRole);
    cancel->setDefault(true);
    layout->addWidget(buttons);
    connect(resume, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(close, &QPushButton::clicked, &dialog, [&dialog] { dialog.done(2); });
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    const int choice = dialog.exec();
    if (!choice)
        return;
    const auto &item = pending.at(list->currentIndex());
    if (choice == 2) {
        const auto answer = QMessageBox::warning(this, "确认终止本地记录",
            "仅关闭本地批次，不发送任何设备指令。请确认设备已安全停下、盘位已核对，且无需再接续本批。是否终止？",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes && !controller_.abandon(item.key))
            showError("任务列表正在刷新，请稍后再试。");
        return;
    }
    source_->setCurrentIndex(1);
    selectProduct(item.product, item.mode);
    count_->setValue(item.planned);
    clearBatch(false);
    if (!controller_.resume(item.key)) {
        showError("任务列表正在刷新，请稍后再试。");
        return;
    }
    setBusy(true);
    setStationState("状态核对",Tone::Warning);
    footer_->setText("正在读取原批次和配方，核对 PLC 状态…");
    folder_->setText(QDir(StationController::captureRoot(item.product))
                     .filePath(QString("batch_%1").arg(item.plcBatch)));
}

#pragma once

#include "BatchWorker.h"
#include "PlcClient.h"
#include <QWidget>
#include <array>

class QLabel;
class QPushButton;
class QLineEdit;
class QTableWidget;
class QProgressBar;
class QComboBox;
class QSpinBox;
class Preview;

class StationWindow : public QWidget {
public:
    explicit StationWindow(QString outputRoot, QWidget *parent = nullptr);
    ~StationWindow() override;
    void start();
    bool running() const { return worker_ != nullptr || plc_.busy(); }
    bool complete() const { return !resultDir_.isEmpty() && !running() && runError_.isEmpty() && !stopped_; }
    void selectRow(int row);
    void setFolder(const QString &path);
private:
    void runDetection();
    void finishRun();
    void chooseReference();
    void clearBatch(bool previewFirst = true);
    void setBusy(bool busy);
    void updateProgress();
    void showTask(const vision::TaskRecord &task);
    void addRow(const vision::TaskRecord &task);
    void display(bool original);
    void showError(const QString &text);

    QString outputRoot_, resultDir_;
    QString offlineFolder_, runError_;
    bool stopped_ = false;
    int stored_ = 0;
    PlcClient plc_{this};
    QComboBox *source_;
    QSpinBox *count_;
    BatchWorker *worker_ = nullptr;
    QLineEdit *folder_;
    QComboBox *recipe_;
    QPushButton *browse_, *start_, *open_, *original_, *marked_, *debug_;
    QLabel *state_, *filename_, *progressText_, *footer_, *description_, *size_;
    QProgressBar *bar_;
    QTableWidget *table_;
    Preview *preview_;
    std::array<QLabel *, 4> metrics_;
    std::array<QLabel *, 3> steps_;
    std::vector<vision::TaskRecord> tasks_;
    int total_ = 0, ok_ = 0, ng_ = 0, failed_ = 0, saveErrors_ = 0;
};

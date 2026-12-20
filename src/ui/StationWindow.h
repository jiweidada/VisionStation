#pragma once

#include "BatchWorker.h"
#include "PlcClient.h"
#include "execution/storage/BatchStorage.h"
#include <QWidget>
#include <array>

class QLabel;
class QPushButton;
class QLineEdit;
class QTableWidget;
class QTreeWidget;
class QProgressBar;
class QComboBox;
class QSpinBox;
class QVBoxLayout;
class QCheckBox;
class TrayMap;
class ImageViewer;
class ProductDialog;

class StationWindow : public QWidget {
    Q_OBJECT
public:
    explicit StationWindow(QString outputRoot, QWidget *parent = nullptr);
    ~StationWindow() override;
    void start();
    bool running() const { return worker_ != nullptr || plc_.busy(); }
    bool complete() const { return !resultDir_.isEmpty() && !running() && runError_.isEmpty() && !stopped_; }
    void selectRow(int row);
    void selectProduct(vision::Product product, vision::InspectionMode mode);
    void setFolder(const QString &path);
signals:
    void compactChanged(bool compact);
protected:
    void resizeEvent(QResizeEvent *event) override;
private:
    vision::Product product() const;
    bool electronics() const { return product()!=vision::Product::Round; }
    vision::Recipe selectedRecipe() const;
    void editLimits();
    void switchRecipe();
    void buildTrayTree(QVBoxLayout *side);
    void appendTray(const vision::TaskRecord &task, const QString &verdict, const QString &color);
    void reviewTray(int row, int frame=-1, bool follow=false);
    void reviewSlot(int index, bool enlarge);
    void showLarge();
    void syncDialog(bool keepView);
    void previewTray(const std::filesystem::path &folder);
    const vision::TaskRecord *activeTray() const;
    void showMeasurements(const vision::FrameRecord &frame);
    void runDetection();
    void finishRun();
    void chooseReference();
    void clearBatch(bool previewFirst = true);
    void setBusy(bool busy);
    void updateProgress();
    void showTask(const vision::TaskRecord &task);
    void addRow(const vision::TaskRecord &task);
    void display(bool original, bool keepView=false);
    void showError(const QString &text);

    QString outputRoot_, resultDir_;
    QString runError_;
    bool stopped_ = false;
    bool compact_ = false;
    int stored_ = 0;
    PlcClient plc_{this};
    QComboBox *source_;
    QSpinBox *count_;
    BatchWorker *worker_ = nullptr;
    QLineEdit *folder_;
    QComboBox *recipe_;
    QComboBox *mode_;
    QPushButton *limits_;
    std::array<vision::Tolerances,5> tolerances_{};
    std::array<QString,5> folders_;
    QTreeWidget *tree_;
    TrayMap *map_;
    QPushButton *expand_, *enlarge_;
    QCheckBox *follow_;
    ProductDialog *dialog_=nullptr;
    int reviewRow_=-1;
    vision::TaskRecord beforeRun_;
    QLabel *lotTitle_, *reading_;
    QPushButton *browse_, *start_, *open_, *original_, *marked_, *debug_;
    QLabel *state_, *filename_, *progressText_, *footer_, *description_, *size_;
    QProgressBar *bar_;
    QTableWidget *table_;
    ImageViewer *preview_;
    std::array<QLabel *, 4> metrics_;
    std::array<QLabel *, 3> steps_;
    std::vector<vision::TaskRecord> tasks_;
    std::vector<vision::TrayPlacement> placements_;
    int total_ = 0, ok_ = 0, ng_ = 0, failed_ = 0, saveErrors_ = 0;
};

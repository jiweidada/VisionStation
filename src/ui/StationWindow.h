#pragma once

#include "application/StationController.h"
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
class QHBoxLayout;
class QCheckBox;
class TrayMap;
class ImageViewer;
class ProductDialog;

class StationWindow : public QWidget {
    Q_OBJECT
public:
    explicit StationWindow(QString outputRoot, QWidget *parent = nullptr, QString databasePath = {});
    void start();
    void checkRecovery();
    bool running() const { return controller_.running(); }
    bool complete() const { return controller_.complete(); }
    void selectRow(int row);
    void selectProduct(vision::Product product, vision::InspectionMode mode);
    void setFolder(const QString &path);
signals:
    void compactChanged(bool compact);
protected:
    void resizeEvent(QResizeEvent *event) override;
private:
    void buildLayout();
    QWidget *buildHeader();
    QWidget *buildToolbar();
    QWidget *buildPreview();
    QWidget *buildResults();
    void bindActions();
    void buildManagement(QHBoxLayout *bottom);
    void openHistory(const QString &key = {});
    void refreshProfiles(qint64 selected);
    void manageRecipes();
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
    void bindController();
    void bindRecovery();
    void updateRecovery();
    void openRecovery();
    void showPlacement(int sequence, int carrier, int ngSlot);
    void showSummary();
    void chooseReference();
    void clearBatch(bool previewFirst = true);
    void setBusy(bool busy);
    enum class Tone { Ready, Busy, Warning, Error };
    void setStationState(const QString &text, Tone tone = Tone::Ready);
    void updateProgress();
    void showTask(const vision::TaskRecord &task);
    void addRow(const vision::TaskRecord &task);
    void display(bool original, bool keepView=false);
    void showError(const QString &text);

    StationController controller_;
    bool compact_ = false;
    QComboBox *source_;
    QSpinBox *count_;
    QLabel *folderLabel_;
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
    QPushButton *recover_;
    QPushButton *profiles_;
    bool scanRecovery_ = false;
    QLabel *state_, *filename_, *progressText_, *footer_, *description_, *size_;
    QProgressBar *bar_;
    QTableWidget *table_;
    ImageViewer *preview_;
    std::array<QLabel *, 4> metrics_;
    std::array<QLabel *, 3> steps_;
    int previewTotal_ = 0;
};

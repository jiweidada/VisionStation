#pragma once

#include "database/HistoryRepository.h"
#include <QImage>
#include <QWidget>

class QComboBox;
class QCheckBox;
class QGridLayout;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class ImageViewer;

namespace history::ui {
class Jobs;

class ReviewPage final : public QWidget {
    Q_OBJECT
public:
    explicit ReviewPage(QWidget *parent = nullptr);
    ~ReviewPage() override;
    void display(const Review &result, const Filter &filter, bool local, bool recheckEnabled);
    void clear();

signals:
    void back();
    void recheckRequested(QString key);
    void showSource(QString key);

private:
    QWidget *buildNavigator();
    QWidget *buildViewer();
    QWidget *buildDetails();
    void selectTray(int row);
    void selectPart(int index);
    void loadImages(const QString &original, const QString &marked, const SourceInfo &stamp);
    void showLayer(bool keepView);
    void updateRecord();
    void updateEvents();

    Jobs *jobs_;
    Review review_;
    Filter filter_;
    int tray_ = -1, part_ = -1;
    QLabel *title_, *summary_, *issue_, *trayTitle_, *slotTitle_, *imageNote_, *slotSummary_;
    QLabel *noParts_, *noMeasures_, *coordinate_;
    QGridLayout *grid_;
    QTableWidget *trays_, *measures_;
    QTabWidget *tabs_;
    QPlainTextEdit *record_, *events_;
    QCheckBox *rawRecipe_, *rawEvents_;
    QComboBox *findings_;
    QPushButton *original_, *marked_;
    QPushButton *recheck_, *sourceBatch_;
    ImageViewer *viewer_;
    QImage source_, overlay_;
    QString sourcePath_, markedPath_, sourceNote_;
    SourceInfo stamp_;
};

} // namespace history::ui

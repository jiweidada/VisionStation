#pragma once

#include "database/HistoryRepository.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTableWidget;

namespace history::ui {
class Jobs;
class ReviewPage;

class HistoryWindow final : public QWidget {
    Q_OBJECT
public:
    explicit HistoryWindow(const QString &stationFile, QWidget *parent = nullptr);
    ~HistoryWindow() override;
    void openFile(const QString &file);
    void showRun(const QString &key);
    void enableRecheck() { recheckEnabled_ = true; }
signals:
    void recheckRequested(QString key);

private:
    QWidget *buildList();
    QWidget *buildFilters();
    Filter criteria() const;
    void resetFilters();
    void refreshRecipes(bool keepVersion);
    void query(int index);
    void showPage(const Page &page);
    void setBusy(bool busy, const QString &message);
    void openBatch();
    void saveCsv();
    void notice(const QString &text, bool error = false);

    const QString stationFile_;
    QString file_;
    QString requestedKey_;
    bool recheckEnabled_ = false;
    Filter applied_;
    Page page_;
    Jobs *jobs_;
    QStackedWidget *pages_;
    QWidget *list_;
    ReviewPage *review_;
    QLabel *source_, *message_, *position_, *stats_, *empty_;
    QCheckBox *dates_;
    QDateTimeEdit *from_, *through_;
    QLineEdit *number_;
    QComboBox *product_, *recipe_, *version_, *status_, *verdict_, *defect_, *runType_;
    QTableWidget *table_;
    QPushButton *prev_, *next_, *reviewButton_, *export_, *local_;
};
} // namespace history::ui

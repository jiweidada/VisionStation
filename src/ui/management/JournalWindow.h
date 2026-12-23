#pragma once
#include "database/Journal.h"
#include "ui/history/HistoryWidgets.h"

class JournalWindow final : public QWidget {
    Q_OBJECT
public:
    JournalWindow(const QString &file, QWidget *parent);
    void reload(int page = 0);

signals:
    void openBatch(QString runKey);
    void changed();

private:
    void showRecords(const station::LogPage &page, qint64 selected);
    void selectRow();
    void handle(bool clear);
    QString file_;
    history::ui::Jobs jobs_;
    station::LogPage page_;
    int index_ = 0;
    QTabBar *tabs_;
    QLineEdit *search_, *note_;
    QCheckBox *active_, *time_;
    QDateTimeEdit *from_, *through_;
    QTableWidget *table_;
    QPlainTextEdit *details_;
    QLabel *summary_, *pageText_, *message_;
    QPushButton *ack_, *clear_, *prev_, *next_, *review_;
};

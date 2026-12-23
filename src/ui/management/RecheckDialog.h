#pragma once
#include "database/HistoryRepository.h"
#include "database/RecipeStore.h"
#include "ui/history/HistoryWidgets.h"

class RecheckDialog final : public QDialog {
public:
    RecheckDialog(QString file, QString output, QString source, QWidget *parent);
    QString resultKey() const { return resultKey_; }
    void reject() override;
private:
    void run();
    void compare(const history::Review &result);
    void selectVersion();
    history::ui::Jobs jobs_;
    QString file_, output_, resultKey_;
    history::Review source_;
    QList<station::Profile> profiles_;
    bool working_=false;
    QComboBox *versions_;
    QTableWidget *table_;
    QPushButton *start_, *open_, *cancel_;
    QLabel *message_;
    QProgressBar *progress_;
};

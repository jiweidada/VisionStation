#pragma once
#include "database/RecipeStore.h"
#include <QDialog>

class QComboBox;
class QTableWidget;
class QLabel;
class QPushButton;

class RecipeDialog final : public QDialog {
public:
    RecipeDialog(const QString &file, vision::Product product, const QString &reference,
                 qint64 initial, QWidget *parent);
    qint64 selected() const;
private:
    void refresh(qint64 version = 0);
    void showVersions(qint64 version = 0);
    void compare();
    void edit(bool create, bool copy);
    void restore();
    void report(const QString &message, bool error = true);
    const station::Profile *lookup(qint64 id) const;
    QString file_, reference_;
    QList<station::Profile> profiles_;
    QComboBox *product_, *name_, *other_;
    QTableWidget *versions_, *parameters_;
    QLabel *message_, *heading_;
    QPushButton *edit_, *copy_, *restore_, *use_;
};

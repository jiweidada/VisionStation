#include "StationWindow.h"
#include "history/HistoryWindow.h"
#include "management/JournalWindow.h"
#include "management/RecipeDialog.h"
#include "management/RecheckDialog.h"

namespace {
using namespace history::ui;

class AlarmButton final : public QPushButton {
public:
    AlarmButton(const QString &file) : QPushButton("报警与日志"), file_(file)
    {
        setObjectName("openJournal");
        stationui::decorateAction(this);
        setCursor(Qt::PointingHandCursor);
    }
    void refresh()
    {
        jobs_.start([file=file_] {
            station::LogFilter query;
            query.activeOnly=true;
            return station::Journal::read(file,query);
        },[this](const station::LogPage &page) {
            const bool error=!page.error.isEmpty();
            stationui::decorate(this,"bell-ring",error || page.active ? stationui::warning : stationui::ink,17);
            setText(error ? "日志异常" : page.active ? QString("未解除报警  %1").arg(page.active) : "报警与日志");
            setStyleSheet(error || page.active ?
                "QPushButton{background:#fff0db;color:#9b400b;border:1px solid #efc395;font-weight:bold;}" : "");
            setToolTip(error ? page.error.toHtmlEscaped() :
                       page.rows.isEmpty() ? "查看报警、操作与系统记录" : page.rows.first().message.toHtmlEscaped());
        },[this](const QString &s){setToolTip(s.toHtmlEscaped());});
    }
private:
    QString file_;
    Jobs jobs_;
};

void present(QWidget *window)
{
    if (window->isMinimized()) window->showNormal();
    else window->show();
    window->raise();
    window->activateWindow();
}
} // namespace

void StationWindow::buildManagement(QHBoxLayout *bottom)
{
    auto *log=new AlarmButton(controller_.databasePath());
    bottom->addWidget(log);
    connect(&controller_,&StationController::journalChanged,log,&AlarmButton::refresh);
    connect(&controller_,&StationController::finished,log,&AlarmButton::refresh);
    connect(log,&QPushButton::clicked,this,[this,log] {
        auto *w=findChild<JournalWindow *>();
        if (!w) {
            w=new JournalWindow(controller_.databasePath(),this);
            w->setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
            w->setAttribute(Qt::WA_DeleteOnClose);
            connect(w,&JournalWindow::openBatch,this,&StationWindow::openHistory);
            connect(w,&JournalWindow::changed,log,&AlarmButton::refresh);
        } else if (w->isEnabled()) w->reload();
        present(w);
    });
    log->refresh();
    profiles_=history::ui::button("配方管理","openProfiles");
    bottom->addWidget(profiles_);
    connect(profiles_,&QPushButton::clicked,this,&StationWindow::manageRecipes);
    auto *historyButton=history::ui::button("历史查询","openHistory");
    bottom->addWidget(historyButton);
    connect(historyButton,&QPushButton::clicked,this,[this]{openHistory();});
}

void StationWindow::openHistory(const QString &key)
{
    auto *w=findChild<history::ui::HistoryWindow *>();
    if (!w) {
        w=new history::ui::HistoryWindow(controller_.databasePath(),this);
        w->setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->enableRecheck();
        connect(w,&history::ui::HistoryWindow::recheckRequested,this,[this,w](const QString &source) {
            if (running()) {
                QMessageBox::information(w,"离线复检","当前有生产任务，请在结束后复检。");
                return;
            }
            RecheckDialog dialog(controller_.databasePath(),controller_.outputRoot(),source,w);
            if (dialog.exec()==QDialog::Accepted && !dialog.resultKey().isEmpty())
                w->showRun(dialog.resultKey());
        });
    }
    if (!key.isEmpty()) w->showRun(key);
    present(w);
}

void StationWindow::refreshProfiles(qint64 selected)
{
    QList<station::Profile> profiles;
    try {
        profiles=station::RecipeStore::list(controller_.databasePath(),true);
    } catch (const std::exception &e) {
        footer_->setText("配方读取失败 · " + QString::fromUtf8(e.what()));
        return;
    }
    const QSignalBlocker block(recipe_);
    const auto previous=recipe_->currentData(Qt::UserRole+2).toLongLong();
    const auto previousId=recipe_->currentData(Qt::UserRole+4).toLongLong();
    for (int i=recipe_->count()-1;i>=0;--i)
        if (recipe_->itemData(i,Qt::UserRole+2).isValid()) recipe_->removeItem(i);
    int target=-1;
    for (const auto &p : std::as_const(profiles)) {
        const int index=recipe_->count()-1;
        const auto &spec=vision::spec(p.recipe.product);
        const auto text=QString("%1 · V%2").arg(p.name).arg(p.version);
        recipe_->insertItem(index,text,p.recipe.product==vision::Product::Round ? p.reference : QString::fromUtf8(spec.key));
        recipe_->setItemData(index,int(p.recipe.product),Qt::UserRole+1);
        recipe_->setItemData(index,p.versionId,Qt::UserRole+2);
        const auto &t=p.recipe.limits;
        recipe_->setItemData(index,QVariantList{t.span,t.pitch,t.offset},Qt::UserRole+3);
        recipe_->setItemData(index,p.id,Qt::UserRole+4);
        recipe_->setItemData(index,QString::fromUtf8(spec.name)+"    "+text,Qt::ToolTipRole);
        if (selected ? p.versionId==selected : previousId && p.id==previousId) target=index;
    }
    if (target>=0) recipe_->setCurrentIndex(target);
    else if (previous) recipe_->setCurrentIndex(source_->currentIndex());
    if (selected || previous!=recipe_->currentData(Qt::UserRole+2).toLongLong()) switchRecipe();
}

void StationWindow::manageRecipes()
{
    if (running()) return;
    const auto initial=recipe_->currentData(Qt::UserRole+2).toLongLong();
    RecipeDialog dialog(controller_.databasePath(),product(),
                        electronics() ? recipe_->itemData(0).toString() : recipe_->currentData().toString(),initial,this);
    dialog.setAttribute(Qt::WA_DontShowOnScreen,testAttribute(Qt::WA_DontShowOnScreen));
    const auto selected=dialog.exec()==QDialog::Accepted ? dialog.selected() : 0;
    refreshProfiles(selected);
    if (selected && recipe_->currentData(Qt::UserRole+2).toLongLong()==selected)
        controller_.logAction("USE_RECIPE",recipe_->currentText(),"SUCCESS",{{"版本编号",selected}});
}

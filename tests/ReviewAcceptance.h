#pragma once

#include "ui/StationWindow.h"
#include "ui/TrayMap.h"
#include "ui/ImageViewer.h"
#include "ui/ProductDialog.h"
#include <QtWidgets>
#include <cmath>

// 仅运行本进程的隐藏测试窗口。以缩略图到达为准，不能假定 16 张原图能在固定延时内读取。
template<class Predicate>
inline bool waitUntil(Predicate ready,int timeout=8000) {
    QElapsedTimer elapsed;
    elapsed.start();
    do {
        QCoreApplication::processEvents(QEventLoop::AllEvents,20);
        if (ready()) return true;
        QThread::msleep(5);
    } while (elapsed.elapsed()<timeout);
    return false;
}

inline bool allThumbnailsReady(StationWindow &window) {
    auto *map=window.findChild<TrayMap *>();
    return waitUntil([map]{
        if (!map || !map->count()) return false;
        for(int i=0;i<map->count();++i) if(!map->loaded(i)) return false;
        return true;
    });
}

namespace review_test {
inline void require(bool condition,const char *message) {
    if (!condition) throw std::runtime_error(message);
}

inline void checkZoom(ImageCanvas &canvas) {
    const auto fit=canvas.scale();
    require(!canvas.image().isNull() && canvas.fitted(),"No initial fit");
    const QPointF center=canvas.rect().center();
    const QPointF anchor=center+QPointF(13,10);
    const auto original=canvas.imageAt(anchor);
    QWheelEvent wheel(anchor,canvas.mapToGlobal(anchor),{},QPoint(0,1200),Qt::NoButton,
                      Qt::NoModifier,Qt::NoScrollPhase,false);
    QApplication::sendEvent(&canvas,&wheel);
    require(canvas.scale()>fit && QLineF(original,canvas.imageAt(anchor)).length()<.01,"Zoom anchor drift");
    const auto before=canvas.imageAt(center);
    auto send=[&](QEvent::Type type,QPointF at,Qt::MouseButton btn,Qt::MouseButtons down){
        QMouseEvent event(type,at,canvas.mapToGlobal(at),btn,down,Qt::NoModifier);
        QApplication::sendEvent(&canvas,&event);
    };
    send(QEvent::MouseButtonPress,center,Qt::LeftButton,Qt::LeftButton);
    const auto drag=center+QPointF(58,23);
    send(QEvent::MouseMove,drag,Qt::NoButton,Qt::LeftButton);
    send(QEvent::MouseButtonRelease,drag,Qt::LeftButton,Qt::NoButton);
    require(QLineF(before,canvas.imageAt(drag)).length()<.01,"Drag displaced image by wrong distance");
    send(QEvent::MouseButtonDblClick,center,Qt::LeftButton,Qt::LeftButton);
    require(canvas.fitted() && std::abs(canvas.scale()-fit)<.001,"Failed to restore fit");
}

inline bool sameImage(const QImage &displayed,const QString &path) {
    const QImage expected(path);
    return !expected.isNull() && expected.convertToFormat(QImage::Format_RGB32)==displayed.convertToFormat(QImage::Format_RGB32);
}

inline void run(StationWindow &w,QString source,const QString &output) {
    require(QDir().mkpath(output),"Cannot create test root");
    auto *tree=w.findChild<QTreeWidget *>("trayTree");
    auto *map=w.findChild<TrayMap *>();
    auto *embedded=w.findChild<ImageViewer *>("embeddedViewer");
    require(tree && embedded && map,"Missing review UI");
    auto *recipe=w.findChild<QComboBox *>("recipe");
    auto *mode=w.findChild<QComboBox *>("inspectionMode");
    auto *limits=w.findChild<QPushButton *>("limits");
    auto *start=w.findChild<QPushButton *>("primary");
    require(!w.windowIcon().isNull() && start && !start->icon().isNull() && limits && !limits->icon().isNull(),
            "Missing station toolbar icons");
    auto checkToolbar=[&] {
        require(recipe && recipe->isVisible() && mode && mode->isVisible() &&
                recipe->width()>=170 && mode->width()>=115 &&
                recipe->geometry().right()<mode->x() && mode->geometry().right()<limits->x() &&
                limits->geometry().right()<start->x(), "Recipe and action controls overlap");
        QStyleOptionComboBox option;
        option.initFrom(mode);
        const auto textRect=mode->style()->subControlRect(QStyle::CC_ComboBox,&option,QStyle::SC_ComboBoxEditField,mode);
        require(textRect.width()>=mode->fontMetrics().horizontalAdvance(mode->currentText()), "Inspection mode is clipped");
    };
    w.selectProduct(vision::Product::Lqfp48,vision::InspectionMode::Both);
    auto checkRun=[&]{
        w.start();
        require(waitUntil([&]{return !w.running();},40000) && w.complete(),"Batch did not finish");
    };
    auto save=[&](QWidget &window,const QString &file){
        QApplication::processEvents();
        require(window.grab().save(output+"/"+file+".png"),"Cannot capture preview");
    };
    w.resize(1370,874);
    if(QDir(source+"/lqfp48").exists()) source+="/lqfp48";
    w.setFolder(source);
    require(allThumbnailsReady(w),"Missing thumbnails before inspection");
    save(w,"ready");
    // 第一条 NG 一出现就选中它。其余四盘到达以及批次结束都不应抢走选中项。
    auto pin=QObject::connect(tree,&QTreeWidget::itemExpanded,tree,[&](QTreeWidgetItem *item){
        if (w.running() && tree->topLevelItemCount()==2 && item->childCount())
            tree->setCurrentItem(item->child(0));
    });
    checkRun();
    QObject::disconnect(pin);
    checkToolbar();
    require(tree->topLevelItemCount()==6,"Expected six actual trays");
    require(tree->currentItem()==tree->topLevelItem(1)->child(0) && map->currentIndex()==1,
            "Finishing a batch displaced an active review");
    auto *d=tree->topLevelItem(3);
    require(d->childCount()==1 && d->child(0)->text(0).contains("芯片方向错误"),"Wrong D tray");
    tree->setCurrentItem(d->child(0));
    require(map->currentIndex()==5 && allThumbnailsReady(w),"D 06 selection or decoding");
    save(w,"tray-d");
    auto *inlineView=embedded->findChild<ImageCanvas *>();
    require(inlineView && inlineView->image().size()==QSize(1024,1024),"No preview");
    checkZoom(*inlineView);
    // 连续切到两盘再切回，最终只接受最后一次请求的缩略图。
    w.selectRow(0);
    w.selectRow(1);
    tree->setCurrentItem(d->child(0));
    require(allThumbnailsReady(w) && map->currentIndex()==5 && embedded->target().has_value(),
            "Late thumbnails or wrong frame after rapid selection");
    auto *expand=w.findChild<QPushButton *>("expandIssues");
    require(expand,"Missing expand button");
    expand->click();
    require(!d->isExpanded(),"Collapse failed");
    expand->click();
    require(d->isExpanded(),"Expand failed");

    // 同一测试批次里的一盘含不同位置的五个 NG，一盘全合格，另一盘缺最后一张照片。
    QTemporaryDir fixture;
    require(fixture.isValid(),"Cannot create temporary images");
    const int mixed[]{3,2,1,5,1,4,1,1,1,1,1,6};
    for (int i=1;i<=3;++i) {
        const auto folder=fixture.path()+"/tray_00"+QString::number(i);
        require(QDir().mkpath(folder),"Fixture folder");
        for (int j=1;j<=(i==3 ? 11 : 12);++j) {
            auto fn=QString("/slot_%1.png").arg(j,2,10,QChar('0'));
            const int from=i==1 ? mixed[j-1] : 1;
            require(QFile::copy(source+"/tray_00"+QString::number(from)+fn,folder+fn),"Fixture input image");
        }
    }
    w.setFolder(fixture.path());
    checkRun();
    require(tree->topLevelItemCount()==3 && tree->topLevelItem(0)->childCount()==5 &&
            tree->topLevelItem(1)->childCount()==0 && tree->topLevelItem(2)->text(1)=="异常" &&
            tree->topLevelItem(2)->childCount()==1,"Wrong parents, duplicated products, or missing read error");
    require(map->currentIndex()==11 && embedded->image().isNull(),"Missing image retained stale pixels");
    const int bad[]{1,2,4,6,12};
    for (int i=0;i<5;++i) {
        auto *child=tree->topLevelItem(0)->child(i);
        require(child->data(0,Qt::UserRole).toInt()==bad[i]-1,"Wrong defect child");
        tree->setCurrentItem(child);
        require(map->currentIndex()==bad[i]-1 && map->verdict(bad[i]-1)==vision::Verdict::Ng,
                "Child row confused with slot number");
    }
    require(allThumbnailsReady(w),"Old thumbnails leaked into new batch");
    save(w,"multiple");
    auto *tile=map->findChild<QAbstractButton *>("slot_12");
    require(tile,"Missing slot 12");
    tile->click();
    auto *dialog=w.findChild<ProductDialog *>();
    require(dialog && dialog->isVisible() && dialog->windowTitle().contains("槽 12"),"Missing product popup");
    dialog->resize(1180,860);
    QApplication::processEvents();
    auto *canvas=dialog->findChild<ImageCanvas *>();
    require(canvas && canvas->image()==embedded->image(),"Images not coupled");
    checkZoom(*canvas);
    auto *locate=dialog->findChild<QPushButton *>("locate");
    require(locate && locate->isVisible(),"No defect location");
    locate->click();
    const auto scale=canvas->scale();
    const auto anchor=canvas->imageAt(canvas->rect().center());
    require(scale>1. && anchor.x()<canvas->image().width()*.5,"Defect location did not zoom to bent pin");
    save(*dialog,"pin-detail");
    for(auto *button:dialog->findChildren<QPushButton *>("toggle"))
        if (button->text()=="原图") button->click();
    require(sameImage(canvas->image(),source+"/tray_006/slot_12.png") && canvas->image()==embedded->image() &&
            canvas->scale()==scale && QLineF(anchor,canvas->imageAt(canvas->rect().center())).length()<.01,
            "Raw layer changed slot or lost viewport");
    dialog->findChild<QPushButton *>("prevSlot")->click();
    require(map->currentIndex()==10 && canvas->fitted() && sameImage(canvas->image(),source+"/tray_001/slot_11.png") &&
            !tree->currentItem()->parent(),"Good product navigation");
    dialog->findChild<QPushButton *>("nextSlot")->click();
    require(tree->currentItem()==tree->topLevelItem(0)->child(4),"Tree did not follow popup");
    dialog->close();
    auto *ok=map->findChild<QAbstractButton *>("slot_03");
    require(ok,"Missing OK tile");
    ok->click();
    require(dialog->isVisible() && dialog->windowTitle().contains("槽 03") &&
            sameImage(canvas->image(),source+"/tray_001/slot_03.png"),"Failed to open a good product");
    // 已看过的盘有缩略图缓存。同名原图被另一张有效图片替换后，切回时仍须重新核对。
    w.selectRow(1);
    require(allThumbnailsReady(w),"Second tray thumbnails missing");
    const auto replaced=fixture.path()+"/tray_001/slot_12.png";
    require(QFile::remove(replaced) && QFile::copy(source+"/tray_001/slot_12.png",replaced),
            "Failed to replace temporary thumbnail source");
    w.selectRow(0);
    auto *changed=map->findChild<QAbstractButton *>("slot_12");
    require(changed && waitUntil([&] {return changed->toolTip().contains("原图内容已改变") && map->loaded(10);}) &&
            !map->loaded(11) && map->verdict(11)==vision::Verdict::Ng,
            "Replaced source exposed a stale thumbnail or changed a verdict");
    w.selectProduct(vision::Product::Round,vision::InspectionMode::Defect);
    require(!dialog->isVisible() && !map->isVisible() && !tree->isVisible() &&
            w.findChild<QTableWidget *>("trays")->isVisible(),"Round tray regression");
    w.resize(1020,650);
    w.selectProduct(vision::Product::Soic16,vision::InspectionMode::Both);
    checkRun();
    w.selectRow(5);
    require(allThumbnailsReady(w) && map->count()==16,"Small screen SOIC");
    save(w,"compact");
    checkToolbar();
    require(map->grab().toImage().pixelColor(2,2).lightness()>220 &&
            inlineView->grab().toImage().pixelColor(2,2).lightness()>220,
            "Tray and preview backgrounds should stay light");
    require(w.size()==QSize(1020,650),"Compact layout exceeds minimum window size");
    for (auto *b:map->findChildren<QAbstractButton *>())
        require(map->rect().contains(b->geometry()),"Grid clips product thumbnails");

    auto *historyButton = w.findChild<QPushButton *>("openHistory");
    require(historyButton && historyButton->isEnabled(),"Missing history entry");
    historyButton->click();
    auto *history = w.findChild<QWidget *>("history");
    require(history && history->isWindow() && history->isVisible(),"History did not open");
    auto *batches = history->findChild<QTableWidget *>("historyBatches");
    require(batches && waitUntil([&] { return batches->rowCount() >= 3; }),"History used a different database");
    history->close();
    require(map->count()==16 && w.complete(),"History changed the current batch");

    auto *logs = w.findChild<QPushButton *>("openJournal");
    require(logs,"Missing logs entry");
    logs->click();
    auto *journal = w.findChild<QWidget *>("journalWindow");
    require(journal && waitUntil([&] { return journal->isEnabled(); }),"Log window unavailable");
    journal->findChild<QTabBar *>("journalTabs")->setCurrentIndex(1);
    require(waitUntil([&] { return journal->isEnabled() &&
        journal->findChild<QTableWidget *>("journalTable")->rowCount()>=6; }),"Missing production operations");
    journal->close();
    auto *profiles=w.findChild<QPushButton *>("openProfiles");
    require(profiles && profiles->isEnabled(),"Missing profile entry");
    QTimer::singleShot(0,&w,[&w] {
        if (auto *dialog=w.findChild<QDialog *>("recipeWindow")) {
            auto *apply=dialog->findChild<QPushButton *>("applyProfile");
            if (apply && apply->isEnabled()) apply->click(); else dialog->reject();
        }
    });
    profiles->click();
    checkToolbar();
    require(recipe->currentData(Qt::UserRole+2).toLongLong()>0 &&
            recipe->currentData(Qt::UserRole+1).toInt()==int(vision::Product::Soic16),
            "Main window did not switch to saved recipe");
    save(w,"managed");
}
} // namespace review_test

inline int verifyReview(StationWindow &window,const QString &source,const QString &output) {
    try {
        review_test::run(window,source,output);
        return 0;
    } catch (const std::exception &e) {
        qWarning("Review check failed: %s",e.what());
        window.grab().save(output+"/failed.png");
        return 6;
    }
}

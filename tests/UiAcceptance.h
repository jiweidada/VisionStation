#pragma once
#include "ui/StationWindow.h"
#include "ui/TrayMap.h"
#include <QLabel>
#include <QTableWidget>
#include <QTreeWidget>
#include <algorithm>

namespace {
inline bool expectedResults(const QTableWidget *table, bool online, bool six)
{
    if (!table || table->rowCount() != (online ? (six ? 6 : 3) : 16))
        return false;
    const auto matches = [table](int row, int column, const QString &expected) {
        const auto *item = table->item(row, column);
        return item && item->text() == expected;
    };
    if (online)
        return matches(0, 1, "NG") && matches(0, 2, "3") && matches(1, 1, "OK") && matches(2, 2, "1、3") &&
               (!six || (matches(3, 1, "OK") && matches(4, 2, "2") && matches(5, 1, "OK")));
    return matches(3, 2, "1、3");
}

// 仅供 --ui-test / --plc-test 使用。生产算法只接受像素，场景的预期答案留在验收入口。
inline bool verifyElectronic(StationWindow &window,vision::Product p,vision::InspectionMode mode,bool six,bool online) {
    const auto *tree=window.findChild<QTreeWidget *>("trayTree");
    const auto *map=window.findChild<TrayMap *>();
    if (!tree || !map || tree->topLevelItemCount()!=(six ? 6 : 3)) return false;
    const bool chip=int(p)>2;
    const int last=vision::spec(p).capacity;
    std::array<int,6> ng{0,2,1,chip ? 6 : 2,0,p==vision::Product::Pico ? 1 : last};
    if (mode==vision::InspectionMode::Measure)
        ng={0,2,chip ? 1 : 0,0,chip ? 4 : p==vision::Product::Pico ? 2 : 3,chip ? last : 0};
    if (mode==vision::InspectionMode::Both) ng[4]=chip ? 4 : p==vision::Product::Pico ? 2 : 3;
    int ngPosition=0;
    for (int i=0; i<tree->topLevelItemCount(); ++i) {
        auto *parent=tree->topLevelItem(i);
        if (online) {
            const auto dest=ng[i] ? QString("NG %1").arg(++ngPosition,2,10,QChar('0')) : "已回线";
            if (parent->text(3)!=dest || parent->data(0,Qt::UserRole).toInt()!=i+1) return false;
        }
        window.selectRow(i);
        if (parent->text(1)!=(ng[i] ? "NG" : "OK") ||
            parent->text(2)!=(ng[i] ? QString::number(ng[i]) : QString("—")) ||
            parent->childCount()!=(ng[i] ? 1 : 0) ||
            map->count()!=last || map->currentIndex()!=std::max(0,ng[i]-1)) return false;
        if (ng[i] && (!parent->isExpanded() || parent->child(0)->data(0,Qt::UserRole).toInt()!=ng[i]-1 ||
                      !parent->child(0)->text(0).startsWith(QString("槽 %1").arg(ng[i],2,10,QChar('0'))))) return false;
        for (int j=0; j<last; ++j)
            if (map->verdict(j)!=(ng[i]==j+1 ? vision::Verdict::Ng : vision::Verdict::Ok)) return false;
    }
    window.selectRow(!six ? 2 : mode==vision::InspectionMode::Measure ? 4 :
                                p==vision::Product::Charger ? 3 : 5);
    auto *info=window.findChild<QLabel *>("reading");
    if (six && mode!=vision::InspectionMode::Defect &&
        (!info || info->isHidden() || !info->text().contains("mm"))) return false;
    return true;
}
} // namespace

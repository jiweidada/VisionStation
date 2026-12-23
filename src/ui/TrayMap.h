#pragma once

#include "batch/BatchManager.h"
#include <QCache>
#include <QImage>
#include <QThreadPool>
#include <QWidget>

class QLabel;
class QGridLayout;
class SlotTile;

// 按工位的行、列显示逐槽原图。缩略图是浏览数据，不能触发检测或 PLC 回写。
class TrayMap final : public QWidget {
    Q_OBJECT
public:
    explicit TrayMap(QWidget *parent=nullptr);
    ~TrayMap() override;

    void clearBatch();
    void load(vision::Product product, const vision::TaskRecord &tray);
    void select(int index);
    int currentIndex() const { return current_; }
    int count() const { return int(tiles_.size()); }
    bool loaded(int index) const;
    vision::Verdict verdict(int index) const;

signals:
    void activated(int index);

private:
    void resetGrid();
    void thumbnail(const vision::FrameRecord &frame, int index);
    QGridLayout *grid_;
    QLabel *caption_, *summary_;
    QList<SlotTile *> tiles_;
    int current_=-1;
    quint64 generation_=0;
    QThreadPool decoder_;
    QCache<QString,QImage> cache_{16*1024}; // 以 KiB 计，切换批次时清空
};

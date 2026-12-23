#pragma once

#include "batch/BatchManager.h"
#include "execution/storage/BatchStorage.h"
#include <QString>
#include <QJsonObject>

namespace station {
struct RecoveryInfo {
    QString key, number, station, reason;
    vision::Product product = vision::Product::Round;
    vision::InspectionMode mode = vision::InspectionMode::Defect;
    quint32 plcBatch = 0;
    int planned = 0, processed = 0, confirmed = 0;
};

struct RecoveryRecord {
    RecoveryInfo info;
    vision::Recipe recipe;
    QString directory, capture, reference;
    std::vector<vision::TaskRecord> tasks;
    std::vector<vision::TrayPlacement> placements;
    int remaining = 0, stored = 0, carrier = 0, port = 0;
    bool pending = false, echoed = false, acknowledged = false, stopping = false;
    bool slotMode = false;
    std::vector<QJsonObject> cameraEvents;
};
} // namespace station

#pragma once
#include "CameraWorker.h"
namespace viewer {
struct SaveResult {
    QString directory, error;
};
SaveResult saveFrame(const Frame &f,const QString &root);
}

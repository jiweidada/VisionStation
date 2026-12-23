#pragma once

#include "electronics/Inspection.h"
#include <QJsonObject>
#include <QList>

namespace station {

struct Profile {
    qint64 id = 0, versionId = 0;
    int version = 0;
    bool current = false;
    QString name, reference, reason, published;
    vision::Recipe recipe;
    QJsonObject params;
};

struct ProfileChange {
    QString field, before, after;
    bool different;
};

class RecipeStore {
public:
    static QList<Profile> list(const QString &file, bool currentOnly = false);
    static Profile get(const QString &file, qint64 version);
    // 新建、从任意版本另存为、编辑当前版本，均保留旧记录。
    static qint64 save(const QString &file, const Profile &profile, const QString &reason,
                       qint64 copiedFrom = 0);
    static void restore(const QString &file, qint64 version, const QString &reason);
    static QList<ProfileChange> compare(const Profile &a, const Profile &b);
};

} // namespace station

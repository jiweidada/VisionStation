#pragma once
#include <QSqlDatabase>
#include <QString>
#include <QDateTime>
#include <QVariant>

namespace station::connection {
// 正式连接由受保护的配置文件描述。文件目录也是原图、报告及参考图的相对路径基准。
QString production();
QString relocatedPath(const QString &absolutePath);
bool isMySql(const QString &file);
QString label(const QString &file);
void openMySql(QSqlDatabase &db, const QString &file, bool readOnly);
void startLocalServer(const QString &file);
void appendTimeRange(QString &sql, QVariantList &values, const QString &field, bool mysql,
                     const QDateTime &from, const QDateTime &through);
} // namespace station::connection

#pragma once
#include <QDebug>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSettings>
#include <QUuid>
#include <QVariant>
#include <stdexcept>
#include "database/Connection.h"

inline QString isolatedMySqlConfig()
{
    const auto file = qEnvironmentVariable("VISION_MYSQL_TEST_CONFIG");
    const QSettings config(file,QSettings::IniFormat);
    const auto name = config.value("mysql/database").toString();
    if (!station::connection::isMySql(file) || !name.startsWith("visionstation_test_") ||
        config.value("mysql/user").toString()!=name || config.value("mysql/host").toString()!="127.0.0.1" ||
        config.value("mysql/port").toInt()!=15367)
        throw std::runtime_error("Use tools/Test-MySql.ps1 and an isolated test schema");
    return file;
}

// 每次独立打开文件，避免同一连接读到尚未提交的记录。只允许在临时库注入故障。
inline QVariant probeDatabase(const QString &file, const QString &statement, bool write = false)
{
    auto name = QUuid::createUuid().toString();
    QVariant result;
    {
        QSqlDatabase db;
        if (station::connection::isMySql(file)) {
            if (write) return {};
            station::connection::openMySql(db,file,true);
            name = db.connectionName();
        } else {
            db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(file);
            if (!write) db.setConnectOptions("QSQLITE_OPEN_READONLY");
            db.open();
        }
        if (db.isOpen()) {
            QSqlQuery query(db);
            if (!query.exec(statement))
                qWarning() << query.lastError().text();
            else if (!query.isSelect())
                result = true;
            else if (query.next())
                result = query.value(0);
        } else {
            qWarning() << db.lastError().text();
        }
    }
    QSqlDatabase::removeDatabase(name);
    return result;
}

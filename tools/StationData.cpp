#include "database/Connection.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <cstdio>
#include <stdexcept>

namespace {
void check(bool ok, const QString &message)
{
    if (!ok) throw std::runtime_error(message.toStdString());
}

QSqlQuery execute(QSqlDatabase &db, const QString &sql)
{
    QSqlQuery q(db);
    if (!q.exec(sql)) check(false,q.lastError().text());
    return q;
}

QVariant scalar(QSqlDatabase &db, const QString &sql)
{
    auto q=execute(db,sql);
    check(q.next(),"查询未返回结果");
    return q.value(0);
}

void print(const QJsonObject &report)
{
    const auto json=QJsonDocument(report).toJson(QJsonDocument::Compact);
    std::puts(json.constData());
}

void summary(QSqlDatabase &db)
{
    execute(db,"START TRANSACTION READ ONLY");
    QJsonArray batches;
    auto runs=execute(db,"SELECT plc_batch,status,processed,confirmed_count FROM v_batch_summary ORDER BY batch_id");
    while (runs.next()) {
        batches.append(QJsonArray{runs.value(0).toLongLong(),runs.value(1).toString(),
                                  runs.value(2).toLongLong(),runs.value(3).toLongLong()});
    }
    QJsonObject events;
    auto log=execute(db,"SELECT event_type,count(*) FROM station_events GROUP BY event_type");
    while (log.next()) events[log.value(0).toString()]=log.value(1).toLongLong();
    const auto count=scalar(db,"SELECT COUNT(*) FROM slots").toLongLong();
    print({{"batches",batches},{"events",events},{"slots",count}});
}

void copyTable(QSqlDatabase &src, QSqlDatabase &dst, const QString &table, QJsonObject &counts)
{
    auto rows=execute(src,"SELECT * FROM "+table+" ORDER BY "+(table=="placements" ? "tray_id" : "id"));
    const auto fields=rows.record();
    QStringList names,bind;
    static const QRegularExpression identifier("^[a-z_]+$");
    const auto target=execute(dst,"SELECT * FROM "+table+" LIMIT 0").record();
    for (int i=0;i<fields.count();++i) {
        const auto field=fields.fieldName(i);
        check(identifier.match(field).hasMatch() && target.contains(field),"无法识别数据列 "+field);
        names << field;
        bind << "?";
    }
    QSqlQuery write(dst);
    if (!write.prepare("INSERT INTO "+table+" ("+names.join(',')+") VALUES("+bind.join(',')+")"))
        check(false,table+" · "+write.lastError().text());
    qint64 n=0;
    while (rows.next()) {
        for (int i=0;i<fields.count();++i) {
            auto value=rows.value(i);
            // 配方与版本互相引用，导入全部版本后统一恢复当前指针。
            if (table=="recipes" && names.at(i)=="current_version") value=QVariant();
            if (names.at(i).endsWith("_at") && !value.isNull()) {
                const auto at=QDateTime::fromString(value.toString(),Qt::ISODateWithMs);
                check(at.isValid(),table+" · 无效时间 "+value.toString());
                value=at.toUTC().toString(Qt::ISODateWithMs);
            }
            write.bindValue(i,value);
        }
        if (!write.exec()) check(false,table+" · "+write.lastError().text());
        ++n;
    }
    check(!rows.lastError().isValid(),rows.lastError().text());
    check(scalar(dst,"SELECT COUNT(*) FROM "+table).toLongLong()==n,"行数不一致 "+table);
    counts[table]=n;
}

void migrate(QSqlDatabase &dst, const QString &source, const QString &config)
{
    const QFileInfo from(source);
    check(from.isFile() && from.canonicalPath()==QFileInfo(config).canonicalPath(),
          "请将旧 SQLite 文件与目标 MySQL 配置放在同一目录，以保留图像和报告的相对路径。");
    auto src=QSqlDatabase::addDatabase("QSQLITE","source");
    src.setDatabaseName(from.absoluteFilePath());
    src.setConnectOptions("QSQLITE_OPEN_READONLY");
    if (!src.open()) check(false,src.lastError().text());
    execute(src,"PRAGMA query_only=ON");
    execute(src,"BEGIN");
    const int version=scalar(src,"PRAGMA user_version").toInt();
    check(version==1 || version==2,"仅支持工位 SQLite v1 / v2 数据库。");
    check(scalar(src,"PRAGMA integrity_check").toString()=="ok" &&
          !execute(src,"PRAGMA foreign_key_check").next(),"SQLite 完整性检查失败。");
    const QStringList tables={"recipes","recipe_versions","batches","trays","slots","defects","measurements",
                              "placements","alarms","operation_logs","station_events","system_logs"};
    execute(dst,"SET TRANSACTION ISOLATION LEVEL SERIALIZABLE");
    execute(dst,"START TRANSACTION");
    QJsonObject counts;
    try {
        for (const auto &table : tables)
            check(!execute(dst,"SELECT 1 FROM "+table+" LIMIT 1").next(),"目标 MySQL 库已有数据，已取消导入。");
        for (const auto &table : tables)
            if (version==2 || table!="system_logs") copyTable(src,dst,table,counts);
        auto recipes=execute(src,"SELECT id,current_version FROM recipes WHERE current_version IS NOT NULL");
        while (recipes.next()) {
            QSqlQuery set(dst);
            if (!set.prepare("UPDATE recipes SET current_version=? WHERE id=?")) check(false,set.lastError().text());
            set.addBindValue(recipes.value(1));
            set.addBindValue(recipes.value(0));
            if (!set.exec()) check(false,set.lastError().text());
            check(set.numRowsAffected()==1,"恢复配方版本失败。");
        }
        check(!recipes.lastError().isValid(),recipes.lastError().text());
        execute(dst,"COMMIT");
    } catch (...) {
        dst.rollback();
        throw;
    }
    print(counts);
}
} // namespace

int main(int argc,char **argv)
{
    QCoreApplication app(argc,argv);
    app.setApplicationName("VisionStation");
    const auto args=app.arguments();
    try {
        const bool import=args.value(1)=="--import-sqlite" && (args.size()==3 || args.size()==4);
        check(import || (args.value(1)=="--summary" && (args.size()==2 || args.size()==3)),
              "StationData --summary [station.mysql.ini] | --import-sqlite visionstation.db [station.mysql.ini]");
        const int index=import ? 3 : 2;
        const auto config=args.size()>index ? args.at(index) : station::connection::production();
        check(station::connection::isMySql(config),"需要指定 MySQL 配置。");
        if (args.size()<=index) station::connection::startLocalServer(config);
        QSqlDatabase db;
        station::connection::openMySql(db,config,!import);
        if (import) migrate(db,args.at(2),config);
        else summary(db);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}

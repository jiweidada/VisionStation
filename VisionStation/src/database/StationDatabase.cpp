#include "Connection.h"
#include "StationDatabase.h"
#include "Schema.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMutex>
#include <QSqlError>
#include <QUuid>
#include <stdexcept>

namespace station {
namespace {
QString json(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

} // namespace

QJsonObject StationDatabase::parameters(const BatchStart &start, const QString &reference)
{
    const auto &r = start.recipe;
    const auto &model = vision::spec(r.product);
    QJsonObject p{{"product", model.key}, {"capacity", model.capacity}, {"width_px", model.width},
                  {"height_px", model.height}, {"field_width_mm", model.fieldWidth}};
    if (r.product == vision::Product::Round) {
        QFile file(start.reference);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        require(file.open(QIODevice::ReadOnly) && hash.addData(&file), "无法读取标定参考图");
        p["reference"] = reference;
        p["reference_sha256"] = QString::fromLatin1(hash.result().toHex());
    } else {
        p["span_tol_mm"] = r.limits.span;
        p["pitch_tol_mm"] = r.limits.pitch;
        p["offset_tol_mm"] = r.limits.offset;
    }
    return p;
}

void require(bool ok, const QString &message)
{
    if (!ok)
        throw std::runtime_error(message.toUtf8().constData());
}

QString timestamp()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

StationDatabase::~StationDatabase()
{
    if (!db_.isValid())
        return;
    const auto name = db_.connectionName();
    db_.close();
    db_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

QSqlQuery StationDatabase::query(const QString &sql, const QVariantList &values)
{
    QSqlQuery q(db_);
    if (values.isEmpty()) {
        if (!q.exec(sql)) require(false, q.lastError().text());
        return q;
    }
    if (!q.prepare(sql))
        require(false, q.lastError().text());
    for (const auto &v : values)
        q.addBindValue(v);
    if (!q.exec())
        require(false, q.lastError().text());
    return q;
}

void StationDatabase::transaction(const std::function<void()> &write)
{
    query(mysql() ? "START TRANSACTION" : "BEGIN IMMEDIATE");
    try {
        write();
        query("COMMIT");
    } catch (...) {
        db_.rollback();
        throw;
    }
}

void StationDatabase::readOnly(const QString &file)
{
    if (connection::isMySql(file)) {
        base_ = QFileInfo(file).absolutePath();
        connection::openMySql(db_,file,true);
        return;
    }
    const QFileInfo info(file);
    require(info.isFile(), "未找到工位数据库");
    require(QSqlDatabase::isDriverAvailable("QSQLITE"), "缺少 QSQLITE 驱动");
    base_ = info.absolutePath();
    db_ = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    db_.setDatabaseName(info.absoluteFilePath());
    db_.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=1000");
    if (!db_.open()) require(false, db_.lastError().text());
    query("PRAGMA query_only=ON");
    auto v = query("PRAGMA user_version");
    require(v.next() && (v.value(0).toInt()==1 || v.value(0).toInt()==2), "不支持的数据库版本");
}

void StationDatabase::open(const QString &file)
{
    if (connection::isMySql(file)) {
        base_ = QFileInfo(file).absolutePath();
        connection::openMySql(db_,file,false);
        return;
    }
    // 首次调试操作和开批可能同时触发初始化。
    static QMutex schemaLock;
    const QMutexLocker guard(&schemaLock);
    const QFileInfo info(file);
    base_ = info.absolutePath();
    require(QDir().mkpath(base_), "无法创建数据库目录 " + base_);
    require(QSqlDatabase::isDriverAvailable("QSQLITE"), "缺少 QSQLITE 驱动，请检查 sqldrivers 目录");
    db_ = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    db_.setDatabaseName(info.absoluteFilePath());
    db_.setConnectOptions("QSQLITE_BUSY_TIMEOUT=3000");
    if (!db_.open())
        require(false, db_.lastError().text());
    query("PRAGMA foreign_keys=ON");
    query("PRAGMA synchronous=FULL");
    auto number = [this](const QString &sql) {
        auto q = query(sql);
        require(q.next(), "无法读取数据库结构");
        return q.value(0).toInt();
    };
    require(number("PRAGMA foreign_keys") == 1, "未启用外键检查");
    const int version = number("PRAGMA user_version");
    require(version >= 0 && version <= 2, QString("不支持的数据库版本 %1").arg(version));
    if (version == 0) {
        require(number("SELECT COUNT(*) FROM sqlite_master") == 0, "无法识别已有数据库，已保留原文件");
        // QSQLITE 一次执行一条语句。脚本中触发器的语句以单独的 END; 行收尾。
        QString sql;
        try {
            for (const auto &line : QString::fromUtf8(StationSchema).split('\n')) {
                const auto s = line.trimmed();
                if (s.isEmpty() || s.startsWith("--"))
                    continue;
                sql += s + '\n';
                if (s.endsWith(';') && (!sql.startsWith("CREATE TRIGGER") || s == "END;")) {
                    query(sql);
                    sql.clear();
                }
            }
            require(sql.isEmpty() && number("PRAGMA user_version") == 1, "数据库初始化脚本不完整");
        } catch (...) {
            db_.rollback();
            throw;
        }
    }
    require(number("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN "
                   "('batches','trays','slots','measurements','defects','placements','recipes',"
                   "'recipe_versions','alarms','operation_logs','station_events')") == 11,
            "数据库缺少必需的数据表，已停止开批");
    if (version < 2) {
        transaction([&] {
            // 显式发布或恢复过的配方，其当前版本不能被一次临时公差试验切走。
            auto column = query("SELECT 1 FROM pragma_table_info('recipes') WHERE name='managed'");
            if (!column.next())
                query("ALTER TABLE recipes ADD COLUMN managed INTEGER NOT NULL DEFAULT 0 CHECK(managed IN (0,1))");
            query("CREATE TABLE IF NOT EXISTS system_logs (id INTEGER PRIMARY KEY, "
                  "batch_id INTEGER REFERENCES batches(id),tray_sequence INTEGER,occurred_at TEXT NOT NULL,"
                  "code TEXT NOT NULL,message TEXT NOT NULL,"
                  "FOREIGN KEY(batch_id,tray_sequence) REFERENCES trays(batch_id,sequence))");
            query("CREATE INDEX IF NOT EXISTS system_time ON system_logs(occurred_at DESC)");
            query("CREATE INDEX IF NOT EXISTS alarm_active ON alarms(batch_id,code) WHERE cleared_at IS NULL");
            query("PRAGMA user_version=2");
        });
    }
    query("SELECT batch_id,tray_sequence,occurred_at,code,message FROM system_logs LIMIT 0");
}

QString StationDatabase::path(const std::filesystem::path &file) const
{
    if (file.empty())
        return {};
    const auto absolute = QFileInfo(QString::fromStdWString(file.wstring())).absoluteFilePath();
    return QDir(base_).relativeFilePath(absolute);
}

qint64 StationDatabase::recipeVersion(const BatchStart &s, const QString &params)
{
    if (s.versionId) {
        auto known = query("SELECT v.params_json,r.product FROM recipe_versions v JOIN recipes r ON "
                           "v.recipe_id=r.id WHERE v.id=?", {s.versionId});
        require(known.next() && known.value(1).toString() == vision::spec(s.recipe.product).key &&
                QJsonDocument::fromJson(known.value(0).toByteArray()) == QJsonDocument::fromJson(params.toUtf8()),
                "所选配方与开批参数或标定参考图不一致，请刷新配方。");
        return s.versionId;
    }
    const auto &spec = vision::spec(s.recipe.product);
    const QString name = QString::fromUtf8(spec.name);
    query(mysql() ? "INSERT INTO recipes(product,name) VALUES(?,?) ON DUPLICATE KEY UPDATE id=id"
                  : "INSERT INTO recipes(product,name) VALUES(?,?) ON CONFLICT(product,name) DO NOTHING",
          {spec.key, name});
    auto r = query("SELECT id FROM recipes WHERE product=? AND name=?", {spec.key, name});
    require(r.next(), "无法定位配方");
    const auto recipe = r.value(0);
    auto previous = query("SELECT id,version_no FROM recipe_versions WHERE recipe_id=? AND params_json=? "
                          "ORDER BY version_no DESC LIMIT 1", {recipe, params});
    int version;
    qint64 id;
    if (previous.next()) {
        version = previous.value(1).toInt();
        id = previous.value(0).toLongLong();
    } else {
        auto next = query("SELECT COALESCE(MAX(version_no),0)+1 FROM recipe_versions WHERE recipe_id=?", {recipe});
        require(next.next(), "无法分配配方版本");
        version = next.value(0).toInt();
        const auto ref = product_ == vision::Product::Round ? path(s.reference.toStdWString()) : QString();
        id = query("INSERT INTO recipe_versions(recipe_id,version_no,params_json,reference_path,"
                   "change_reason,published_at) VALUES(?,?,?,?,?,?)",
                   {recipe, version, params, ref, "开批时保存实际参数", timestamp()}).lastInsertId().toLongLong();
    }
    query("UPDATE recipes SET current_version=? WHERE id=? AND managed=0", {version, recipe});
    return id;
}

void StationDatabase::begin(const BatchStart &s)
{
    require(s.sourceKey.isEmpty() || (!s.plcBatch && s.versionId > 0), "复检只允许使用已保存版本离线运行");
    open(s.file);
    product_ = s.recipe.product;
    planned_ = s.count;
    plcBatch_ = s.plcBatch;
    if (plcBatch_) {
        claim(s.station);
        auto old = query("SELECT batch_no FROM batches WHERE station=? AND run_type='ONLINE' "
                         "AND origin='LIVE' AND status IN ('RUNNING','INTERRUPTED')", {s.station});
        require(!old.next(), "工位有未处理批次，请先打开「任务恢复」核对。");
    } else {
        claim("offline/" + s.runKey);
    }
    auto snapshot = parameters(s, path(s.reference.toStdWString()));
    transaction([&] {
        const auto version = recipeVersion(s, json(snapshot));
        const auto mode = vision::modeName(s.recipe.mode);
        snapshot["mode"] = mode;
        QVariant source;
        if (!s.sourceKey.isEmpty()) {
            auto original = query("SELECT b.id FROM batches b JOIN recipe_versions v ON v.id=b.recipe_version_id "
                                  "JOIN recipes r ON r.id=v.recipe_id WHERE b.run_key=? AND r.product=? "
                                  "AND b.status='COMPLETED' AND b.planned_count=? AND b.mode=? AND b.planned_count="
                                  "(SELECT COUNT(*) FROM trays t WHERE t.batch_id=b.id AND t.verdict IN ('OK','NG'))",
                                  {s.sourceKey,vision::spec(product_).key,planned_,mode});
            require(original.next(), "复检原批次不完整或产品、模式不匹配");
            source = original.value(0);
        }
        batch_ = query("INSERT INTO batches(run_key,batch_no,station,plc_batch,run_type,source_batch_id,recipe_version_id,"
                       "mode,recipe_snapshot,planned_count,status,created_at,result_dir) "
                       "VALUES(?,?,?,?,?,?,?,?,?,?,'RUNNING',?,?)",
                       {s.runKey, QFileInfo(s.directory).fileName(), s.station,
                        plcBatch_ ? QVariant(qint64(plcBatch_)) : QVariant(),
                        plcBatch_ ? "ONLINE" : source.isValid() ? "RECHECK" : "OFFLINE",
                        source, version, mode, json(snapshot), planned_, timestamp(), path(s.directory.toStdWString())})
                     .lastInsertId().toLongLong();
        event(0, "START_REQUESTED", {{"planned", planned_}});
        operation(source.isValid() ? "RECHECK" : "START", s.station, "SUCCESS",
                  {{"计划盘数",planned_},{"版本编号",version},{"原批次标识",s.sourceKey},
                   {"模式",mode},{"PLC批号",qint64(plcBatch_)}});
    });
}

void StationDatabase::event(int sequence, const QString &type, const QJsonObject &payload)
{
    auto key = QString::number(sequence) + "/" + type;
    // 原判定已提交，但写请求可能未到达 PLC。每次网络发送独立留痕。
    if (type == "SLOT_SAVED" || type == "VERDICT_SENT" || type == "LINK_LOST" || type == "RECONCILED" ||
        type == "RESUME_REQUESTED" || type == "INTERRUPTED" || type == "STOP_REQUESTED")
        key += "/" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    query("INSERT INTO station_events(batch_id,tray_sequence,event_key,event_type,occurred_at,payload_json)"
          " VALUES(?,?,?,?,?,?)",
          {batch_, sequence ? QVariant(sequence) : QVariant(), key,
           type, timestamp(), json(payload)});
}

void StationDatabase::finish(const QString &status, const QString &error, bool exported, int stored)
{
    closeBatch(status,error,exported ? "SAVED" : "FAILED",stored);
}

void StationDatabase::closeBatch(const QString &status, const QString &error, const QString &exportState, int stored)
{
    if (status == "COMPLETED") {
        require(completed_ == planned_, "批次仍有未保存的载盘");
        require(!plcBatch_ || product_ == vision::Product::Round || confirmed_ == completed_,
                "分拣回执不完整");
    }
    transaction([&] {
        for (int i = completed_ + 1; i <= planned_; ++i)
            query(QString("INSERT INTO trays(batch_id,sequence,verdict,read_state,inspect_state,save_state)"
                          " VALUES(?,?,'SKIPPED','skipped','skipped','skipped') ") +
                  (mysql() ? "ON DUPLICATE KEY UPDATE read_state=IF(verdict='PENDING','skipped',read_state),"
                             "inspect_state=IF(verdict='PENDING','skipped',inspect_state),"
                             "save_state=IF(verdict='PENDING','skipped',save_state),"
                             "verdict=IF(verdict='PENDING','SKIPPED',verdict)"
                           : "ON CONFLICT(batch_id,sequence) DO UPDATE SET verdict='SKIPPED',read_state='skipped',"
                             "inspect_state='skipped',save_state='skipped' WHERE verdict='PENDING'"), {batch_, i});
        query("UPDATE batches SET status=?,ended_at=?,export_status=?,error=? WHERE id=?",
              {status, timestamp(), exportState, error, batch_});
        QJsonObject detail{{"status", status}, {"processed", completed_}, {"confirmed", confirmed_}};
        if (stored >= 0)
            detail["ng_count"] = stored;
        event(0, "BATCH_ENDED", detail);
        operation("BATCH_END", QString::number(batch_), status, {{"原因",error}}, true);
        if (exportState=="FAILED")
            systemError("REPORT_FAILED", error.isEmpty() ? QString("报告未生成") : error);
    });
}
} // namespace station

#include "Journal.h"
#include "Connection.h"
#include "StationDatabase.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <algorithm>

namespace station {
namespace {
QVariant optionalId(qint64 id) { return id > 0 ? QVariant(id) : QVariant(); }

QStringList emergencyFiles(const QString &file)
{
    auto path = QFileInfo(file).absoluteFilePath();
    auto tag = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex().left(20);
    return {path + ".emergency.jsonl", QDir::temp().filePath("VisionStation-" + tag + ".jsonl")};
}
} // namespace

QString Journal::operatorName()
{
    auto name = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER")).trimmed();
    return name.isEmpty() ? QString("本机操作员") : name;
}

void StationDatabase::operation(const QString &action, const QString &target, const QString &result,
                                const QJsonObject &details, bool automatic)
{
    query("INSERT INTO operation_logs(batch_id,occurred_at,actor,action,target,details_json,result)"
          " VALUES(?,?,?,?,?,?,?)", {optionalId(batch_),timestamp(),automatic ? QString("系统") : Journal::operatorName(),
          action,target,QString::fromUtf8(QJsonDocument(details).toJson(QJsonDocument::Compact)),result});
}

void StationDatabase::systemError(const QString &code, const QString &message, int sequence)
{
    query("INSERT INTO system_logs(batch_id,tray_sequence,occurred_at,code,message) VALUES(?,?,?,?,?)",
          {optionalId(batch_),optionalId(sequence),timestamp(),code,message});
}

void StationDatabase::alarm(const QString &source, const QString &code, const QString &message, int sequence)
{
    // 轮询和多次重连只产生一次未解除报警。设备在下一次故障时可以重新报警。
    if (mysql()) {
        query("INSERT INTO alarms(batch_id,tray_sequence,source,code,message,raised_at) "
              "VALUES(?,?,?,?,?,?) ON DUPLICATE KEY UPDATE id=id",
              {optionalId(batch_),optionalId(sequence),source,code,message,timestamp()});
        return;
    }
    query("INSERT INTO alarms(batch_id,tray_sequence,source,code,message,raised_at) "
          "SELECT ?,?,?,?,?,? WHERE NOT EXISTS (SELECT 1 FROM alarms WHERE batch_id IS ? "
          "AND tray_sequence IS ? AND source=? AND code=? AND cleared_at IS NULL)",
          {optionalId(batch_),optionalId(sequence),source,code,message,timestamp(),
           optionalId(batch_),optionalId(sequence),source,code});
}

void StationDatabase::recovered(const QString &code, const QString &reason)
{
    transaction([&] {
        auto q = query("SELECT id FROM alarms WHERE batch_id=? AND code=? AND cleared_at IS NULL"+lockRow(), {batch_,code});
        while (q.next()) {
            const auto id = q.value(0);
            query("UPDATE alarms SET cleared_at=? WHERE id=?", {timestamp(),id});
            operation("AUTO_CLEAR",id.toString(),"SUCCESS",{{"报警",code},{"说明",reason}},true);
        }
    });
}

void Journal::handle(const QString &file, qint64 id, bool clear, const QString &note)
{
    require(QFileInfo(file).isFile(), "工位数据库不存在");
    require(!clear || !note.trimmed().isEmpty(), "解除报警时需要填写排查和处理结果。");
    StationDatabase db;
    db.open(file);
    db.transaction([&] {
        auto q = db.query("SELECT batch_id,code,acknowledged_at,cleared_at FROM alarms WHERE id=?"+db.lockRow(), {id});
        require(q.next() && q.isNull(3), "报警已解除或不存在，请刷新。");
        require(clear == !q.isNull(2), clear ? "请先确认报警。" : "报警已经确认，请刷新。");
        db.batch_ = q.value(0).toLongLong();
        db.query(clear ? "UPDATE alarms SET cleared_at=? WHERE id=?" :
                         "UPDATE alarms SET acknowledged_at=? WHERE id=?", {timestamp(),id});
        db.operation(clear ? "CLEAR_ALARM" : "ACK_ALARM", QString::number(id), "SUCCESS",
                     {{"报警",q.value(1).toString()},{"说明",note.trimmed()}});
    });
}

void Journal::record(const QString &file, const QString &action, const QString &target,
                     const QString &result, const QJsonObject &details, const QString &alarmCode,
                     const QString &errorCode, const QString &runKey)
{
    StationDatabase db;
    db.open(file);
    db.transaction([&] {
        if (!runKey.isEmpty()) {
            auto q = db.query("SELECT id FROM batches WHERE run_key=?", {runKey});
            if (q.next()) db.batch_ = q.value(0).toLongLong();
        }
        db.operation(action,target,result,details);
        const auto message = details.value("说明").toString(action + " " + target);
        if (!alarmCode.isEmpty()) db.alarm(target,alarmCode,message);
        if (!errorCode.isEmpty()) db.systemError(errorCode,message);
    });
}

QString Journal::emergency(const QString &file, const QString &key, const QString &message)
{
    const QJsonObject row{{"at", timestamp()},{"run", key},{"error", message}};
    const auto data = QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
    for (const auto &name : emergencyFiles(file)) {
        QFile f(name);
        if (f.open(QIODevice::WriteOnly | QIODevice::Append) && f.write(data) == data.size() && f.flush())
            return name;
    }
    qWarning().noquote() << "应急日志保存失败" << message;
    return {};
}

const QHash<QString,QString> &Journal::labels()
{
    static const QHash<QString,QString> names {
        {"START","启动检测"},{"STOP_REQUESTED","请求停止"},{"BATCH_END","批次收尾"},{"CANCEL_RECOVERY","取消核对"},
        {"RECHECK","换配方复检"},{"MANUAL_CLOSE","终止本地任务"},{"RESUME_REQUESTED","请求恢复"},
        {"INTERRUPTED","批次中断"},{"RECONCILED","恢复核对"},{"EDIT_LIMITS","调整公差"},
        {"CREATE_RECIPE","新建配方"},{"COPY_RECIPE","复制配方"},{"EDIT_RECIPE","发布新版本"},
        {"RESTORE_RECIPE","恢复配方版本"},{"USE_RECIPE","选用配方"},{"OPEN_MANUAL","打开设备调试"},
        {"MANUAL_MODE","进入手动模式"},{"AUTO_MODE","返回自动模式"},{"MANUAL_ACTION","手动动作"},
        {"MANUAL_LINK","调试连接"},{"ACK_ALARM","确认报警"},{"CLEAR_ALARM","人工解除"},{"AUTO_CLEAR","自动解除"},
        {"LINK_LOST","通信中断"},{"INTERLOCK","设备互锁"},{"STATE_CONFLICT","工位状态冲突"},
        {"PLC_01","原图保存失败"},{"PLC_02","动作互锁或设备反馈异常"},{"PLC_03","气缸到位超时"},
        {"PLC_04","相机取帧超时"},{"PLC_05","动作执行超时"},{"PLC_06","等待检测超时"},{"PLC_07","图像无法判定"},
        {"PLC_REJECTED","工位拒绝请求"},{"PLACEMENT_CONFLICT","放盘回执冲突"},
        {"CAMERA_TIMEOUT","相机取帧超时"},{"CAMERA_SDK","相机通信异常"},
        {"CAMERA_EVIDENCE","采集参数或原图校验失败"},{"CAMERA_UNCERTAIN","触发状态待核对"},
        {"IMAGE_READ","原图读取失败"},{"IMAGE_SAVE","标注图保存失败"},{"INSPECTION","检测异常"},
        {"REPORT_FAILED","报告保存失败"},{"PREPARE_FAILED","开批准备失败"},{"RECOVERY_FAILED","恢复失败"},
        {"RECHECK_FAILED","复检失败"},{"DATABASE_ERROR","数据库异常"},
        {"SOURCE_CHANGED","原图校验失败"},{"OFFLINE_INTERRUPTED","离线任务异常中断"},
        {"SUCCESS","成功"},{"FAILED","失败"},{"UNKNOWN","未确认"},{"REQUESTED","已请求"},
        {"CANCELLED","已取消"},{"REJECTED","已拒绝"}
    };
    return names;
}

LogPage Journal::read(const QString &file, const LogFilter &filter)
{
    require(!filter.from.isValid() || !filter.through.isValid() || filter.from <= filter.through,
            "开始时间不能晚于结束时间。");
    LogPage result;
    const int offset = std::max(filter.page, 0) * LogFilter::pageSize;
    const bool system = filter.kind == LogKind::System;
    const bool alarms = filter.kind == LogKind::Alarm;
    const auto text = filter.text.trimmed();
    try {
        if (connection::isMySql(file) || QFileInfo(file).exists()) {
            StationDatabase db;
            db.readOnly(file);
            auto count = db.query("SELECT count(*) FROM alarms WHERE cleared_at IS NULL");
            if (count.next()) result.active = count.value(0).toInt();
            if (!system || db.mysql() ||
                db.query("SELECT 1 FROM sqlite_master WHERE type='table' AND name='system_logs'").next()) {
                QString sql;
                if (alarms) {
                    const QString actions = db.mysql()
                        ? "GROUP_CONCAT(CONCAT(o.actor,' ',o.action,' ',COALESCE(JSON_UNQUOTE("
                          "JSON_EXTRACT(o.details_json,'$.\"说明\"')),'')) ORDER BY o.id SEPARATOR '\\n')"
                        : "group_concat(o.actor||' '||o.action||' '||"
                          "coalesce(json_extract(o.details_json,'$.说明'),''),char(10))";
                    sql = "SELECT a.id,a.raised_at,a.source,a.code,a.message,a.tray_sequence,a.acknowledged_at,"
                          "a.cleared_at, (SELECT "+ actions +" FROM operation_logs o "
                          "WHERE o.target=CAST(a.id AS CHAR) AND o.action IN ('ACK_ALARM','CLEAR_ALARM','AUTO_CLEAR')),"
                          "'',b.batch_no,b.run_key FROM alarms a ";
                } else if (system) {
                    sql = "SELECT a.id,a.occurred_at,'系统',a.code,a.message,a.tray_sequence,'','','','',"
                          "b.batch_no,b.run_key FROM system_logs a ";
                } else {
                    sql = "SELECT a.id,a.occurred_at,a.actor,a.action,a.details_json,NULL,'','',a.target,"
                          "a.result,b.batch_no,b.run_key FROM operation_logs a ";
                }
                sql += "LEFT JOIN batches b ON b.id=a.batch_id WHERE 1=1";
                if (alarms && filter.activeOnly) sql += " AND a.cleared_at IS NULL";
                QVariantList args;
                const QString at = alarms ? "a.raised_at" : "a.occurred_at";
                connection::appendTimeRange(sql,args,at,db.mysql(),filter.from,filter.through);
                if (!text.isEmpty()) {
                    QStringList fields{"b.batch_no","b.run_key","b.plc_batch"};
                    if (alarms) fields << "a.source" << "a.code" << "a.message";
                    else if (system) fields << "a.code" << "a.message";
                    else fields << "a.actor" << "a.action" << "a.target" << "a.details_json" << "a.result";
                    for (auto &field : fields) field = "coalesce("+field+",'')";
                    const auto joined = db.mysql() ? "CONCAT_WS(' ',"+fields.join(',')+")" : fields.join("||' '||");
                    sql += " AND (instr(lower("+joined+"),lower(?))>0";
                    args << text;
                    // 在分页之前匹配界面上的中文名称，保留代码和详情的原有检索。
                    QStringList codes;
                    for (auto it=labels().cbegin();it!=labels().cend();++it)
                        if (it.value().contains(text,Qt::CaseInsensitive)) codes << it.key();
                    if (!codes.isEmpty()) {
                        const auto match = [&](const QString &field) {
                            sql += " OR "+field+" IN ("+QString("?,").repeated(codes.size()).chopped(1)+")";
                            for (const auto &key : codes) args << key;
                        };
                        if (alarms || system) match("a.code");
                        else { match("a.action"); match("a.result"); }
                    }
                    sql += ")";
                }
                sql += " ORDER BY " + at + " DESC,a.id DESC LIMIT ? OFFSET ?";
                args << (LogFilter::pageSize+1+(system ? offset : 0)) << (system ? 0 : offset);
                auto q = db.query(sql,args);
                while (q.next()) {
                    result.rows.append(LogEntry{q.value(0).toLongLong(), q.value(1).toString(), q.value(10).toString(),
                        q.value(11).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(),
                        q.value(8).toString(), q.value(9).toString(), q.value(6).toString(), q.value(7).toString(),
                        q.value(5).toInt()});
                }
                require(!q.lastError().isValid(),q.lastError().text());
            }
        }
    } catch (const std::exception &e) {
        result.error = QString::fromUtf8(e.what());
    }
    if (system) {
        // 数据库本身失效时仍能查看独立文件中的故障记录。
        for (const auto &name : emergencyFiles(file)) {
            QFile f(name);
            if (!f.open(QIODevice::ReadOnly)) continue;
            while (!f.atEnd()) {
                const auto record = QJsonDocument::fromJson(f.readLine()).object();
                LogEntry e;
                e.time = record["at"].toString();
                e.runKey = record["run"].toString();
                e.message = record["error"].toString();
                e.source = "应急文件";
                e.target = name;
                e.code = "DATABASE_ERROR";
                const auto time = QDateTime::fromString(e.time,Qt::ISODateWithMs);
                if (!time.isValid() || (filter.from.isValid() && time.toSecsSinceEpoch() < filter.from.toSecsSinceEpoch()) ||
                    (filter.through.isValid() && time.toSecsSinceEpoch() > filter.through.toSecsSinceEpoch()) ||
                    !(e.code+" "+labels().value(e.code)+" "+e.message+" "+e.runKey).contains(text,Qt::CaseInsensitive)) continue;
                result.rows.append(e);
            }
        }
        std::stable_sort(result.rows.begin(),result.rows.end(),[](const LogEntry &a,const LogEntry &b){
            return a.time > b.time;
        });
        result.rows = result.rows.mid(offset);
    }
    result.more = result.rows.size() > LogFilter::pageSize;
    if (result.more) result.rows.resize(LogFilter::pageSize);
    return result;
}

} // namespace station

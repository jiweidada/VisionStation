#include "HistoryRepository.h"
#include "Connection.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>
#include <algorithm>
#include <stdexcept>

namespace history {
namespace {
void fail(const QString &message)
{
    throw std::runtime_error(message.toUtf8().constData());
}

// 不能复用开批连接。查询不建表、不申请工位锁，也不触发未完成任务恢复。
class Reader {
public:
    Reader() = default;
    Q_DISABLE_COPY(Reader)
    ~Reader()
    {
        if (!db_.isValid()) return;
        const auto name = db_.connectionName();
        db_.close();
        db_ = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }

    void open(const QString &file)
    {
        if (station::connection::isMySql(file)) {
            station::connection::openMySql(db_,file,true);
            query("START TRANSACTION READ ONLY");
            return;
        }
        db_ = QSqlDatabase::addDatabase("QSQLITE",QUuid::createUuid().toString());
        if (!db_.isValid())
            fail("缺少 QSQLITE 驱动，请检查 sqldrivers 目录。");
        const QFileInfo info(file);
        if (!info.isFile())
            fail("未找到历史库。首次检测建批后可刷新，也可以打开已有的历史库。");
        db_.setDatabaseName(info.absoluteFilePath());
        db_.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=1500");
        if (!db_.open())
            fail("无法只读打开历史库 · " + db_.lastError().text());
        query("PRAGMA query_only=ON");
        query("BEGIN"); // 列表与统计、整批明细分别使用同一份已提交快照。
        auto version = query("PRAGMA user_version");
        if (!version.next() || (version.value(0).toInt() != 1 && version.value(0).toInt() != 2))
            fail("无法识别数据库版本，请选择 VisionStation V2.0 历史库。");
    }

    QSqlQuery query(const QString &sql, const QVariantList &params = {})
    {
        QSqlQuery q(db_);
        q.setForwardOnly(db_.driverName() == "QSQLITE");
        if (params.isEmpty()) {
            if (!q.exec(sql)) fail(q.lastError().text());
            return q;
        }
        if (!q.prepare(sql))
            fail(q.lastError().text());
        for (const auto &v : params)
            q.addBindValue(v);
        if (!q.exec())
            fail(q.lastError().text());
        return q;
    }

private:
    QSqlDatabase db_;
};

bool next(QSqlQuery &q)
{
    if (q.next())
        return true;
    if (q.lastError().isValid())
        fail(q.lastError().text());
    return false;
}

struct Selection {
    QString sql = " FROM batches b";
    QVariantList params;
};

Selection selectBatches(const Filter &f, bool mysql)
{
    Selection selection;
    auto &sql = selection.sql;
    auto &args = selection.params;
    if (!f.product.isEmpty() || f.version>0 || f.recipeId)
        sql += " JOIN recipe_versions v ON v.id=b.recipe_version_id JOIN recipes r ON r.id=v.recipe_id";
    sql += " WHERE 1=1";
    if (f.from.isValid() && f.through.isValid() && f.from.toSecsSinceEpoch() > f.through.toSecsSinceEpoch())
        fail("开始时间不能晚于结束时间。");
    station::connection::appendTimeRange(sql,args,"b.created_at",mysql,f.from,f.through);
    if (!f.number.trimmed().isEmpty()) {
        sql += " AND (instr(b.batch_no,?)>0 OR instr(CAST(b.plc_batch AS CHAR),?)>0)";
        args << f.number.trimmed() << f.number.trimmed();
    }
    if (!f.product.isEmpty()) { sql += " AND r.product=?"; args << f.product; }
    if (f.recipeId) { sql += " AND r.id=?"; args << f.recipeId; }
    if (!f.status.isEmpty()) { sql += " AND b.status=?"; args << f.status; }
    if (!f.runType.isEmpty()) { sql += " AND b.run_type=?"; args << f.runType; }
    if (f.version > 0) { sql += " AND v.version_no=?"; args << f.version; }
    if (!f.verdict.isEmpty() || !f.defect.isEmpty()) {
        sql += " AND EXISTS(SELECT 1 FROM trays t WHERE t.batch_id=b.id";
        if (!f.verdict.isEmpty()) { sql += " AND t.verdict=?"; args << f.verdict; }
        if (!f.defect.isEmpty()) {
            sql += " AND EXISTS(SELECT 1 FROM slots p JOIN defects d ON d.slot_id=p.id "
                   "WHERE p.tray_id=t.id AND d.code=?)";
            args << f.defect;
        }
        sql += ")";
    }
    return selection;
}

// 先选出当前页的主键，再按 (batch_id,sequence) 统计盘数。单批回看同样只访问目标批次。
const QString columns =
    "SELECT b.id,b.run_key,b.batch_no,r.product,r.name,b.status,b.run_type,b.plc_batch,"
    "b.mode,b.station,v.version_no,b.created_at,b.planned_count,"
    "(SELECT COUNT(*) FROM trays t WHERE t.batch_id=b.id AND t.verdict='OK'),"
    "(SELECT COUNT(*) FROM trays t WHERE t.batch_id=b.id AND t.verdict='NG'),"
    "(SELECT COUNT(*) FROM trays t WHERE t.batch_id=b.id AND t.verdict='ERROR'),"
    "(SELECT COUNT(*) FROM trays t WHERE t.batch_id=b.id AND t.verdict='SKIPPED'),"
    "(SELECT COUNT(*) FROM trays t JOIN placements p ON p.tray_id=t.id WHERE t.batch_id=b.id)";
const QString recipeJoin =
    " JOIN recipe_versions v ON v.id=b.recipe_version_id JOIN recipes r ON r.id=v.recipe_id";
QString order(const QString &file)
{
    return station::connection::isMySql(file) ? " ORDER BY b.created_at DESC,b.id DESC"
                                              : " ORDER BY julianday(b.created_at) DESC,b.id DESC";
}

QString selectRows(const Selection &sel,const QString &file,bool paged)
{
    const auto limit=paged ? order(file)+" LIMIT ? OFFSET ?" : QString();
    return columns+" FROM (SELECT b.id"+sel.sql+limit+") selected JOIN batches b ON b.id=selected.id"+
           recipeJoin+order(file);
}

Counts readCounts(const QSqlQuery &q, int i)
{
    return {q.value(i).toLongLong(), q.value(i+1).toLongLong(), q.value(i+2).toLongLong(),
            q.value(i+3).toLongLong(), q.value(i+4).toLongLong(), q.value(i+5).toLongLong()};
}

QDateTime local(const QVariant &v)
{
    return QDateTime::fromString(v.toString(), Qt::ISODateWithMs).toLocalTime();
}

Batch readBatch(const QSqlQuery &q)
{
    return {q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(),
            q.value(3).toString(), q.value(4).toString(), q.value(5).toString(),
            q.value(6).toString(), q.isNull(7) ? QString() : q.value(7).toString(), q.value(8).toString(),
            q.value(9).toString(), q.value(10).toInt(), local(q.value(11)), readCounts(q, 12)};
}

QString resolve(const QDir &base, const QVariant &v)
{
    const QString path = QDir::fromNativeSeparators(v.toString());
    if (path.isEmpty())
        return {};
    return station::connection::relocatedPath(QDir::cleanPath(base.absoluteFilePath(path)));
}
} // namespace

Page search(const QString &file, const Filter &filter, int page)
{
    const auto sel = selectBatches(filter,station::connection::isMySql(file));
    Reader reader;
    reader.open(file);
    Page result;
    auto totals = reader.query("SELECT COUNT(*),SUM(b.planned_count),MIN(b.id)"+sel.sql,sel.params);
    if (!next(totals))
        fail("无法读取批次统计。");
    result.total = totals.value(0).toInt();
    result.counts.planned = totals.value(1).toLongLong();
    result.index = std::clamp(page, 0, std::max(0, result.pages() - 1));
    if (result.total) {
        // 精确命中一批时复用统计查询得到的主键，避免按时间倒序再次扫完整个批次表。
        const auto pageSelection = result.total==1
            ? Selection{" FROM batches b WHERE b.id=?", {totals.value(2)}} : sel;
        auto args = pageSelection.params;
        const bool paged = result.total > Page::size;
        if (paged) args << Page::size << result.index * Page::size;
        auto matches = reader.query(selectRows(pageSelection,file,paged), args);
        while (next(matches))
            result.rows.append(readBatch(matches));
        auto &sum=result.counts;
        if (result.total<=Page::size) {
            for (const auto &row : result.rows) {
                const auto &n=row.counts;
                sum.ok+=n.ok; sum.ng+=n.ng; sum.errors+=n.errors;
                sum.skipped+=n.skipped; sum.confirmed+=n.confirmed;
            }
        } else {
            // 无筛选时直接按判定索引汇总，无需为每个历史批次建立分组临时表。
            const QString scope = sel.params.isEmpty() ? QString() :
                " WHERE t.batch_id IN (SELECT b.id"+sel.sql+")";
            auto counts=reader.query("SELECT t.verdict,COUNT(*) FROM trays t"+scope+" GROUP BY t.verdict",sel.params);
            while (next(counts)) {
                const auto key=counts.value(0).toString();
                const auto n=counts.value(1).toLongLong();
                if (key=="OK") sum.ok=n;
                else if (key=="NG") sum.ng=n;
                else if (key=="ERROR") sum.errors=n;
                else if (key=="SKIPPED") sum.skipped=n;
            }
            auto receipts=reader.query(scope.isEmpty() ? QString("SELECT COUNT(*) FROM placements") :
                "SELECT COUNT(*) FROM placements p JOIN trays t ON t.id=p.tray_id"+scope,sel.params);
            if (!next(receipts)) fail("无法读取回执统计。");
            sum.confirmed=receipts.value(0).toLongLong();
        }
    }
    auto products = reader.query("SELECT DISTINCT product FROM recipes ORDER BY product");
    while (next(products))
        result.products << products.value(0).toString();
    auto versions=reader.query("SELECT r.id,r.product,r.name,v.version_no FROM recipes r "
                               "JOIN recipe_versions v ON v.recipe_id=r.id ORDER BY r.product,r.name,r.id,v.version_no");
    while (next(versions)) {
        const auto id=versions.value(0).toLongLong();
        if (result.recipes.isEmpty() || result.recipes.last().id!=id)
            result.recipes.append({id,versions.value(1).toString(),versions.value(2).toString(),{}});
        const int version=versions.value(3).toInt();
        result.recipes.last().versions << version;
        if (!result.versions.contains(version)) result.versions << version;
    }
    std::sort(result.versions.begin(),result.versions.end());
    auto codes = reader.query("SELECT DISTINCT code FROM defects ORDER BY code");
    while (next(codes))
        result.defects << codes.value(0).toString();
    return result;
}

Review review(const QString &file, const QString &runKey)
{
    Reader reader;
    reader.open(file);
    Review result;
    auto batch = reader.query(columns + ",b.origin,b.error,b.recipe_snapshot,b.result_dir,b.export_status,b.ended_at"
                              " FROM batches b"+recipeJoin+" WHERE b.run_key=?",
                              {runKey});
    if (!next(batch))
        fail("该批次已不存在，请重新查询。");
    result.batch = readBatch(batch);
    QDir base = QFileInfo(file).absoluteDir();
    // 第一阶段归档以工作区为起点，正式库以库文件所在目录为起点。
    if (batch.value(18).toString() == "ARCHIVE") {
        base = QDir(QDir::cleanPath(base.absoluteFilePath("../..")));
        // 原样例库随项目规划文档多移入了一层 docs。
        if (base.dirName() == "docs" && base.exists("项目规划与调研")) base.cdUp();
    }
    result.error = batch.value(19).toString();
    result.recipeSnapshot = batch.value(20).toString();
    result.directory = resolve(base, batch.value(21));
    result.exportStatus = batch.value(22).toString();
    result.ended = local(batch.value(23));
    if (result.batch.runType == "RECHECK") {
        auto source = reader.query("SELECT original.run_key,original.batch_no FROM batches b JOIN batches original "
                                   "ON original.id=b.source_batch_id WHERE b.id=?", {result.batch.id});
        if (next(source)) {
            result.sourceKey = source.value(0).toString();
            result.sourceNumber = source.value(1).toString();
        }
    }

    // 一次读一批的结构化记录。图片只在界面选中相应槽位后加载。
    const auto id = result.batch.id;
    auto trays = reader.query("SELECT h.sequence,h.carrier,h.verdict,h.placement,h.error,h.read_state,"
                              "h.inspect_state,h.save_state,t.input_path,t.marked_path,t.id "
                              "FROM v_tray_history h JOIN trays t ON h.tray_id=t.id "
                              "WHERE h.batch_id=? ORDER BY h.sequence", {id});
    QHash<qint64, int> trayIndex;
    QHash<int, int> bySequence;
    while (next(trays)) {
        bySequence.insert(trays.value(0).toInt(), result.trays.size());
        trayIndex.insert(trays.value(10).toLongLong(), result.trays.size());
        result.trays.append(Tray{trays.value(0).toInt(), trays.value(1).toString(),
            trays.value(2).toString(), trays.value(3).toString(), trays.value(4).toString(),
            trays.value(5).toString(), trays.value(6).toString(), trays.value(7).toString(),
            resolve(base, trays.value(8)), resolve(base, trays.value(9)), {}});
    }
    auto parts = reader.query("SELECT p.id,p.tray_id,p.slot_no,p.verdict,p.summary,p.error,p.source_path,"
                              "p.marked_path FROM slots p JOIN trays t ON p.tray_id=t.id "
                              "WHERE t.batch_id=? ORDER BY t.sequence,p.slot_no", {id});
    QHash<qint64, QPair<int,int>> position;
    while (next(parts)) {
        int row = trayIndex.value(parts.value(1).toLongLong(), -1);
        if (row < 0)
            fail("槽位找不到对应载盘。");
        auto &list = result.trays[row].parts;
        position.insert(parts.value(0).toLongLong(), {row, int(list.size())});
        list.append(Slot{parts.value(2).toInt(), parts.value(3).toString(), parts.value(4).toString(),
                         parts.value(5).toString(), resolve(base, parts.value(6)),
                         resolve(base, parts.value(7)), {}, {}});
    }
    auto partFor = [&](const QSqlQuery &q) -> Slot & {
        auto it = position.constFind(q.value(0).toLongLong());
        if (it == position.cend())
            fail("检测明细找不到对应槽位。");
        return result.trays[it->first].parts[it->second];
    };
    auto defects = reader.query("SELECT d.slot_id,d.code,d.description,d.pin,d.x_px,d.y_px FROM defects d "
                                "JOIN slots p ON d.slot_id=p.id JOIN trays t ON p.tray_id=t.id "
                                "WHERE t.batch_id=? ORDER BY d.slot_id,d.ordinal", {id});
    while (next(defects)) {
        Finding item{defects.value(1).toString(), defects.value(2).toString(), defects.value(3).toInt(), {}};
        if (!defects.isNull(4) && !defects.isNull(5))
            item.pixel = QPointF(defects.value(4).toDouble(), defects.value(5).toDouble());
        partFor(defects).findings.append(item);
    }
    auto measures = reader.query("SELECT m.slot_id,m.item,m.verdict,m.nominal_mm,m.lower_mm,m.upper_mm,"
                                 "m.value_mm FROM measurements m JOIN slots p ON m.slot_id=p.id "
                                 "JOIN trays t ON p.tray_id=t.id WHERE t.batch_id=? ORDER BY m.slot_id,m.ordinal", {id});
    while (next(measures)) {
        Measurement m{measures.value(1).toString(), measures.value(2).toString(),
                      measures.value(3).toDouble(), measures.value(4).toDouble(),
                      measures.value(5).toDouble(), {}};
        if (!measures.isNull(6))
            m.value = measures.value(6).toDouble();
        partFor(measures).measurements.append(m);
    }
    auto events = reader.query("SELECT tray_sequence,event_type,occurred_at,elapsed_ms,payload_json "
                               "FROM station_events WHERE batch_id=? ORDER BY id", {id});
    while (next(events)) {
        auto time = local(events.value(2)).toString("yyyy-MM-dd HH:mm:ss.zzz");
        if (time.isEmpty() && !events.isNull(3))
            time = QString("+%1 ms").arg(events.value(3).toLongLong());
        result.events.append(Event{events.value(0).toInt(), events.value(1).toString(),
                                   time, events.value(4).toString()});
        auto &event = result.events.last();
        if (event.type == "SLOT_SAVED") {
            const auto sequence = QJsonDocument::fromJson(event.details.toUtf8()).object()["sequence"].toInt();
            if (bySequence.contains(sequence)) event.sequence = sequence;
        }
        if (event.type!="INSPECTED" && event.type!="VERDICT_PENDING") continue;
        const int row = bySequence.value(event.sequence,-1);
        if (row < 0) continue;
        auto &tray = result.trays[row];
        const auto images = QJsonDocument::fromJson(event.details.toUtf8()).object()["images"].toArray();
        for (const auto &entry : images) {
            const auto image = entry.toObject();
            const int number = image["slot"].toInt(-1);
            SourceInfo source{image["sha256"].toString(), image["at"].toString(), image["bytes"].toInteger()};
            if (number == 0 && result.batch.product == "round") tray.source = source;
            for (auto &part : tray.parts)
                if (part.number == number || (number == 0 && result.batch.product == "round"))
                    part.source = source;
        }
    }
    return result;
}

namespace {
QByteArray csvRow(QStringList cells)
{
    for (auto &cell : cells) {
        const auto trimmed = cell.trimmed();
        if (!trimmed.isEmpty() && QString("=+-@").contains(trimmed.front()))
            cell.prepend('\'');
        cell.replace("\"", "\"\"");
        cell = "\"" + cell + "\"";
    }
    return (cells.join(',') + "\r\n").toUtf8();
}
} // namespace

int exportCsv(const QString &file, const Filter &filter, const QString &output)
{
    if (!output.endsWith(".csv", Qt::CaseInsensitive))
        fail("请使用 .csv 文件名。");
    const auto sel = selectBatches(filter,station::connection::isMySql(file));
    QList<Batch> rows;
    {
        Reader reader;
        reader.open(file);
        auto matches = reader.query(selectRows(sel,file,false), sel.params);
        while (next(matches))
            rows.append(readBatch(matches));
    } // 在磁盘导出前释放数据库读锁。
    if (rows.isEmpty())
        fail("没有符合条件的批次。");
    QFile csv(output);
    if (!csv.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        fail("无法创建 CSV，请选择未使用的文件名及可写目录。");
    auto write = [&](const QByteArray &bytes) {
        if (csv.write(bytes) != bytes.size()) {
            csv.remove();
            fail("保存 CSV 失败，请检查磁盘剩余空间。");
        }
    };
    write("\xef\xbb\xbf" + csvRow({"库内编号","批次编号","开始时间（本地）","产品","配方","版本","模式","来源",
                                  "工位","PLC 批号","批次状态","计划盘数","已检","OK","NG","ERROR","跳过","确认回执","运行标识"}));
    for (const auto &b : rows) {
        const auto &c = b.counts;
        write(csvRow({QString::number(b.id), b.number, b.started.toString("yyyy-MM-dd HH:mm:ss.zzz"),
                      b.product, b.recipe, QString::number(b.version), b.mode, b.runType, b.station, b.plc,
                      b.status, QString::number(c.planned), QString::number(c.processed()), QString::number(c.ok),
                      QString::number(c.ng), QString::number(c.errors), QString::number(c.skipped),
                      QString::number(c.confirmed), b.key}));
    }
    if (!csv.flush()) {
        csv.remove();
        fail("保存 CSV 失败。");
    }
    return int(rows.size());
}

} // namespace history

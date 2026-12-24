#include "Connection.h"
#include "StationDatabase.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>

namespace station {
namespace {
vision::Verdict verdict(const QString &v)
{
    if (v == "OK") return vision::Verdict::Ok;
    if (v == "NG") return vision::Verdict::Ng;
    if (v == "ERROR") return vision::Verdict::Error;
    require(v == "SKIPPED", "检测判定无效");
    return vision::Verdict::Pending;
}

vision::StepState state(const QString &s)
{
    if (s == "success") return vision::StepState::Succeeded;
    if (s == "failed") return vision::StepState::Failed;
    require(s == "skipped", "工序记录不完整");
    return vision::StepState::Skipped;
}
} // namespace

void StationDatabase::claim(const QString &station)
{
    require(tryClaim(station), "另一窗口正在使用该工位，请先核对原窗口。");
}

bool StationDatabase::tryClaim(const QString &station)
{
    if (mysql()) {
        // 锁跟随写连接，进程退出或连接断开后由 MySQL 释放。
        auto lock = query("SELECT GET_LOCK(SHA2(CONCAT(DATABASE(),':',?),256),0)", {station});
        require(lock.next() && !lock.isNull(0), "无法核对工位锁");
        return lock.value(0).toInt()==1;
    }
    // 系统进程锁防止另一窗口接管正在运行的批次。长批次不会因超时被抢占。
    const auto tag = QCryptographicHash::hash(station.toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    lock_ = std::make_unique<QLockFile>(db_.databaseName() + "." + tag + ".lock");
    lock_->setStaleLockTime(0);
    if (lock_->tryLock(0)) return true;
    require(lock_->error()==QLockFile::LockFailedError, "无法核对工位锁文件");
    return false;
}

int StationDatabase::recoverOffline(const QString &file)
{
    if (!connection::isMySql(file) && !QFileInfo::exists(file)) return 0;
    // 不用批次年龄判断是否失联。只有原写连接/进程释放锁后，才允许收尾。
    const QString condition = "origin='LIVE' AND run_type IN ('OFFLINE','RECHECK') AND status='RUNNING'";
    QList<QPair<qint64,QString>> candidates;
    {
        StationDatabase reader;
        reader.readOnly(file);
        auto rows = reader.query("SELECT id,run_key FROM batches WHERE " + condition);
        while (rows.next()) candidates.append({rows.value(0).toLongLong(),rows.value(1).toString()});
    }
    int count = 0;
    for (const auto &run : candidates) {
        // 每批独立连接，作用域结束即释放锁，异常时也一样。
        StationDatabase writer;
        writer.open(file);
        if (!writer.tryClaim("offline/" + run.second)) continue;
        writer.batch_ = run.first;
        writer.transaction([&] {
            const QString reason = "离线检测或复检异常退出，保留已提交的盘。请核对原图后重新运行。";
            auto row = writer.query("UPDATE batches SET status='INTERRUPTED',ended_at=?,error=?,export_status='FAILED' "
                                    "WHERE id=? AND run_key=? AND " + condition,
                                    {timestamp(),reason,run.first,run.second});
            if (row.numRowsAffected() != 1) return;
            writer.trace("INTERRUPTED",reason);
            writer.systemError("OFFLINE_INTERRUPTED",reason);
            ++count;
        });
    }
    return count;
}

QString StationDatabase::absolute(const QString &file) const
{
    return file.isEmpty() ? QString() : connection::relocatedPath(QDir::cleanPath(QDir(base_).absoluteFilePath(file)));
}

std::vector<RecoveryInfo> StationDatabase::pending(const QString &file)
{
    std::vector<RecoveryInfo> result;
    if (!connection::isMySql(file) && !QFileInfo::exists(file))
        return result;
    if (!db_.isValid())
        readOnly(file);
    auto q = query("SELECT b.run_key,b.batch_no,b.station,b.error,r.product,b.mode,b.plc_batch,b.planned_count,"
                   "(SELECT COUNT(*) FROM trays t WHERE t.batch_id=b.id AND t.verdict IN ('OK','NG','ERROR')),"
                   "(SELECT COUNT(*) FROM trays t JOIN placements p ON p.tray_id=t.id WHERE t.batch_id=b.id) "
                   "FROM batches b JOIN recipe_versions v ON v.id=b.recipe_version_id "
                   "JOIN recipes r ON r.id=v.recipe_id WHERE b.origin='LIVE' AND b.run_type='ONLINE' "
                   "AND b.status IN ('RUNNING','INTERRUPTED') ORDER BY b.id DESC");
    while (q.next()) {
        const auto mode = q.value(5).toString();
        result.push_back({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
            q.value(3).toString(), vision::productByName(q.value(4).toString().toStdString()),
            mode == "both" ? vision::InspectionMode::Both : mode == "measure" ?
              vision::InspectionMode::Measure : vision::InspectionMode::Defect,
            q.value(6).toUInt(), q.value(7).toInt(), q.value(8).toInt(), q.value(9).toInt()});
    }
    return result;
}

void StationDatabase::trace(const QString &type, const QString &reason)
{
    event(0, type, {{"reason", reason}});
    if (type == "LINK_LOST")
        alarm("通信", "LINK_LOST", reason);
    else if (type == "STOP_REQUESTED" || type == "MANUAL_CLOSE" || type == "RESUME_REQUESTED")
        operation(type,QString::number(batch_),type == "MANUAL_CLOSE" ? "SUCCESS" : "REQUESTED",{{"说明",reason}});
    else if (type == "RECONCILED" || type == "INTERRUPTED")
        operation(type,QString::number(batch_),type == "RECONCILED" ? "SUCCESS" : "FAILED",{{"说明",reason}},true);
}

void StationDatabase::interrupt(const QString &reason)
{
    transaction([&] {
        query("UPDATE batches SET status='INTERRUPTED',error=?,ended_at=NULL WHERE id=?", {reason, batch_});
        trace("INTERRUPTED", reason);
    });
}

void StationDatabase::abandon(const QString &file, const QString &key)
{
    require(QFileInfo::exists(file), "数据库不存在");
    open(file);
    auto q = query("SELECT station,id FROM batches WHERE run_key=? AND origin='LIVE' AND run_type='ONLINE'", {key});
    require(q.next(), "找不到需核对的批次");
    const auto station = q.value(0).toString();
    batch_ = q.value(1).toLongLong();
    q.finish();
    claim(station);
    transaction([&] {
        auto change = query("UPDATE batches SET status='STOPPED',ended_at=?,error=? WHERE id=? "
                            "AND status IN ('RUNNING','INTERRUPTED')",
                            {timestamp(), "操作员已核对并终止本地记录，未下发设备指令", batch_});
        require(change.numRowsAffected() == 1, "任务状态已变化，请刷新后重新核对。");
        trace("MANUAL_CLOSE", "仅关闭本地任务，未推测分拣去向");
    });
}

void StationDatabase::restoreSlots(qint64 tray, vision::TaskRecord &task)
{
    auto q = query("SELECT id,slot_no,verdict,source_path,marked_path,error FROM slots WHERE tray_id=? "
                   "ORDER BY slot_no", {tray});
    int count = 0;
    while (q.next()) {
        require(q.value(1).toInt() == ++count, "已保存的槽位不连续");
        const auto result = verdict(q.value(2).toString());
        if (product_ == vision::Product::Round) {
            if (result == vision::Verdict::Ng)
                task.missing.push_back(count);
            continue;
        }
        vision::FrameRecord frame;
        frame.slot = count;
        frame.verdict = result;
        frame.input = absolute(q.value(3).toString()).toStdWString();
        if (frame.input.empty())
            frame.input = task.input / QString("slot_%1.png").arg(count,2,10,QChar('0')).toStdWString();
        frame.marked = absolute(q.value(4).toString()).toStdWString();
        frame.error = q.value(5).toString().toStdString();
        if (result == vision::Verdict::Ng)
            task.rejected.push_back(count);
        auto d = query("SELECT code,description,pin,x_px,y_px FROM defects WHERE slot_id=? ORDER BY ordinal",
                       {q.value(0)});
        while (d.next()) {
            const auto code = d.value(0).toString();
            if (code == "EMPTY") {
                frame.result.present = false;
                task.missing.push_back(count);
            }
            frame.result.findings.push_back({code.toStdString(), d.value(1).toString().toStdString(),
                {d.value(3).toDouble(), d.value(4).toDouble()}, d.value(2).toInt()});
        }
        auto m = query("SELECT item,nominal_mm,lower_mm,upper_mm,value_mm FROM measurements "
                       "WHERE slot_id=? ORDER BY ordinal", {q.value(0)});
        while (m.next())
            frame.result.measurements.push_back({m.value(0).toString().toStdString(), m.value(1).toDouble(),
                m.value(2).toDouble(), m.value(3).toDouble(),
                m.isNull(4) ? std::optional<double>() : std::optional<double>(m.value(4).toDouble())});
        task.frames.push_back(std::move(frame));
    }
    require(count == vision::spec(product_).capacity ||
            (product_ == vision::Product::Round && task.verdict == vision::Verdict::Error && !count),
            "原盘检测明细不完整");
}

RecoveryRecord StationDatabase::restore(const QString &file, const QString &key)
{
    RecoveryRecord run;
    require(QFileInfo::exists(file), "数据库不存在");
    open(file);
    const auto list = pending(file);
    auto it = std::find_if(list.begin(), list.end(), [&](const auto &r) { return r.key == key; });
    require(it != list.end(), "原批次已结束或不存在");
    run.info = *it;
    claim(it->station);
    auto b = query("SELECT id,recipe_snapshot,result_dir FROM batches WHERE run_key=? "
                   "AND status IN ('RUNNING','INTERRUPTED')", {key});
    require(b.next(), "原批次状态已改变");
    batch_ = b.value(0).toLongLong();
    planned_ = it->planned;
    plcBatch_ = it->plcBatch;
    product_ = it->product;
    const auto p = QJsonDocument::fromJson(b.value(1).toByteArray()).object();
    run.directory = absolute(b.value(2).toString());
    b.finish();
    const auto &model = vision::spec(product_);
    require(plcBatch_ && planned_ > 0 && planned_ <= 6 && QDir(run.directory).exists() &&
            QFileInfo(run.directory).fileName() == it->number && p["product"].toString() == model.key &&
            p["mode"].toString() == vision::modeName(it->mode) && p["capacity"].toInt() == model.capacity &&
            p["width_px"].toInt() == model.width && p["height_px"].toInt() == model.height &&
            p["field_width_mm"].toDouble() == model.fieldWidth, "原批次目录或配方规格不匹配");
    run.recipe = {product_, it->mode, {p["span_tol_mm"].toDouble(),p["pitch_tol_mm"].toDouble(),
                                       p["offset_tol_mm"].toDouble()}};
    if (product_ == vision::Product::Round) {
        run.reference = absolute(p["reference"].toString());
        QFile f(run.reference);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        require(f.open(QIODevice::ReadOnly) && hash.addData(&f) &&
                hash.result().toHex() == p["reference_sha256"].toString().toLatin1(), "原标定参考图已改变");
    } else {
        vision::validate(run.recipe);
    }
    auto setup = query("SELECT payload_json FROM station_events WHERE batch_id=? AND event_type='PLC_BASELINE'",
                       {batch_});
    require(setup.next(), "缺少启动前的工位记录，无法自动接续，请核对现场。");
    const auto initial = QJsonDocument::fromJson(setup.value(0).toByteArray()).object();
    run.remaining = initial["remaining"].toInt(-1);
    run.stored = initial["stored"].toInt(-1);
    run.capture = connection::relocatedPath(initial["capture"].toString());
    run.port = initial["port"].toInt();
    run.slotMode = initial["slotMode"].toBool();
    require(run.remaining >= planned_ && run.stored >= 0 && run.remaining + run.stored <= 6 &&
            QFileInfo(run.capture).fileName() == QString("batch_%1").arg(plcBatch_), "原工位记录无效");
    setup.finish();
    if (run.slotMode) {
        auto images = query("SELECT payload_json FROM station_events WHERE batch_id=? "
                            "AND event_type='SLOT_SAVED' ORDER BY id", {batch_});
        while (images.next())
            run.cameraEvents.push_back(QJsonDocument::fromJson(images.value(0).toByteArray()).object());
    }

    auto t = query("SELECT t.id,t.sequence,t.verdict,t.input_path,t.marked_path,t.part_count,t.read_state,"
                   "t.inspect_state,t.save_state,t.error,t.remaining_before,t.stored_before,t.carrier,"
                   "p.destination,p.ng_slot FROM trays t LEFT JOIN placements p ON p.tray_id=t.id "
                   "WHERE t.batch_id=? ORDER BY t.sequence", {batch_});
    while (t.next()) {
        const int seq = t.value(1).toInt();
        const auto carrier = t.value(12).toString();
        require(!run.pending && seq == completed_ + 1 && seq <= planned_ &&
                !t.isNull(10) && !t.isNull(11) && t.value(10).toInt() == run.remaining &&
                t.value(11).toInt() == run.stored, "已保存的盘序、余料或暂存数不连续");
        if (product_ != vision::Product::Round)
            require(confirmed_ == completed_ && carrier == QString(QChar('A' + 6 - run.remaining)),
                    "原实物盘号或放盘回执不一致");
        run.carrier = carrier.isEmpty() ? 0 : carrier.at(0).unicode() - 'A' + 1;
        if (t.value(2).toString() == "PENDING") {
            run.pending = true;
            continue;
        }
        vision::TaskRecord task;
        task.input = absolute(t.value(3).toString()).toStdWString();
        task.marked = absolute(t.value(4).toString()).toStdWString();
        task.partCount = t.value(5).toUInt();
        task.verdict = verdict(t.value(2).toString());
        task.read = state(t.value(6).toString());
        task.inspect = state(t.value(7).toString());
        task.save = state(t.value(8).toString());
        task.error = t.value(9).toString().toStdString();
        restoreSlots(t.value(0).toLongLong(), task);
        run.tasks.push_back(std::move(task));
        ++completed_;
        const bool ng = run.tasks.back().verdict == vision::Verdict::Ng;
        if (!t.isNull(13)) {
            require(product_ != vision::Product::Round &&
                    t.value(13).toString() == (ng ? "NG" : "BELT") &&
                    t.value(14).toInt() == (ng ? run.stored + 1 : 0), "原回执与已保存判定冲突");
            run.placements.push_back({plcBatch_,seq,run.carrier,t.value(14).toInt()});
            ++confirmed_;
            --run.remaining;
            run.stored += int(ng);
        } else if (product_ == vision::Product::Round) {
            // 圆件协议只有累计数，后一盘交接证明前一盘已进给。最后一盘留待现场核对。
            --run.remaining;
            run.stored += int(ng);
        }
    }
    require(it->processed == completed_ && it->confirmed == confirmed_, "原批次记录已变化");
    // 接续后从已提交的事件还原原图指纹，不能拿当前磁盘文件重新计算历史基准。
    auto evidence = query("SELECT tray_sequence,payload_json FROM station_events "
                          "WHERE batch_id=? AND event_type='VERDICT_PENDING'", {batch_});
    while (evidence.next()) {
        const int seq=evidence.value(0).toInt();
        require(seq>=1 && seq<=completed_,"原图记录盘序无效");
        auto &task=run.tasks[seq-1];
        const auto images=QJsonDocument::fromJson(evidence.value(1).toByteArray()).object()["images"].toArray();
        for (const auto &entry : images) {
            const auto image=entry.toObject();
            const int slot=image["slot"].toInt(-1);
            vision::SourceStamp stamp{image["sha256"].toString().toStdString(),image["at"].toString().toStdString(),
                                      image["bytes"].toInteger()};
            if (slot==0 && product_==vision::Product::Round) task.source=stamp;
            else if (slot>0 && slot<=int(task.frames.size())) task.frames[slot-1].source=stamp;
        }
    }
    if (product_ == vision::Product::Round && completed_ && !run.pending) {
        ++run.remaining;
        run.stored -= int(run.tasks.back().verdict == vision::Verdict::Ng);
    }
    auto flags = query("SELECT event_type FROM station_events WHERE batch_id=? AND "
                       "(tray_sequence=? OR event_type='STOP_REQUESTED')", {batch_, completed_});
    while (flags.next()) {
        const auto kind = flags.value(0).toString();
        run.acknowledged |= kind == "WRITE_ACK";
        run.echoed |= kind == "VERDICT_ECHO";
        run.stopping |= kind == "STOP_REQUESTED";
    }
    transaction([&] {
        query("UPDATE batches SET status='RUNNING',error=NULL WHERE id=?", {batch_});
        trace("RESUME_REQUESTED", "操作员请求核对原批次");
    });
    return run;
}
} // namespace station

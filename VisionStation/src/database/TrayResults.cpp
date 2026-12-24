#include "StationDatabase.h"
#include <QFileInfo>
#include <QJsonArray>
#include <algorithm>

namespace station {
namespace {
QString carrierName(int carrier)
{
    return carrier > 0 ? QString(QChar('A' + carrier - 1)) : QString();
}

QString text(const std::string &value)
{
    return value.empty() ? QString() : QString::fromStdString(value);
}
} // namespace

void StationDatabase::ready(int sequence, const QString &input, int carrier, int remaining, int stored)
{
    require(plcBatch_ && sequence == completed_ + 1 && sequence <= planned_, "就绪盘序不匹配");
    require(product_ == vision::Product::Round || (carrier > 0 && confirmed_ == completed_),
            "上一盘尚未确认，不能交接下一盘");
    auto existing = query("SELECT input_path,carrier,remaining_before,stored_before,verdict FROM trays "
                          "WHERE batch_id=? AND sequence=?", {batch_, sequence});
    if (existing.next()) {
        require(existing.value(0).toString() == path(input.toStdWString()) &&
                existing.value(1).toString() == carrierName(carrier) && existing.value(2).toInt() == remaining &&
                existing.value(3).toInt() == stored && existing.value(4).toString() == "PENDING",
                "原交接信息已变化，禁止覆盖");
        return;
    }
    transaction([&] {
        query("INSERT INTO trays(batch_id,sequence,carrier,input_path,remaining_before,stored_before)"
              " VALUES(?,?,?,?,?,?)", {batch_, sequence, carrierName(carrier), path(input.toStdWString()),
                                        remaining, stored});
        event(sequence, "TRAY_READY", {{"carrier", carrierName(carrier)}, {"remaining", remaining},
                                       {"ng_count", stored}});
    });
}

void StationDatabase::saveFrames(qint64 tray, const vision::TaskRecord &task)
{
    require(task.frames.size() == size_t(vision::spec(product_).capacity), "电子件盘槽位明细不完整");
    for (const auto &frame : task.frames) {
        const bool valid = frame.verdict == vision::Verdict::Ok || frame.verdict == vision::Verdict::Ng;
        auto input = path(frame.input);
        if (!valid && !QFileInfo::exists(QString::fromStdWString(frame.input.wstring())))
            input = {};
        const auto slot = query("INSERT INTO slots(tray_id,slot_no,verdict,summary,source_path,marked_path,error)"
                                " VALUES(?,?,?,?,?,?,?)",
                                {tray, frame.slot, vision::verdictName(frame.verdict),
                                 valid ? text(frame.result.summary()) : QString(), input, path(frame.marked),
                                 text(frame.error)}).lastInsertId();
        int ordinal = 0;
        for (const auto &f : frame.result.findings)
            query("INSERT INTO defects(slot_id,ordinal,code,description,pin,x_px,y_px) VALUES(?,?,?,?,?,?,?)",
                  {slot, ++ordinal, text(f.code), text(f.text), f.pin ? QVariant(f.pin) : QVariant(),
                   f.pixel.x, f.pixel.y});
        ordinal = 0;
        for (const auto &m : frame.result.measurements)
            query("INSERT INTO measurements(slot_id,ordinal,item,nominal_mm,lower_mm,upper_mm,value_mm,verdict)"
                  " VALUES(?,?,?,?,?,?,?,?)",
                  {slot, ++ordinal, text(m.name), m.nominal, m.lower, m.upper,
                   m.value ? QVariant(*m.value) : QVariant(), m.passed() ? "OK" : m.value ? "NG" : "NA"});
    }
}

void StationDatabase::saveRound(qint64 tray, const vision::TaskRecord &task)
{
    // 一张圆件图覆盖所有槽。无法检测时没有槽位结论，不能推测为满盘。
    if (task.verdict == vision::Verdict::Error)
        return;
    for (int slot = 1; slot <= vision::spec(product_).capacity; ++slot) {
        const bool missing = std::find(task.missing.begin(), task.missing.end(), slot) != task.missing.end();
        const auto id = query("INSERT INTO slots(tray_id,slot_no,verdict,summary,source_path,marked_path)"
                              " VALUES(?,?,?,?,?,?)",
                              {tray, slot, missing ? "NG" : "OK", missing ? "缺件" : "有件",
                               path(task.input), path(task.marked)}).lastInsertId();
        if (missing)
            query("INSERT INTO defects(slot_id,ordinal,code,description) VALUES(?,1,'MISSING_PART','缺件')", {id});
    }
}

void StationDatabase::save(int sequence, const vision::TaskRecord &task)
{
    require(sequence == completed_ + 1 && sequence <= planned_ && task.verdict != vision::Verdict::Pending,
            "检测结果盘序或状态不正确");
    transaction([&] {
        if (!plcBatch_)
            query("INSERT INTO trays(batch_id,sequence,input_path) VALUES(?,?,?)",
                  {batch_, sequence, path(task.input)});
        const auto verdict = vision::verdictName(task.verdict);
        const auto count = task.verdict == vision::Verdict::Error ? QVariant() : QVariant(qint64(task.partCount));
        auto row = query("UPDATE trays SET marked_path=?,part_count=?,verdict=?,read_state=?,inspect_state=?,"
                         "save_state=?,inspected_at=?,error=? WHERE batch_id=? AND sequence=? "
                         "AND input_path=? AND verdict='PENDING'",
                         {path(task.marked), count, verdict, vision::stateName(task.read),
                          vision::stateName(task.inspect), vision::stateName(task.save), timestamp(),
                          text(task.error), batch_, sequence, path(task.input)});
        require(row.numRowsAffected() == 1, "本盘未就绪、图像来源不匹配或已保存");
        auto id = query("SELECT id FROM trays WHERE batch_id=? AND sequence=?", {batch_, sequence});
        require(id.next(), "未找到载盘");
        const auto tray = id.value(0).toLongLong();
        if (product_ == vision::Product::Round)
            saveRound(tray, task);
        else
            saveFrames(tray, task);
        if (task.verdict == vision::Verdict::Error)
            systemError(task.read == vision::StepState::Failed ? "IMAGE_READ" : "INSPECTION",
                        task.error.empty() ? QString("本盘无法判定") : text(task.error), sequence);
        if (task.save == vision::StepState::Failed)
            systemError("IMAGE_SAVE",task.error.empty() ? QString("标注图未保存") : text(task.error),sequence);
        QJsonArray images;
        auto record = [&](int slot, const vision::SourceStamp &stamp) {
            if (!stamp.sha256.empty())
                images.append(QJsonObject{{"slot",slot},{"sha256",text(stamp.sha256)},
                                          {"bytes",stamp.bytes},{"at",text(stamp.recordedAt)}});
        };
        record(0,task.source); // 四孔盘共用一张图
        for (const auto &frame : task.frames) record(frame.slot,frame.source);
        event(sequence, plcBatch_ ? "VERDICT_PENDING" : "INSPECTED",
              {{"verdict", verdict}, {"save", vision::stateName(task.save)}, {"images",images}});
    });
    ++completed_;
}

void StationDatabase::confirm(const vision::TrayPlacement &p)
{
    require(plcBatch_ && p.batch == plcBatch_ && product_ != vision::Product::Round &&
            p.sequence == confirmed_ + 1 && p.sequence == completed_, "放盘回执与本批已检盘不符");
    transaction([&] {
        auto t = query("SELECT id,carrier,stored_before FROM trays WHERE batch_id=? AND sequence=?",
                       {batch_, p.sequence});
        require(t.next() && t.value(1).toString() == carrierName(p.carrier) &&
                (!p.ngSlot || p.ngSlot == t.value(2).toInt() + 1), "实际盘号或暂存位不匹配");
        query("INSERT INTO placements(tray_id,destination,ng_slot,confirmed_at,evidence) VALUES(?,?,?,?,?)",
              {t.value(0), p.ngSlot ? "NG" : "BELT", p.ngSlot ? QVariant(p.ngSlot) : QVariant(),
               timestamp(), "PLC_FEED_CONFIRMED"});
        event(p.sequence, "FEED_CONFIRMED", {{"carrier", carrierName(p.carrier)}, {"ng_slot", p.ngSlot}});
    });
    ++confirmed_;
}
} // namespace station

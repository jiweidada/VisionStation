#include "Recheck.h"
#include "database/HistoryRepository.h"
#include "database/Journal.h"
#include "database/RecipeStore.h"
#include "database/SourceEvidence.h"
#include <QFile>
#include "database/StationDatabase.h"
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QUuid>

namespace station {
namespace {
using Originals = QHash<QString,history::SourceInfo>;

std::vector<std::filesystem::path> recordedInputs(const history::Review &source, vision::Product product,
                                                  Originals &originals)
{
    require(source.batch.status == "COMPLETED" && source.trays.size() == source.batch.counts.planned &&
            source.batch.counts.errors == 0, "只允许复检原图齐全且已完成的批次。");
    const bool round = product == vision::Product::Round;
    std::vector<std::filesystem::path> inputs;
    QSet<QString> names;
    for (const auto &t : source.trays) {
        const auto prefix = QString("第 %1 盘").arg(t.sequence);
        require(t.sequence == int(inputs.size())+1 && (t.verdict=="OK" || t.verdict=="NG") &&
                t.parts.size() == vision::spec(product).capacity && !t.original.isEmpty(),
                prefix + "的原始载盘记录不完整。");
        const auto input = QDir::cleanPath(t.original);
        const auto name = QFileInfo(input).fileName().toLower();
        require(!name.isEmpty() && !names.contains(name),prefix + "的文件名重复或无效。");
        names.insert(name);
        for (int i=0; i<t.parts.size(); ++i) {
            const auto &part = t.parts[i];
            const auto expected = round ? input :
                QDir(input).filePath(QString("slot_%1.png").arg(i+1,2,10,QChar('0')));
            require(part.number == i+1 && part.original == expected && QFileInfo(expected).isFile(),
                    prefix + QString("槽 %1 的原图不存在或路径不一致。").arg(i+1));
            const auto &stamp = part.source;
            require(stamp.sha256.size()==64 && stamp.bytes>0,
                    prefix + "未记录完整的原图指纹，仍可查看历史结果，无法验证同图复检。");
            if (round && i>0) continue;
            QFile image(expected);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            require(image.open(QIODevice::ReadOnly) && image.size()==stamp.bytes && hash.addData(&image) &&
                    QString::fromLatin1(hash.result().toHex())==stamp.sha256,
                    prefix + QString("槽 %1 原图内容已改变或无法读取，复检已取消。").arg(i+1));
            originals.insert(expected,stamp);
        }
        inputs.emplace_back(input.toStdWString());
    }
    return inputs;
}
} // namespace

QString recheck(const QString &file, const QString &output, const QString &key, qint64 version,
                const std::function<void(int,int)> &progress)
{
    StationDatabase db;
    BatchStart setup;
    bool created = false, writing = false, checking = false;
    try {
        const auto source = history::review(file,key);
        auto profile = RecipeStore::get(file,version);
        const auto &original = source.batch;
        require(original.product == vision::spec(profile.recipe.product).key,"原批次和复检配方产品不一致。");
        profile.recipe.mode = original.mode == "both" ? vision::InspectionMode::Both :
                              original.mode == "measure" ? vision::InspectionMode::Measure : vision::InspectionMode::Defect;
        setup = {file, QUuid::createUuid().toString(QUuid::WithoutBraces), {}, profile.reference,
                 original.station, profile.recipe, int(source.trays.size()), 0, version, key};
        vision::BatchRequest request;
        Originals originals;
        checking = true;
        request.recordedInputs = recordedInputs(source,profile.recipe.product,originals);
        checking = false;
        request.outputRoot = QDir(output).filePath("rechecks").toStdWString();
        request.reference = profile.reference.toStdWString();
        request.recipe = profile.recipe;
        vision::BatchEvents events;
        events.fingerprint = [&](const auto &path,const auto &bytes) {
            auto stamp = sourceStamp(path,bytes);
            const auto name = QDir::fromNativeSeparators(QString::fromStdWString(path.wstring()));
            const auto expected = originals.value(name);
            require(expected.bytes==stamp.bytes && expected.sha256==QString::fromStdString(stamp.sha256),
                    "复检读图时发现原图内容已改变 " + name);
            return stamp;
        };
        events.deferExport = [] { return true; };
        events.prepared = [&](const auto &folder, std::size_t) {
            setup.directory = QString::fromStdWString(folder.wstring());
            writing = true;
            db.begin(setup);
            writing = false;
            created = true;
        };
        int seq = 0;
        events.completed = [&](const vision::TaskRecord &task) {
            writing = true;
            db.save(++seq,task);
            writing = false;
            if (progress) progress(seq,setup.count);
        };
        const auto report = vision::runBatch(request,events);
        writing = true;
        const auto failure=db.finishAndExport(report.failed ? "FAILED" : "COMPLETED",
                  report.failed ? QString("复检中有载盘无法判定") : QString(),report,-1);
        created=false;
        writing=false;
        if (!failure.isEmpty()) throw std::runtime_error(failure.toStdString());
        return setup.runKey;
    } catch (const std::exception &e) {
        const auto error = QString::fromUtf8(e.what());
        try {
            if (writing)
                Journal::emergency(file,setup.runKey,error);
            if (created && !writing)
                db.finish("FAILED",error,false,-1);
            else if (!created)
                Journal::record(file,"RECHECK",key,"FAILED",{{"说明",error}},
                                checking ? "SOURCE_CHANGED" : QString(),"RECHECK_FAILED",key);
        } catch (const std::exception &logError) {
            Journal::emergency(file,setup.runKey,error + " · " + QString::fromUtf8(logError.what()));
        }
        throw;
    }
}
} // namespace station

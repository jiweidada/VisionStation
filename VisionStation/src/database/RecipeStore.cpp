#include "Connection.h"
#include "RecipeStore.h"
#include "StationDatabase.h"
#include "execution/image/ImageIO.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <cmath>

namespace station {
namespace {
Profile readProfile(const QSqlQuery &q, const QString &base)
{
    Profile p;
    p.id = q.value(0).toLongLong();
    p.name = q.value(1).toString();
    const auto product = vision::productByName(q.value(2).toString().toStdString());
    p.versionId = q.value(3).toLongLong();
    p.version = q.value(4).toInt();
    p.current = q.value(5).toInt() == p.version;
    p.reason = q.value(6).toString();
    p.published = q.value(7).toString();
    p.params = QJsonDocument::fromJson(q.value(8).toByteArray()).object();
    p.recipe = {product, product == vision::Product::Round ? vision::InspectionMode::Defect : vision::InspectionMode::Both,
                {p.params.value("span_tol_mm").toDouble(),p.params.value("pitch_tol_mm").toDouble(),
                 p.params.value("offset_tol_mm").toDouble()}};
    const auto ref = p.params.value("reference").toString();
    if (!ref.isEmpty()) p.reference = QDir::cleanPath(QDir(base).absoluteFilePath(ref));
    return p;
}

const QString selectProfiles =
    "SELECT r.id,r.name,r.product,v.id,v.version_no,r.current_version,v.change_reason,v.published_at,v.params_json "
    "FROM recipes r JOIN recipe_versions v ON v.recipe_id=r.id ";

void validateValues(const Profile &p)
{
    if (p.recipe.product == vision::Product::Round) {
        require(!p.reference.isEmpty() && QFileInfo(p.reference).isFile(), "请选择完整的四孔参考图。");
        vision::calibrateTray(vision::readImage(p.reference.toStdWString()));
        return;
    }
    vision::validate(p.recipe);
    const auto standard = vision::defaultsFor(p.recipe.product);
    const auto &limits = p.recipe.limits;
    const auto valid = [](double value, double base) {
        return base == 0 ? value == 0 : std::isfinite(value) && value >= .001 && value <= 10;
    };
    require(valid(limits.span,standard.span) && valid(limits.pitch,standard.pitch) &&
            valid(limits.offset,standard.offset),"有效公差范围为 0.001～10 mm，未启用的项目必须为 0。");
}

QString archiveReference(const QString &base, const QString &file)
{
    QFile input(file);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    require(input.open(QIODevice::ReadOnly) && hash.addData(&input), "无法读取参考图");
    const auto dir = QDir(base).filePath("recipe-references");
    require(QDir().mkpath(dir),"无法创建配方参考图库");
    const auto output = QDir(dir).filePath(QString::fromLatin1(hash.result().toHex()) + "." +
                                           QFileInfo(file).suffix().toLower());
    if (!QFileInfo::exists(output))
        require(QFile::copy(file,output),"无法保存配方参考图");
    QFile saved(output);
    QCryptographicHash check(QCryptographicHash::Sha256);
    require(saved.open(QIODevice::ReadOnly) && check.addData(&saved) && check.result()==hash.result(),
            "参考图内容发生变化，请重新核对。");
    return output;
}
} // namespace

QList<Profile> RecipeStore::list(const QString &file, bool currentOnly)
{
    QList<Profile> profiles;
    if (!connection::isMySql(file) && !QFileInfo::exists(file)) return profiles;
    StationDatabase db;
    db.readOnly(file);
    auto q = db.query(selectProfiles + (currentOnly ? " WHERE r.current_version=v.version_no " : "") +
                      " ORDER BY r.product,r.name,v.version_no DESC");
    while (q.next()) profiles << readProfile(q,db.base_);
    require(!q.lastError().isValid(),q.lastError().text());
    return profiles;
}

Profile RecipeStore::get(const QString &file, qint64 version)
{
    StationDatabase db;
    db.readOnly(file);
    auto q = db.query(selectProfiles + " WHERE v.id=?", {version});
    require(q.next(), "未找到所选配方版本。");
    auto p = readProfile(q,db.base_);
    validateValues(p);
    BatchStart setup;
    setup.recipe = p.recipe;
    setup.reference = p.reference;
    require(StationDatabase::parameters(setup,db.path(p.reference.toStdWString())) == p.params,
            "版本参数与当前产品规格不符，或参考图已变化。");
    return p;
}

qint64 RecipeStore::save(const QString &file, const Profile &profile, const QString &reason, qint64 copiedFrom)
{
    const auto name = profile.name.trimmed();
    require(!name.isEmpty() && name.size()<=60 && !name.contains('\n') && !name.contains('\r'),
            "请填写 1～60 个字符的配方名称。");
    require(!reason.trimmed().isEmpty(),"请填写变更说明。");
    validateValues(profile);
    const auto &model = vision::spec(profile.recipe.product);
    StationDatabase db;
    db.open(file);
    BatchStart setup;
    setup.recipe = profile.recipe;
    if (profile.recipe.product == vision::Product::Round)
        setup.reference = archiveReference(db.base_,profile.reference);
    const QString ref = db.path(setup.reference.toStdWString());
    const auto params = StationDatabase::parameters(setup,ref);
    const auto json = QString::fromUtf8(QJsonDocument(params).toJson(QJsonDocument::Compact));
    qint64 versionId = 0;
    db.transaction([&] {
        qint64 id = profile.id;
        int version = 1;
        if (!id) {
            require(name != QString::fromUtf8(model.name),"该名称保留给内置配方，请使用其他名称。");
            auto existing = db.query("SELECT 1 FROM recipes WHERE product=? AND name=?", {model.key,name});
            require(!existing.next(),"该产品已有同名配方。");
            if (copiedFrom) {
                auto from = db.query(selectProfiles+" WHERE v.id=? AND r.product=?", {copiedFrom,model.key});
                require(from.next(),"复制来源不存在或产品不一致。");
            }
            id = db.query("INSERT INTO recipes(product,name) VALUES(?,?)",{model.key,name}).lastInsertId().toLongLong();
        } else {
            // 历史版本不可修改，编辑时只锁定配方当前指针。
            auto current = db.query(selectProfiles+" WHERE r.id=? AND r.name=? AND r.product=? AND "
                                    "r.current_version=v.version_no"+(db.mysql() ? " FOR UPDATE OF r" : ""),
                                    {id,name,model.key});
            require(current.next() && current.value(3).toLongLong()==profile.versionId,
                    "当前版本已经变化，请刷新后再编辑。");
            require(readProfile(current,db.base_).params != params,"参数没有变化，无需新增版本。");
            auto n = db.query("SELECT MAX(version_no)+1 FROM recipe_versions WHERE recipe_id=?", {id});
            require(n.next(),"无法分配版本号");
            version = n.value(0).toInt();
        }
        versionId = db.query("INSERT INTO recipe_versions(recipe_id,version_no,params_json,reference_path,"
                             "change_reason,published_at) VALUES(?,?,?,?,?,?)",
                             {id,version,json,ref,reason.trimmed(),timestamp()}).lastInsertId().toLongLong();
        db.query("UPDATE recipes SET current_version=?,managed=1 WHERE id=?", {version,id});
        db.operation(profile.id ? "EDIT_RECIPE" : copiedFrom ? "COPY_RECIPE" : "CREATE_RECIPE",name,"SUCCESS",
                     {{"产品",model.key},{"版本",version},{"版本编号",versionId},{"来源版本编号",copiedFrom},
                      {"说明",reason.trimmed()}});
    });
    return versionId;
}

void RecipeStore::restore(const QString &file, qint64 version, const QString &reason)
{
    require(!reason.trimmed().isEmpty(),"请填写恢复原因。");
    const auto p = get(file,version);
    StationDatabase db;
    db.open(file);
    db.transaction([&] {
        auto current = db.query("SELECT current_version FROM recipes WHERE id=?"+db.lockRow(),{p.id});
        require(current.next() && current.value(0).toInt()!=p.version,"此版本已是当前版本。");
        db.query("UPDATE recipes SET current_version=?,managed=1 WHERE id=?", {p.version,p.id});
        db.operation("RESTORE_RECIPE",p.name,"SUCCESS",{{"原版本",current.value(0).toInt()},
                     {"恢复至",p.version},{"说明",reason.trimmed()}});
    });
}

QList<ProfileChange> RecipeStore::compare(const Profile &a, const Profile &b)
{
    require(a.recipe.product==b.recipe.product, "只能对比同一产品的配方。");
    QList<ProfileChange> result;
    const QList<QPair<QString,QString>> fields{
        {"capacity","槽位数"},{"width_px","图像宽度 / px"},{"height_px","图像高度 / px"},
        {"field_width_mm","视野宽度 / mm"},{"span_tol_mm","孔距或跨距公差 / mm"},
        {"pitch_tol_mm","引脚节距公差 / mm"},{"offset_tol_mm","最大偏移 / mm"},
        {"reference","参考图"},{"reference_sha256","参考图校验值"}};
    for (const auto &field : fields) {
        const auto x = a.params.value(field.first), y = b.params.value(field.first);
        if (x.isUndefined() && y.isUndefined()) continue;
        result.append({field.second,x.toVariant().toString(),y.toVariant().toString(),x!=y});
    }
    return result;
}
} // namespace station

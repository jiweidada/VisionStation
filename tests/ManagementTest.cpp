#include "application/StationController.h"
#include "application/Recheck.h"
#include "database/StationDatabase.h"
#include "ui/history/HistoryWindow.h"
#include "ui/management/JournalWindow.h"
#include "ui/management/RecipeDialog.h"
#include "ui/management/RecheckDialog.h"
#include "SqlProbe.h"
#include <QtWidgets>
#include <limits>
#include <stdexcept>

namespace {
using namespace station;
using vision::Product;
using vision::InspectionMode;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

template<class Fn> void fails(Fn fn,const char *message)
{
    try { fn(); } catch (const std::exception &) { return; }
    throw std::runtime_error(message);
}

template<class Fn> void wait(Fn fn,const char *message)
{
    QElapsedTimer time;
    time.start();
    do {
        QApplication::processEvents(QEventLoop::AllEvents,20);
        if (fn()) return;
        QThread::msleep(4);
    } while (time.elapsed()<50000);
    throw std::runtime_error(message);
}

template<class T=QPushButton> T *control(QWidget &w,const char *name)
{
    auto *item=w.findChild<T *>(name);
    check(item,name);
    return item;
}

void present(QWidget &w,int width=1200,int height=745)
{
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.resize(width,height);
    w.show();
    QApplication::processEvents();
}

QString output;
void capture(QWidget &w,const QString &name)
{
    if (output.isEmpty()) return;
    QApplication::processEvents();
    check(w.grab().save(output+"/"+name+".png"),"Cannot save screenshot");
}

void logs(const QString &file)
{
    const bool mysql=connection::isMySql(file);
    auto initial=Journal::read(file,{});
    check(initial.error.isEmpty() && initial.rows.isEmpty() && (mysql || !QFileInfo::exists(file)),
          "Expected an empty journal");
    {
        StationDatabase db;
        BatchStart s;
        s.file=file;
        s.recipe=vision::makeRecipe(Product::Pico,InspectionMode::Both);
        s.station="pico_line"; s.plcBatch=87513; s.count=2;
        s.directory=QFileInfo(file).absolutePath()+"/line_001"; s.runKey="link";
        db.begin(s);
        if (mysql) {
            fails([&]{StationDatabase other; other.abandon(file,s.runKey);},"Second station owner");
            check(history::search(file,{}).rows.first().status=="RUNNING","Unexpected station takeover");
        }
        db.trace("LINK_LOST","PLC 连接中断，正在重连 1 / 3");
        db.trace("LINK_LOST","PLC 连接中断，正在重连 2 / 3");
        check(Journal::read(file,{}).active==1,"Duplicate link alarm");
        db.recovered("LINK_LOST","核对现场通过，继续当前批次");
        db.alarm("PLC","PLC_03","气缸到位超时，请先检查工位。");
        db.finish("FAILED","气缸到位超时",true,-1);
    }
    Journal::record(file,"MANUAL_MODE","Pico 开发板","SUCCESS",{{"说明","切换至手动模式"}});
    Journal::record(file,"MANUAL_ACTION","Pico 开发板","REJECTED",{{"说明","请先将四个气缸全部缩回"}},"INTERLOCK");
    Journal::record(file,"START","离线检测","FAILED",{{"说明","未找到已发布的载盘目录"}},{},"PREPARE_FAILED");
    check(!Journal::emergency(file,"database-test","模拟数据库不可写，已停止推进。").isEmpty(),"Emergency write failed");
    LogFilter f;
    LogFilter operation;
    operation.kind=LogKind::Operation;
    operation.text="启动检测";
    const auto translated=Journal::read(file,operation);
    operation.text="START";
    const auto code=Journal::read(file,operation);
    check(translated.rows.size()==2 && translated.rows.size()==code.rows.size() &&
          translated.rows[0].id==code.rows[0].id && translated.rows[1].id==code.rows[1].id,
          "Translated operation filter differs from code");
    LogFilter alarm;
    alarm.text="设备互锁";
    check(Journal::read(file,alarm).rows.size()==1,"Chinese alarm name not searchable");
    LogFilter system;
    system.kind=LogKind::System;
    system.text="数据库异常";
    check(Journal::read(file,system).rows.size()==1,"Translated emergency code not searchable");
    qInfo("PASS Chinese search: START = 2, translated START = 2, alarm = 1, emergency = 1");
    auto list=Journal::read(file,f);
    check(list.error.isEmpty(),qPrintable(list.error));
    check(list.active==2 && list.rows.size()==3 && !list.rows.last().cleared.isEmpty() &&
          list.rows.last().acknowledged.isEmpty(),"Wrong alarm states");
    f.text="87513";
    f.activeOnly=true;
    auto selection=Journal::read(file,f);
    check(selection.rows.size()==1 && selection.rows.first().code=="PLC_03","Active and PLC filter");
    const auto id=selection.rows.first().id;
    fails([&]{Journal::handle(file,id,true,"跳过确认");},"Bypassed acknowledgment");
    JournalWindow window(file,nullptr);
    present(window);
    auto *table=control<QTableWidget>(window,"journalTable");
    wait([&]{return window.isEnabled() && table->rowCount()==3;},"Alarm window did not load");
    table->setCurrentCell(1,0);
    auto *note=control<QLineEdit>(window,"alarmNote");
    note->setText("已到工位检查气缸反馈");
    control(window,"ackAlarm")->click();
    wait([&]{return window.isEnabled() && control(window,"clearAlarm")->isEnabled();},"Alarm was not acknowledged");
    fails([&]{Journal::handle(file,id,false,{});},"Duplicate acknowledgment");
    fails([&]{Journal::handle(file,id,true,"  ");},"Blank resolution");
    note->setText("检查行程开关后已核对到位反馈");
    control(window,"clearAlarm")->click();
    wait([&]{return window.isEnabled() && !control(window,"clearAlarm")->isEnabled();},"Alarm was not cleared");
    fails([&]{Journal::handle(file,id,true,"重复");},"Duplicate clearance");
    check(Journal::read(file,f).rows.isEmpty(),"Cleared alarm still active");
    check(probeDatabase(file,"SELECT count(*) FROM alarms WHERE acknowledged_at IS NOT NULL "
          "AND raised_at<=acknowledged_at AND acknowledged_at<=cleared_at").toInt()==1,"Missing lifecycle timestamps");
    check(probeDatabase(file,"SELECT count(*) FROM operation_logs WHERE action IN "
          "('ACK_ALARM','CLEAR_ALARM','AUTO_CLEAR')").toInt()==3,"Missing alarm actions");
    check(probeDatabase(file,"SELECT status FROM batches").toString()=="FAILED","Alarm handling changed batch");
    capture(window,"01-alarms");
    auto *tabs=control<QTabBar>(window,"journalTabs");
    tabs->setCurrentIndex(1);
    wait([&]{return window.isEnabled() && table->rowCount()>=7;},"Operations missing");
    capture(window,"02-operations");
    tabs->setCurrentIndex(2);
    wait([&]{return window.isEnabled() && table->rowCount()==2;},"System and fallback not merged");
    capture(window,"03-system");
    if (mysql) {
        f={}; f.text="气缸"; f.from=QDateTime::currentDateTime().addSecs(-180);
        f.through=QDateTime::currentDateTime();
        const auto entries=Journal::read(file,f);
        check(entries.error.isEmpty() && entries.rows.size()==2,"MySQL alarm search");
        check(std::any_of(entries.rows.begin(),entries.rows.end(),[](const auto &row){
            return row.target.contains("已到工位检查气缸反馈") && row.target.contains("检查行程开关");
        }),"MySQL alarm notes");
        return;
    }
    check(probeDatabase(file,"PRAGMA user_version=99",true).toBool(),"Stage damaged DB");
    f={}; f.kind=LogKind::System;
    const auto unavailable=Journal::read(file,f);
    check(!unavailable.error.isEmpty() && unavailable.rows.size()==1 && unavailable.rows.first().code=="DATABASE_ERROR",
          "Cannot read emergency log while DB unavailable");
    check(probeDatabase(file,"PRAGMA user_version=2",true).toBool(),"Restore test version");
}

void migration(const QString &file)
{
    Journal::record(file,"START","测试","SUCCESS");
    check(probeDatabase(file,"DROP TABLE system_logs",true).toBool() &&
          probeDatabase(file,"ALTER TABLE recipes DROP COLUMN managed",true).toBool() &&
          probeDatabase(file,"PRAGMA user_version=1",true).toBool(),"Prepare old database");
    check(history::search(file,{}).total==0 && Journal::read(file,{}).error.isEmpty() &&
          RecipeStore::list(file).isEmpty() && StationDatabase().pending(file).empty() &&
          probeDatabase(file,"PRAGMA user_version").toInt()==1,"Read upgraded old DB");
    Journal::record(file,"START","测试","FAILED",{{"说明","文件无法打开"}},{},"IMAGE_READ");
    check(probeDatabase(file,"PRAGMA user_version").toInt()==2 &&
          probeDatabase(file,"SELECT count(*) FROM pragma_table_info('recipes') WHERE name='managed'").toInt()==1 &&
          probeDatabase(file,"SELECT count(*) FROM operation_logs").toInt()==2 &&
          probeDatabase(file,"SELECT count(*) FROM system_logs").toInt()==1,"V1 upgrade lost data");
}

qint64 recipes(const QString &file,const QString &reference)
{
    Profile initial;
    initial.name="芯片来料检查";
    initial.recipe=vision::makeRecipe(Product::Lqfp48,InspectionMode::Both);
    auto bad=initial;
    bad.recipe.limits.pitch=std::numeric_limits<double>::quiet_NaN();
    fails([&]{RecipeStore::save(file,bad,"非法公差");},"Invalid tolerance saved");
    const auto first=RecipeStore::save(file,initial,"沿用工位基线参数");
    fails([&]{RecipeStore::save(file,initial,"同名测试");},"Duplicate profile created");
    auto edited=RecipeStore::get(file,first);
    edited.recipe.limits.offset=.18;
    const auto second=RecipeStore::save(file,edited,"离线验证引脚偏移单项变化");
    fails([&]{RecipeStore::save(file,edited,"旧版本并发编辑");},"Stale edit");
    const auto a=RecipeStore::get(file,first),b=RecipeStore::get(file,second);
    const auto diff=RecipeStore::compare(a,b);
    check(a.version==1 && !a.current && b.version==2 && b.current &&
          std::count_if(diff.begin(),diff.end(),[](const auto &v){return v.different;})==1,"Comparison");
    auto copy=b;
    copy.id=0; copy.versionId=0; copy.name="芯片复检副本";
    auto clone=RecipeStore::save(file,copy,"复制到复检配方",second);
    check(RecipeStore::get(file,clone).params==b.params && RecipeStore::get(file,clone).version==1,"Copy");
    RecipeStore::restore(file,first,"恢复基线参数");
    auto third=RecipeStore::get(file,first);
    check(third.current && RecipeStore::get(file,second).params==b.params,"Restore altered immutable version");
    third.recipe.limits.span=.16;
    const auto thirdId=RecipeStore::save(file,third,"核对外跨距公差版本");
    check(RecipeStore::get(file,thirdId).version==3,"Reused a historical version");
    RecipeStore::restore(file,first,"测试结束后选回基线");
    RecipeDialog manager(file,Product::Lqfp48,{},first,nullptr);
    present(manager);
    auto *peer=control<QComboBox>(manager,"compareVersion");
    peer->setCurrentIndex(peer->findData(second));
    check(manager.selected()==first && control<QTableWidget>(manager,"profileVersions")->rowCount()==3 &&
          control<QTableWidget>(manager,"profileParameters")->item(6,3)->text()=="有变化","Recipe table");
    capture(manager,"04-versions");
    Profile round;
    round.name="圆件标定测试";
    round.reference=reference;
    auto saved=RecipeStore::get(file,RecipeStore::save(file,round,"完整参考图"));
    check(saved.reference!=reference && QFileInfo(saved.reference).isFile(),"Reference not archived");
    fails([&]{RecipeStore::compare(a,saved);},"Compared unrelated products");
    return second;
}

void reinspection(const QString &file,const QString &root,const QString &samples,qint64 alternate)
{
    const auto input=root+"/images";
    const auto profile=RecipeStore::get(file,alternate);
    qint64 current=0;
    for (const auto &p : RecipeStore::list(file,true))
        if (p.id==profile.id) current=p.versionId;
    check(current>0 && current!=alternate,"Incorrect selected profile");
    for (int i : {4,6}) {
        const auto tray=QString("/tray_%1").arg(i,3,10,QChar('0'));
        check(QDir().mkpath(input+tray),"Stage images");
        for (int j=1;j<=12;++j) {
            const auto image=tray+QString("/slot_%1.png").arg(j,2,10,QChar('0'));
            check(QFile::copy(samples+image,input+image),"Source missing");
        }
    }
    const auto out=root+"/output";
    StationController controller(out,nullptr,file);
    const auto original=RecipeStore::get(file,current);
    QObject::connect(&controller,&StationController::batchStarted,[&] {
        RecipeStore::restore(file,alternate,"验证开批后切换不影响原任务");
    });
    check(controller.start(input,{},original.recipe,0,current),"Pinned start failed");
    wait([&]{return !controller.running();},"Inspection timeout");
    check(controller.complete() && controller.run().ng==2,"Unexpected baseline");
    const auto key=controller.run().runKey;
    const auto before=history::review(file,key);
    for (const auto &tray : before.trays)
        for (const auto &part : tray.parts)
            check(part.source.sha256.size()==64 && part.source.bytes==QFileInfo(part.original).size() &&
                  !part.source.recordedAt.isEmpty(),"Missing or incomplete image stamp");
    check(before.batch.version==1 && before.batch.recipe==original.name && before.batch.counts.ng==2 &&
          before.trays[1].parts[11].findings.size()==1,"In-flight recipe changed");
    check(QDir().mkpath(input+"/tray_007"),"Stage unrelated folder");
    RecheckDialog window(file,out,key,nullptr);
    present(window,1000,615);
    wait([&]{return control(window,"runRecheck")->isEnabled();},"No valid recheck profile");
    auto *versions=control<QComboBox>(window,"recheckVersion");
    versions->setCurrentIndex(versions->findData(alternate));
    capture(window,"05-recheck-setup");
    control(window,"runRecheck")->click();
    wait([&]{return !window.resultKey().isEmpty() || control(window,"runRecheck")->isEnabled();},
         "Recheck timeout");
    if (window.resultKey().isEmpty()) {
        for (auto *l : window.findChildren<QLabel *>()) qWarning().noquote()<<l->text();
        throw std::runtime_error("Recheck failed");
    }
    capture(window,"06-recheck-results");
    check(control<QTableWidget>(window,"recheckComparison")->item(1,4)->text().contains("2 项量测超差"),
          "Missing per-item comparison for unchanged tray");
    const auto result=history::review(file,window.resultKey());
    const auto after=history::review(file,key);
    check(after.recipeSnapshot==before.recipeSnapshot && after.batch.version==1 && after.batch.counts.ng==2 &&
          after.trays[1].parts[11].findings.size()==1 && after.directory==before.directory,"Rewrote original");
    check(result.batch.runType=="RECHECK" && result.sourceKey==key && result.sourceNumber==before.batch.number,
          "Recheck source");
    check(result.batch.version==2 && result.batch.plc.isEmpty() && result.batch.counts.confirmed==0,
          "Recheck version or PLC identity");
    check(result.trays.size()==2 && result.batch.status=="COMPLETED" && result.directory!=before.directory &&
          result.trays[1].parts[11].original==before.trays[1].parts[11].original &&
          result.trays[1].parts[11].marked!=before.trays[1].parts[11].marked,"Recheck files");
    const auto &slot=result.trays[1].parts[11];
    check(slot.findings.isEmpty() && slot.verdict=="NG" && result.trays[1].verdict=="NG" &&
          std::count_if(slot.measurements.begin(),slot.measurements.end(),
                        [](const auto &v){return v.verdict=="NG";})==2,"Per-item change incorrectly passed tray");
    check(probeDatabase(file,"SELECT count(*) FROM placements").toInt()==0 &&
          probeDatabase(file,"SELECT count(*) FROM station_events WHERE event_type='VERDICT_SENT'").toInt()==0,
          "Recheck issued PLC instructions");
    history::ui::HistoryWindow history(file);
    history.enableRecheck();
    present(history);
    history.showRun(window.resultKey());
    auto *source=control(history,"showOriginalBatch");
    wait([&]{return source->isVisible();},"Missing source link");
    control<QTableWidget>(history,"reviewTrays")->setCurrentCell(1,0);
    wait([&]{return control(history,"historyMarked")->isEnabled();},"No marked recheck image");
    capture(history,"07-recheck-details");
    source->click();
    wait([&]{return control<QWidget>(history,"historyReview")->isVisible() && !source->isVisible();},
         "Source link did not restore original");
    check(control<QLabel>(history,"reviewTitle")->text().contains(before.batch.number),"Wrong source opened");

    // 两份同产品配方都有 V1，分别保持独立的历史检索和导出。
    Profile clone;
    for (const auto &p : RecipeStore::list(file,true))
        if (p.name=="芯片复检副本") clone=p;
    check(clone.version==1,"No V1 clone");
    const auto cloneKey=recheck(file,out,key,clone.versionId);
    history::Filter selected;
    selected.product="lqfp48"; selected.version=1;
    check(history::search(file,selected).total==2,"Missing V1 batches");
    selected.recipeId=clone.id;
    const auto one=history::search(file,selected);
    check(one.total==1 && one.rows.first().key==cloneKey &&
          history::exportCsv(file,selected,root+"/clone.csv")==1,"V1 batches mixed");
    history::ui::HistoryWindow list(file);
    present(list);
    auto *recipes=control<QComboBox>(list,"historyRecipe");
    auto *revision=control<QComboBox>(list,"historyVersion");
    wait([&]{return recipes->isEnabled() && recipes->findData(clone.id)>0;},"No recipe selector");
    check(!revision->isEnabled(),"Unscoped version selection");
    recipes->setCurrentIndex(recipes->findData(clone.id));
    check(revision->isEnabled() && revision->count()==2,"Version list crossed recipes");
    revision->setCurrentIndex(1);
    control(list,"searchHistory")->click();
    auto *rows=control<QTableWidget>(list,"historyBatches");
    wait([&]{return rows->isEnabled() && rows->rowCount()==1;},"Recipe UI did not reduce rows");
    check(rows->item(0,0)->data(Qt::UserRole)==cloneKey && rows->item(0,3)->text().contains(clone.name),
          "Wrong V1 recipe in history");
    capture(list,"08-recipe-filter");
    qInfo("PASS V1 across two recipes: 2 batches, selected recipe: 1, CSV: 1");

    // 模拟复检进程释放连接而未收尾，扫描不能接管活跃复检。
    {
        StationDatabase inFlight;
        BatchStart setup{file,"unfinished-recheck",out+"/unfinished",{},original.name,original.recipe,
                         2,0,current,key};
        inFlight.begin(setup);
        check(StationDatabase::recoverOffline(file)==0,"Live recheck interrupted");
    }
    check(StationDatabase::recoverOffline(file)==1 && StationDatabase::recoverOffline(file)==0 &&
          history::review(file,"unfinished-recheck").batch.status=="INTERRUPTED","Abandoned recheck not closed");
    qInfo("PASS active and abandoned recheck ownership");

    const auto count=probeDatabase(file,"SELECT count(*) FROM batches").toInt();
    const auto path=input+"/tray_006/slot_12.png";
    QFile changed(path);
    check(changed.open(QIODevice::ReadWrite) && changed.seek(changed.size()-1),"Cannot stage same-size change");
    const auto last=changed.read(1);
    check(last.size()==1 && changed.seek(changed.size()-1) &&
          changed.write(QByteArray(1,char(last[0]^1)))==1,"Cannot modify byte");
    changed.close();
    fails([&]{recheck(file,out,key,alternate);},"Same-size content change accepted");
    check(QFile::remove(path) && QFile::copy(input+"/tray_006/slot_01.png",path),"Stage replacement");
    fails([&]{recheck(file,out,key,alternate);},"Different content at original path accepted");
    check(probeDatabase(file,"SELECT count(*) FROM alarms WHERE code='SOURCE_CHANGED'").toInt()==1,
          "Changed original did not raise an alarm");
    control<QTableWidget>(history,"reviewTrays")->setCurrentCell(1,0);
    control(history,"reviewPart12")->click();
    wait([&]{return control<QLabel>(history,"imageNote")->text().contains("原图内容已改变");},"No substitution warning");
    check(!control(history,"historyOriginal")->isEnabled() && control(history,"historyMarked")->isEnabled(),
          "Replacement displayed or historical overlay hidden");
    capture(history,"09-replaced-source");
    check(QFile::remove(path),"Stage lost image");
    fails([&]{recheck(file,out,key,alternate);},"Missing original accepted");
    check(probeDatabase(file,"SELECT count(*) FROM batches").toInt()==count,"Missing image created batch");
    qInfo("PASS 24 image fingerprints, same-size change, replacement and missing input blocked, no new batch");
    if (connection::isMySql(file)) {
        history::Filter f;
        f.from=before.batch.started.addSecs(-1);
        f.through=QDateTime::currentDateTime();
        f.product="lqfp48"; f.verdict="NG"; f.runType="RECHECK"; f.recipeId=original.id;
        const auto page=history::search(file,f);
        check(page.total==1 && page.counts.ng==2 && page.rows.first().key==result.batch.key,"MySQL batch filter");
        check(history::exportCsv(file,f,root+"/history.csv")==1,"MySQL CSV export");
    } else {
        check(probeDatabase(file,"PRAGMA integrity_check").toString()=="ok" &&
              probeDatabase(file,"SELECT NOT EXISTS(SELECT 1 FROM pragma_foreign_key_check)").toBool(),"Integrity check");
    }
    check(QFile::copy(samples+"/tray_006/slot_12.png",path),"Restore original");
    bool replaced=false;
    const auto concurrent=recheck(file,out,key,alternate,[&](int sequence,int) {
        if (sequence==1) replaced=QFile::remove(path) && QFile::copy(input+"/tray_006/slot_01.png",path);
    });
    const auto aborted=history::review(file,concurrent);
    check(replaced && aborted.batch.status=="FAILED" && aborted.trays.at(1).verdict=="ERROR" &&
          aborted.trays.at(1).error.contains("原图内容已改变"),"Changed file used after preflight");
    qInfo("PASS image changed after preflight: second tray ERROR and batch FAILED");
}
} // namespace

int main(int argc,char **argv)
{
    QApplication app(argc,argv);
    try {
        check(argc>=3,"Missing sample paths");
        if (argc>=4 && app.arguments().at(3)!="--mysql") output=app.arguments().at(3);
        QTemporaryDir directory;
        check(directory.isValid(),"Temporary folder");
        const bool mysql=app.arguments().contains("--mysql");
        const auto db=mysql ? qEnvironmentVariable("VISION_MYSQL_TEST_CONFIG") : directory.filePath("profiles.db");
        if (mysql) {
            check(connection::isMySql(db) && QSettings(db,QSettings::IniFormat).value("mysql/database")
                  .toString().startsWith("visionstation_test_"),"Use a separate MySQL test schema");
            check(history::search(db,{}).total==0 && RecipeStore::list(db).isEmpty(),"Use a new test schema");
        } else {
            migration(directory.filePath("migration.db"));
        }
        logs(mysql ? db : directory.filePath("alarms.db"));
        auto alternate=recipes(db,app.arguments().at(2));
        reinspection(db,directory.path(),app.arguments().at(1),alternate);
        check(QSqlDatabase::connectionNames().isEmpty(),"Leaked management connections");
        qInfo("PASS %s alarm lifecycle, logging, recipe versions, recheck and source navigation",
              mysql ? "MySQL" : "SQLite / migration");
        return 0;
    } catch (const std::exception &e) {
        qCritical("Management test failed: %s",e.what());
        return 1;
    }
}

#include "database/HistoryRepository.h"
#include "database/Connection.h"
#include "database/StationDatabase.h"
#include "ui/history/HistoryWindow.h"
#include "ui/ImageViewer.h"
#include "SqlProbe.h"
#include <QtWidgets>
#include <stdexcept>

namespace {
using history::ui::HistoryWindow;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

template<class Fn>
void mustFail(Fn work, const char *message)
{
    try { work(); } catch (const std::exception &) { return; }
    throw std::runtime_error(message);
}

template<class Fn>
void waitFor(Fn fn, const char *message)
{
    QElapsedTimer t;
    t.start();
    do {
        QApplication::processEvents(QEventLoop::AllEvents, 25);
        if (fn()) return;
        QThread::msleep(5);
    } while (t.elapsed() < 12000);
    throw std::runtime_error(message);
}

QByteArray contents(const QString &file)
{
    QFile input(file);
    check(input.open(QIODevice::ReadOnly), "Cannot read file");
    return input.readAll();
}

void seed(const QString &file, const QString &root)
{
    station::BatchStart s;
    s.file = file;
    s.runKey = "target";
    s.directory = root + "/same_number";
    s.station = "demo";
    s.recipe.product = vision::Product::Pico;
    s.count = 2;
    s.plcBatch = 4294967210u;
    {
        station::StationDatabase writer;
        writer.begin(s);
        const auto live = history::review(file, s.runKey);
        check(live.batch.status == "RUNNING" && live.trays.isEmpty(), "Empty active run not readable");
        writer.ready(1, root + "/first", 1, 6, 0);
        check(history::review(file, s.runKey).trays.first().verdict == "PENDING", "Pending tray hidden");
    }
    QImage sample(640,480,QImage::Format_RGB32);
    sample.fill(Qt::blue);
    check(sample.save(root + "/原图.png"), "Cannot create image");
    sample.fill(Qt::green);
    check(sample.save(root + "/marked.png"), "Cannot create overlay");
    auto sql = [&](const QString &q) { check(probeDatabase(file,q,true).toBool(), "Test setup SQL failed"); };
    sql("UPDATE batches SET status='COMPLETED', created_at='2026-05-04T15:59:59.999Z' WHERE id=1");
    sql("UPDATE trays SET verdict='OK' WHERE id=1");
    sql("INSERT INTO trays(id,batch_id,sequence,carrier,verdict) VALUES(2,1,2,'D','NG')");
    sql("INSERT INTO slots(id,tray_id,slot_no,verdict,summary,source_path,marked_path) VALUES"
        "(1,1,1,'OK','','原图.png',NULL),(2,1,2,'OK','','原图.png',NULL),"
        "(3,2,1,'OK','','lost.png',NULL),(4,2,2,'NG','按键漏装','原图.png','marked.png')");
    sql("INSERT INTO measurements(slot_id,ordinal,item,nominal_mm,lower_mm,upper_mm,value_mm,verdict)"
        " VALUES(4,1,'尺寸',5,4,6,5.0001,'OK'),(4,2,'缺测',10,9,11,NULL,'NA')");
    sql("INSERT INTO defects(slot_id,ordinal,code,description,pin,x_px,y_px)"
        " VALUES(4,1,'BUTTON_MISSING','按键漏装',NULL,210,215),(4,2,'USB_SHIFT','偏位',5,340.5,155.5)");
    sql("INSERT INTO placements VALUES(2,'NG',3,'2026-05-04T16:00:00Z','test')");
    sql("INSERT INTO recipe_versions(id,recipe_id,version_no,params_json) VALUES(2,1,2,'{}')");
    sql("INSERT INTO batches(id,run_key,batch_no,station,run_type,recipe_version_id,mode,recipe_snapshot,"
        "planned_count,status,created_at,error) VALUES"
        "(2,'second','same_number','other','OFFLINE',2,'both','{}',2,'FAILED','2026-05-05T00:00:00+08:00','缺图')");
    sql("INSERT INTO trays(id,batch_id,sequence,verdict,error) VALUES (3,2,1,'ERROR','原图不存在'),(4,2,2,'SKIPPED',NULL)");
    sql("INSERT INTO slots(tray_id,slot_no,verdict,error) VALUES(3,1,'ERROR','缺少槽位原图')");
    sql("WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<26) "
        "INSERT INTO batches(run_key,batch_no,station,run_type,recipe_version_id,mode,recipe_snapshot,"
        "planned_count,status,created_at) SELECT 'more'||i,'=A1,\"B\"','demo','OFFLINE',2,'defect','{}',"
        "1,CASE WHEN i=1 THEN 'INTERRUPTED' ELSE 'STOPPED' END,'2026-04-01T10:00:00Z' FROM n");
}

void verifyData(const QString &file, const QString &dir)
{
    using namespace history;
    const auto list = search(file, {});
    const auto tail = search(file, {}, 1);
    check(list.total == 28 && list.pages() == 2 && list.rows.size() == 25 && tail.rows.size() == 3 &&
          tail.rows.last().id == 3 && list.rows[0].key == "second" && list.rows[1].key == "target",
          "Page order or duplicate number selection");
    check(list.counts.ok == 1 && list.counts.ng == 1 && list.counts.errors == 1 &&
          list.counts.skipped == 1 && list.counts.confirmed == 1, "Double counted a tray");
    Filter f;
    f.number = "same_";
    check(search(file,f).total == 2, "Batch substring");
    f.number = "_%' OR 1=1--";
    check(search(file,f).total == 0, "SQL syntax or wildcards in user input");
    f.number = "4294967210";
    f.product = "pico";
    f.version = 1;
    f.status = "COMPLETED";
    f.runType = "ONLINE";
    f.verdict = "NG";
    f.defect = "USB_SHIFT";
    f.from = f.through = QDateTime::fromString("2026-05-04T23:59:59+08:00", Qt::ISODate).toLocalTime();
    auto hit = search(file,f);
    check(hit.total == 1 && hit.rows.first().key == "target" && hit.counts.processed() == 2, "Combined filters");
    f.verdict = "OK";
    check(search(file,f).total == 0,"Cross-tray matches must not pass");
    f = {};
    f.from = f.through = QDateTime::fromString("2026-05-04T16:00:00Z", Qt::ISODate).toLocalTime();
    check(search(file,f).total == 1 && search(file,f).rows.first().key == "second","Date boundary");
    f.from = f.from.addSecs(1);
    mustFail([&] { search(file,f); }, "Reversed time accepted");
    f = {};
    f.status = "INTERRUPTED";
    check(search(file,f).total == 1,"Interrupted state not searchable");
    f.status = "STOPPED";
    check(search(file,f).total == 25,"Stopped state missing");
    f = {};
    f.version = 2;
    check(search(file,f).total == 27,"Recipe version filter");
    f.verdict = "ERROR";
    check(search(file,f).total == 1 && search(file,f).rows[0].status == "FAILED", "ERROR or FAILED");
    auto detail = review(file, "target");
    const auto &t = detail.trays[1];
    const auto &part = t.parts[1];
    check(t.carrier == "D" && t.placement == "NG 台 03" && detail.trays[0].placement == "未确认",
          "Guessed placement from verdict");
    check(part.findings.size() == 2 && part.findings[1].pin == 5 && part.findings[1].pixel == QPointF(340.5,155.5)
          && part.measurements.size() == 2 && part.measurements[0].value == 5.0001 && !part.measurements[1].value
          && part.measurements[1].verdict == "NA" && part.original == dir + "/原图.png", "Lost record or path");
    mustFail([&] { review(file, "missing"); }, "Unknown batch guessed");
    const auto path = dir + "/导出.csv";
    check(exportCsv(file, {}, path) == 28, "CSV partial page");
    const auto csv = contents(path);
    check(csv.startsWith("\xef\xbb\xbf") && csv.count("\r\n") == 29 && csv.contains("\"'=A1,\"\"B\"\"\"")
          && csv.contains("\"4294967210\""), "CSV quoting, BOM or formula escaping");
    mustFail([&] { exportCsv(file,{},path); }, "Overwrote existing report");
    mustFail([&] { exportCsv(file,{},file); }, "Export overwrote SQLite");
    check(exportCsv(file,f,dir + "/filtered.csv") == 1, "Filtered export");
}

template<class T = QPushButton>
T *control(QWidget &window, const char *name)
{
    auto *w = window.findChild<T *>(name);
    check(w, name);
    return w;
}

void choose(QWidget &w, const char *name, const QString &value)
{
    auto *box = control<QComboBox>(w,name);
    int index = box->findData(value);
    check(index >= 0, "Missing filter option");
    box->setCurrentIndex(index);
}

void waitList(QWidget &w, int rows)
{
    auto *list = control<QTableWidget>(w, "historyBatches");
    waitFor([&] { return list->isEnabled() && list->rowCount() == rows; }, "List did not load");
}

void inspect(HistoryWindow &w, int expectedTray, int expectedSlot)
{
    auto *viewer = control<ImageViewer>(w,"historyViewer");
    auto *trays = control<QTableWidget>(w, "reviewTrays");
    waitFor([&] { return trays->isVisible() && !viewer->image().isNull(); }, "No image on selected tray");
    check(trays->currentRow() == expectedTray - 1 && control<QLabel>(w,"reviewSlot")->text()
          .contains(QString("槽 %1").arg(expectedSlot, 2, 10, QChar('0'))), "Did not select corresponding defect");
}

void verifyWindow(const QString &file)
{
    HistoryWindow w(file);
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.resize(1020,650);
    w.show();
    waitList(w, 25);
    control(w,"nextPage")->click();
    waitList(w, 3);
    control(w,"prevPage")->click();
    waitList(w, 25);
    choose(w, "historyDefect", "USB_SHIFT");
    check(!control(w,"historyCsv")->isEnabled(), "Stale export still enabled");
    control(w,"searchHistory")->click();
    waitList(w, 1);
    auto *list = control<QTableWidget>(w,"historyBatches");
    check(list->item(0,0)->data(Qt::UserRole) == "target","Wrong run");
    list->cellDoubleClicked(0,0);
    inspect(w,2,2);
    auto *viewer = control<ImageViewer>(w,"historyViewer");
    auto *first = control(w, "reviewPart01");
    auto *second = control(w, "reviewPart02");
    check(viewer->target() == QPointF(340.5,155.5) && viewer->image().pixelColor(0,0) == Qt::green,
          "Marked image or target wrong");
    control(w,"locate")->click();
    const auto scale = control<ImageCanvas>(w,"canvas")->scale();
    control(w,"historyOriginal")->click();
    check(viewer->image().pixelColor(0,0) == Qt::blue && scale > 1 &&
          control<ImageCanvas>(w,"canvas")->scale() == scale, "Raw image or zoom lost");
    control<QComboBox>(w,"historyFindings")->setCurrentIndex(0);
    check(viewer->target() == QPointF(210,215), "Multiple defect targets");
    auto *measures = control<QTableWidget>(w,"historyMeasurements");
    check(measures->rowCount() == 2 && measures->item(1,4)->text() == "—" &&
          measures->item(1,5)->text() == "NA", "NA turned into a measurement");
    first->click();
    second->click();
    first->click();
    waitFor([&]{ return control<QLabel>(w,"imageNote")->text().contains("不存在"); }, "Missing file not reported");
    check(viewer->image().isNull() && !viewer->target() && measures->rowCount()==0, "Stale pixels after slot switch");
    second->click();
    waitFor([&] { return viewer->target() == QPointF(340.5,155.5); }, "Defect did not return after empty slot");
    control(w,"backToBatches")->click();
    waitList(w,1);
    check(list->currentRow()==0 && control<QComboBox>(w,"historyDefect")->currentData()=="USB_SHIFT",
          "Filter or selection lost on return");
    control(w,"resetHistory")->click();
    waitList(w,25);
    control(w,"openReview")->click();
    auto *trays = control<QTableWidget>(w,"reviewTrays");
    waitFor([&]{ return trays->isVisible(); },"Second batch not shown");
    check(control<QLabel>(w,"slotSummary")->text().contains("缺少槽位原图") && viewer->image().isNull(),
          "Error slot lost");
    trays->setCurrentCell(1,0);
    check(control<QLabel>(w,"slotSummary")->text().contains("跳过") && viewer->image().isNull(),
          "Skipped tray has stale evidence");
    control(w,"backToBatches")->click();
    w.openFile(file + ".missing");
    waitList(w,0);
    check(!QFile::exists(file + ".missing") && !control(w,"openReview")->isEnabled(), "Created missing file");
    control(w,"localHistory")->click();
    waitList(w,25);
    check(w.size()==QSize(1020,650), "Small screen size exceeded");
}

void audit(const QString &file, const QString &output)
{
    const auto before = contents(file);
    const auto page = history::search(file,{});
    check(page.total > 0 && page.pages()==1, "Expected small verification database");
    int parts=0, images=0, overlays=0, measures=0, na=0, findings=0;
    for (const auto &b : page.rows) {
        const auto r = history::review(file,b.key);
        for (const auto &t : r.trays) {
            for (const auto &p : t.parts) {
                ++parts;
                if (!p.original.isEmpty()) {
                    check(QImageReader(p.original).canRead(), qPrintable("Unreadable original " + p.original));
                    ++images;
                }
                if (!p.marked.isEmpty()) {
                    check(QImageReader(p.marked).canRead(), qPrintable("Unreadable overlay " + p.marked));
                    ++overlays;
                }
                findings += p.findings.size();
                for (const auto &m : p.measurements) { ++measures; if (!m.value) ++na; }
            }
        }
    }
    qInfo().noquote() << QFileInfo(file).fileName() << page.rows.first().number << "batches" << page.total
        << "processed" << page.counts.processed() << "confirmed" << page.counts.confirmed
        << "parts" << parts << "raw" << images << "marked" << overlays << "measurements" << measures
        << "NA" << na << "findings" << findings;
    HistoryWindow w(file+".unused");
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.resize(1350,800);
    w.show();
    w.openFile(file);
    waitList(w,page.total);
    auto save = [&](const QString &name) {
        QApplication::processEvents();
        check(w.grab().save(output + "/" + name + ".png"), "Screenshot failed");
    };
    if (page.total > 1) {
        check(page.total==6 && page.counts.ok==5 && page.counts.ng==22 && page.counts.errors==1
              && page.counts.skipped==2 && page.counts.confirmed==24 && parts==232 && measures==703
              && na==2 && findings==19,"Archive mismatch");
        save("01-batches");
        QTemporaryDir tmp;
        check(history::exportCsv(file,{},tmp.filePath("history.csv")) == 6, "Archive CSV");
        if (!QFile::exists(output + "/history.csv"))
            check(QFile::copy(tmp.filePath("history.csv"),output+"/history.csv"), "Copy CSV failed");
    }
    if (page.defects.contains("ORIENTATION") && page.products.contains("lqfp48")) {
        choose(w,"historyProduct","lqfp48");
        choose(w,"historyVerdict","NG");
        choose(w,"historyDefect","ORIENTATION");
        control(w,"searchHistory")->click();
        waitList(w,1);
        if (page.total > 1) save("02-filter");
        control(w,"openReview")->click();
        inspect(w,4,6);
        auto *viewer = control<ImageViewer>(w,"historyViewer");
        auto *trays = control<QTableWidget>(w,"reviewTrays");
        check(viewer->target() && trays->item(3,1)->text()=="D" && trays->item(3,3)->text()=="NG 台 03"
              && control<QTableWidget>(w,"historyMeasurements")->rowCount()==4, "D06 trace mismatch");
        if (page.total == 1) {
            save("03-review");
            control(w,"historyOriginal")->click();
            save("04-original");
            control(w,"locate")->click();
            check(!control<ImageCanvas>(w,"canvas")->fitted(), "No zoom");
            save("05-focus");
            w.resize(1020,650);
            trays->setCurrentCell(5,0);
            inspect(w,6,12);
            check(control<QComboBox>(w,"historyFindings")->currentData()=="BENT_PIN" && viewer->target(),
                  "New tray still shows empty finding or old selection");
            save("06-small");
        }
    } else if (page.counts.errors > 0) {
        control(w,"openReview")->click();
        waitFor([&]{return control<QWidget>(w,"historyReview")->isVisible();}, "Error review");
        check(control<QLabel>(w,"reviewSlot")->text().endsWith("16") &&
              control<ImageViewer>(w,"historyViewer")->image().isNull(), "Real missing slot not identified");
        save("07-missing");
    } else {
        control(w,"openReview")->click();
        auto *viewer = control<ImageViewer>(w,"historyViewer");
        waitFor([&]{ return !viewer->image().isNull(); }, "Real batch image missing");
        const auto product = page.rows[0].product;
        if (product=="round") {
            check(!viewer->target(), "Inferred pixel location for round tray");
            save("08-round");
        }
        if (product=="soic16") {
            control<QTabWidget>(w,"reviewTabs")->setCurrentIndex(2);
            check(control<QPlainTextEdit>(w,"historyEvents")->toPlainText().contains("申请恢复"),
                  "Resume event not visible");
            save("09-events");
            control<QTabWidget>(w,"reviewTabs")->setCurrentIndex(1);
            save("10-recipe");
        }
    }
    check(contents(file)==before, "Read-only review mutated real database");
}

// 大库基准只在专用 MySQL 测试端口运行。建样例和计时分开，方便重启数据库后复测。
void seedScale(const QString &file)
{
    QString name;
    {
        QSqlDatabase db;
        station::connection::openMySql(db,file,false);
        name=db.connectionName();
        QSqlQuery q(db);
        auto run=[&](const QString &sql) {
            if (!q.exec(sql)) throw std::runtime_error(q.lastError().text().toStdString());
        };
        run("SELECT (SELECT COUNT(*) FROM batches)+(SELECT COUNT(*) FROM recipes)");
        check(q.next() && !q.value(0).toLongLong(),"Scale fixture requires an empty test schema");
        q.finish();
        check(db.transaction(),"Cannot begin scale fixture");
        run("INSERT INTO recipes(id,product,name) VALUES(1,'pico','scale')");
        run("INSERT INTO recipe_versions(id,recipe_id,version_no,params_json) VALUES(1,1,1,'{}')");
        run("UPDATE recipes SET current_version=1 WHERE id=1");
        check(db.commit(),"Scale profile commit failed");
        // 分批提交，避免一次性写 25 万行超过工位连接的读超时。
        for (int base=0; base<250000; base+=5000) {
            check(db.transaction(),"Cannot begin scale chunk");
            run(QString("INSERT INTO batches(id,run_key,batch_no,station,run_type,recipe_version_id,mode,recipe_snapshot,"
                        "planned_count,status,created_at) "
                        "WITH RECURSIVE n(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM n WHERE i<99), "
                        "numbers AS (SELECT %1+a.i*50+b.i+1 AS num FROM n a CROSS JOIN n b WHERE b.i<50) "
                        "SELECT num,CONCAT('test',num),CONCAT('BATCH',num),'qa','OFFLINE',1,'both','{}',1,'COMPLETED',"
                        "DATE_FORMAT(TIMESTAMPADD(SECOND,num-1,'2026-01-01 00:00:00'),'%Y-%m-%dT%H:%i:%s.000Z') "
                        "FROM numbers ORDER BY num").arg(base));
            run(QString("INSERT INTO trays(batch_id,sequence,verdict) SELECT id,1,'OK' FROM batches "
                        "WHERE id>%1 AND id<=%2 ORDER BY id").arg(base).arg(base+5000));
            check(db.commit(),"Scale chunk commit failed");
            if ((base+5000)%50000==0) qInfo()<<"Seeded batches"<<base+5000;
        }
    }
    QSqlDatabase::removeDatabase(name);
}

void benchmark(QApplication &app,const QString &file)
{
    QElapsedTimer timer;
    timer.start();
    const auto page=history::search(file,{});
    const auto first=timer.restart();
    const auto batch=history::review(file,"test500");
    const auto review=timer.restart();
    const auto pending=station::StationDatabase().pending(file);
    const auto recovery=timer.restart();
    history::Filter filter;
    filter.number="BATCH234567";
    const auto found=history::search(file,filter);
    const auto search=timer.restart();
    check(page.total>=250000 && page.rows.size()==25 && page.counts.ok>=250000 &&
          batch.trays.size()==1 && pending.empty() && found.total==1 &&
          found.rows.first().key=="test234567","Scale query returned invalid data");
    qInfo()<<"PASS batches"<<page.total<<"first_ms"<<first<<"review_ms"<<review
           <<"pending_ms"<<recovery<<"filter_ms"<<search;
    app.setQuitOnLastWindowClosed(false);
    for (int delay : {200,10}) {
        auto *window=new HistoryWindow(file);
        window->setAttribute(Qt::WA_DontShowOnScreen);
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->resize(1020,650);
        window->show();
        QEventLoop loop;
        QTimer heartbeat;
        qint64 last=0, gap=0, close=-1, destroyed=-1;
        timer.restart();
        QObject::connect(&heartbeat,&QTimer::timeout,&loop,[&] {
            const auto now=timer.elapsed();
            gap=std::max(gap,now-last);
            last=now;
        });
        heartbeat.start(25);
        QTimer::singleShot(delay,window,[&]{close=timer.elapsed();window->close();});
        QObject::connect(window,&QObject::destroyed,&loop,[&] {
            destroyed=timer.elapsed();
            QTimer::singleShot(110,&loop,&QEventLoop::quit);
        });
        QTimer::singleShot(60000,&loop,&QEventLoop::quit);
        loop.exec();
        check(close>=0 && destroyed>=close && gap>0,"History window failed to close");
        qInfo()<<"close_ms"<<close<<"destroyed_ms"<<destroyed<<"max_heartbeat_gap_ms"<<gap;
    }
}

} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 3 && QByteArray(argv[1]) == "--workspace") {
            QCoreApplication app(argc, argv);
            const QDir root(app.arguments().at(2));
            using station::connection::relocatedPath;
            auto checkMove = [&](const QString &oldName, const QString &newName) {
                const auto original = root.filePath(oldName);
                const auto current = root.filePath(newName);
                check(QFileInfo::exists(current), "Missing migrated file");
                check(relocatedPath(original) == (QFileInfo::exists(original) ? original : current),
                      "Old workspace path did not resolve");
                check(relocatedPath(current) == current, "Current path changed");
            };
            checkMove("VisionStation/tests/samples/tray_missing_parts/tray_001.png",
                      "apps/VisionStation/tests/samples/tray_missing_parts/tray_001.png");
            checkMove("FirstCamera/worlds/soic16_line.wbt", "simulation/ProductionLine/worlds/soic16_line.wbt");
            checkMove("00-项目规划与调研/00-选题与验收总览.md", "docs/项目规划与调研/00-选题与验收总览.md");
            const auto external = root.absoluteFilePath("../FirstCamera/worlds/soic16_line.wbt");
            const auto missing = root.filePath("FirstCamera/missing.png");
            check(relocatedPath(external) == external && relocatedPath(missing) == missing,
                  "An unrelated or missing path was replaced");
            return 0;
        }
        QApplication app(argc,argv);
        if (app.arguments().contains("--benchmark")) {
            const auto file=isolatedMySqlConfig();
            if (app.arguments().contains("--seed")) seedScale(file);
            benchmark(app,file);
            return 0;
        }
        if (argc==4 && app.arguments().at(1)=="--audit") {
            audit(app.arguments().at(2),app.arguments().at(3));
            return 0;
        }
        QTemporaryDir dir;
        check(dir.isValid(), "Cannot create temporary directory");
        const auto file = dir.filePath("工位 '1'.db");
        const auto other = dir.filePath("foreign.db");
        mustFail([&]{history::search(file,{});},"Created absent database");
        check(!QFile::exists(file), "Read created missing DB");
        check(probeDatabase(other,"PRAGMA user_version=99",true).toBool(), "Other DB fixture");
        mustFail([&]{history::search(other,{});}, "Unexpected schema accepted");
        seed(file,dir.path());
        const auto before = contents(file);
        verifyData(file,dir.path());
        verifyWindow(file);
        check(before==contents(file) && QSqlDatabase::connectionNames().isEmpty(), "Mutated DB or leaked connections");
        return 0;
    } catch (const std::exception &e) {
        qCritical("History verification failed: %s",e.what());
        return 1;
    }
}

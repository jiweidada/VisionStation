#include "StationDatabase.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

namespace station {
QString StationDatabase::finishAndExport(const QString &status, const QString &error,
                                         const vision::BatchReport &report, int stored)
{
    require(int(report.tasks.size())==planned_ && int(report.ok+report.ng+report.failed)==completed_,
            "报告盘数与已提交的检测记录不一致。");
    // 批次状态、跳过记录、检测结果和回执全部提交后才能生成对外可见的文件。
    closeBatch(status,error,"PENDING",stored);
    const QDir dir(QString::fromStdWString(report.directory.wstring()));
    auto rows=query("SELECT t.sequence,t.verdict,t.carrier,p.destination,p.ng_slot FROM trays t "
                    "LEFT JOIN placements p ON p.tray_id=t.id WHERE t.batch_id=? ORDER BY t.sequence",{batch_});
    std::vector<vision::TrayPlacement> placements;
    int count=0;
    while (rows.next()) {
        const int sequence=rows.value(0).toInt();
        require(sequence==++count && sequence<=planned_ &&
                rows.value(1).toString()==vision::verdictName(report.tasks[sequence-1].verdict),
                "报告与已提交的盘序或判定不一致。");
        if (rows.isNull(3)) continue;
        const auto carrier=rows.value(2).toString();
        require(carrier.size()==1,"回执缺少实物盘号。");
        placements.push_back({plcBatch_,sequence,carrier.front().unicode()-'A'+1,rows.value(4).toInt()});
    }
    require(count==planned_ && int(placements.size())==confirmed_,"已保存的盘数或回执数不一致。");
    rows.finish();

    QTemporaryDir stage(dir.filePath(".report-XXXXXX"));
    QStringList published;
    auto withdraw = [&] {
        for (auto it=published.crbegin();it!=published.crend();++it)
            if (!QFile::remove(*it)) qWarning().noquote()<<"无法撤回报告文件" << *it;
    };
    try {
        require(stage.isValid(),"无法创建报告临时目录。");
        vision::writeReport(report,stage.path().toStdWString());
        if (!placements.empty()) vision::writePlacements(stage.path().toStdWString(),placements);
        auto files=QDir(stage.path()).entryList({"*.csv"},QDir::Files);
        files.removeAll("results.csv");
        files << "results.csv"; // 主表最后发布，冲突时不覆盖已有文件。
        for (const auto &name : files)
            require(!QFile::exists(dir.filePath(name)),"报告目标已存在 "+name);
        for (const auto &name : files) {
            auto path=dir.filePath(name);
            require(QFile::rename(stage.filePath(name),path),"无法发布报告 "+name);
            published << path;
        }
    } catch (const std::exception &e) {
        withdraw();
        const QString reason=QString::fromUtf8(e.what());
        transaction([&] {
            query("UPDATE batches SET status='FAILED',export_status='FAILED',error=? WHERE id=?",
                  {error.isEmpty() ? reason : error+" · "+reason,batch_});
            systemError("REPORT_FAILED",reason);
            operation("REPORT_FAILED",QString::number(batch_),"FAILED",{{"说明",reason}},true);
        });
        return reason;
    }
    try {
        query("UPDATE batches SET export_status='SAVED' WHERE id=?",{batch_});
    } catch (...) {
        withdraw();
        throw;
    }
    return {};
}
} // namespace station

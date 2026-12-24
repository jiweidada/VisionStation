#include "Connection.h"
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include <QSettings>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QThread>
#include <QUuid>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <wincrypt.h>
#endif

namespace station::connection {
namespace {
[[noreturn]] void fail(const QString &message)
{
    throw std::runtime_error(message.toStdString());
}

QString password(const QSettings &config)
{
    const auto value = config.value("mysql/secret").toByteArray();
#ifdef Q_OS_WIN
    if (!value.isEmpty()) {
        // 对应安装脚本中的 ConvertFrom-SecureString。只有配置所属的 Windows 用户可以解密。
        auto bytes = QByteArray::fromHex(value);
        DATA_BLOB input{DWORD(bytes.size()), reinterpret_cast<BYTE *>(bytes.data())};
        DATA_BLOB plain{};
        if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain))
            fail("无法解密 MySQL 连接凭据，请使用配置所属的 Windows 账号。");
        const auto result = QString::fromUtf16(reinterpret_cast<const char16_t *>(plain.pbData),plain.cbData/2);
        SecureZeroMemory(plain.pbData,plain.cbData);
        LocalFree(plain.pbData);
        return result;
    }
#endif
    const auto fromEnv = qEnvironmentVariable("VISION_MYSQL_PASSWORD");
    if (fromEnv.isEmpty()) fail("没有配置 MySQL 连接凭据。");
    return fromEnv;
}
} // namespace

// 只兼容本工作区迁移前的记录。保留仍然可用的原路径，不改库、不搜索同名文件。
QString relocatedPath(const QString &absolutePath)
{
    if (!QDir::isAbsolutePath(absolutePath)) return absolutePath;
    static const QDir root(QString::fromUtf8(AUTOMATIONLAB_ROOT));
    const auto relative = root.relativeFilePath(QDir::fromNativeSeparators(absolutePath));
    const auto slash = relative.indexOf('/');
    if (slash < 0) return absolutePath;
    const auto project = relative.left(slash);
    QString destination;
    if (project == "FirstCamera") destination = "simulation/ProductionLine";
    else if (project == "VisionStation") destination = "apps/VisionStation";
    else if (project == "00-项目规划与调研") destination = "docs/项目规划与调研";
    else return absolutePath;
    if (QFileInfo::exists(absolutePath)) return absolutePath;
    const auto moved = root.filePath(destination + relative.mid(slash));
    return QFileInfo::exists(moved) ? moved : absolutePath;
}

QString production()
{
    const auto file = qEnvironmentVariable("VISION_MYSQL_CONFIG",
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/data/station.mysql.ini");
    if (!isMySql(file)) fail("MySQL 配置文件名应以 .mysql.ini 结尾。");
    return file;
}

bool isMySql(const QString &file)
{
    return file.endsWith(".mysql.ini",Qt::CaseInsensitive);
}

void appendTimeRange(QString &sql, QVariantList &values, const QString &field, bool mysql,
                     const QDateTime &from, const QDateTime &through)
{
    // 过滤器按秒选择。MySQL 统一保存含毫秒的 UTC 时间，直接比较才能使用时间索引。
    auto bound = [&](const QDateTime &time, bool end) {
        if (!time.isValid()) return;
        const auto utc = QDateTime::fromSecsSinceEpoch(time.toSecsSinceEpoch() + (end ? 1 : 0),Qt::UTC);
        const QString op = end ? "<" : ">=";
        sql += mysql ? " AND "+field+op+"?" : " AND julianday("+field+")"+op+"julianday(?)";
        values << utc.toString(Qt::ISODateWithMs);
    };
    bound(from,false);
    bound(through,true);
}

QString label(const QString &file)
{
    if (!isMySql(file)) return "SQLite  " + QDir::toNativeSeparators(file);
    const QSettings settings(file,QSettings::IniFormat);
    return QString("MySQL  %1:%2 / %3").arg(settings.value("mysql/host","127.0.0.1").toString(),
        settings.value("mysql/port",3306).toString(),settings.value("mysql/database").toString());
}

void openMySql(QSqlDatabase &db, const QString &file, bool readOnly)
{
    if (!QFileInfo(file).isFile())
        fail("找不到 MySQL 配置，请先运行 tools/Setup-MySql.ps1。");
    if (!QSqlDatabase::isDriverAvailable("QMYSQL"))
        fail("缺少 QMYSQL 驱动，请检查 sqldrivers 和 MySQL 客户端运行库。");
    const QSettings config(file,QSettings::IniFormat);
    const auto host=config.value("mysql/host","127.0.0.1").toString();
    const int port=config.value("mysql/port",3306).toInt();
    const auto name=config.value("mysql/database").toString();
    const auto user=config.value("mysql/user").toString();
    if (host.isEmpty() || name.isEmpty() || user.isEmpty() || port<1 || port>65535)
        fail("MySQL 连接配置不完整。");
    db = QSqlDatabase::addDatabase("QMYSQL",QUuid::createUuid().toString());
    db.setHostName(host);
    db.setPort(port);
    db.setDatabaseName(name);
    db.setConnectOptions("MYSQL_OPT_CONNECT_TIMEOUT=3;MYSQL_OPT_READ_TIMEOUT=30;MYSQL_OPT_WRITE_TIMEOUT=10;MYSQL_OPT_LOCAL_INFILE=0");
    if (!db.open(user,password(config))) fail("连接 MySQL 失败 · " + db.lastError().text());
    QSqlQuery q(db);
    auto execute = [&](const QString &sql) {
        if (!q.exec(sql)) fail(q.lastError().text());
    };
    execute("SET NAMES utf8mb4 COLLATE utf8mb4_0900_bin");
    execute("SET SESSION TRANSACTION ISOLATION LEVEL REPEATABLE READ");
    execute("SET SESSION innodb_lock_wait_timeout=3, group_concat_max_len=65535");
    if (readOnly) execute("SET SESSION TRANSACTION READ ONLY");
    execute("SELECT version_no FROM station_schema WHERE id=1");
    if (!q.next() || q.value(0).toInt()!=1) fail("不支持的 MySQL 工位数据库结构版本。");
}

void startLocalServer(const QString &file)
{
#ifdef Q_OS_WIN
    // 只在默认本地部署下启动程序自带的实例。外接数据库和外部历史文件不启动进程。
    if (qEnvironmentVariableIsSet("VISION_MYSQL_CONFIG") || !QFileInfo(file).isFile()) return;
    const QSettings config(file,QSettings::IniFormat);
    if (!config.value("mysql/local",false).toBool() ||
        config.value("mysql/host").toString()!="127.0.0.1") return;
    const auto dir=QFileInfo(file).absoluteDir().absoluteFilePath("../mysql-local");
    QLockFile lock(dir+"/launch.lock");
    if (!lock.tryLock(14000)) return;
    const QString exe=config.value("mysql/server").toString();
    if (!QFileInfo(exe).isFile() || QFileInfo(exe).fileName()!="mysqld.exe") return;
    auto ready=[&] {
        const auto id=QUuid::createUuid().toString();
        bool ok=false;
        {
            auto probe=QSqlDatabase::addDatabase("QMYSQL",id);
            probe.setHostName("127.0.0.1");
            probe.setPort(config.value("mysql/port").toInt());
            probe.setConnectOptions("MYSQL_OPT_CONNECT_TIMEOUT=1");
            ok=probe.open(config.value("mysql/user").toString(),password(config));
            if (!ok && probe.lastError().nativeErrorCode()!="2003") ok=true;
        }
        QSqlDatabase::removeDatabase(id);
        return ok;
    };
    if (!QSqlDatabase::isDriverAvailable("QMYSQL") || ready()) return;
    QProcess server;
    server.setProgram(exe);
    server.setWorkingDirectory(dir);
    server.setArguments({"--defaults-file="+QDir::cleanPath(dir+"/my.ini")});
    server.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
        // 独立运行的数据库不能持有上位机的控制台管道或其他可继承句柄。
        a->inheritHandles = false;
        a->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
        a->flags |= CREATE_NO_WINDOW;
    });
    if (!server.startDetached()) fail("无法启动本机 MySQL。");
    for (int i=0;i<12;++i) {
        QThread::msleep(300);
        if (ready()) return;
    }
    fail("本机 MySQL 尚未就绪，请检查 mysql-local/server.log。");
#else
    Q_UNUSED(file)
#endif
}
} // namespace station::connection

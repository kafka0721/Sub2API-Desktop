#include "core/Models.h"
#include "core/SecureCrypto.h"
#include "core/SingleInstanceGuard.h"
#include "db/DatabaseManager.h"
#include "gateway/GatewayServer.h"
#include "ui/MainWindow.h"
#include "ui/PassphraseDialog.h"
#include "ui/ThemeManager.h"

#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QStandardPaths>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Sub2API Desktop"));
    app.setOrganizationName(QStringLiteral("WIT-SE-Training"));
    app.setApplicationVersion(QStringLiteral("1.0.0"));

    qRegisterMetaType<sub2api::RequestLog>("sub2api::RequestLog");
    qRegisterMetaType<sub2api::ChannelRuntimeCard>("sub2api::ChannelRuntimeCard");
    qRegisterMetaType<sub2api::BenchmarkResult>("sub2api::BenchmarkResult");

    sub2api::ThemeManager::applyTheme(&app, sub2api::AppTheme::Light);

    // 1. OS 机制：进程单实例检测，防止重复启动与端口冲突
    sub2api::SingleInstanceGuard instanceGuard(QStringLiteral("Sub2APIDesktop_SingleInstance_v1"));
    if (!instanceGuard.tryLockOrNotifyExisting()) {
        QMessageBox::information(nullptr,
                                 QStringLiteral("程序已在运行"),
                                 QStringLiteral("Sub2API Desktop 已有一个实例在运行，已将其窗口置于前台。"));
        return 0;
    }

    // 2. SQLite 单文件数据库随程序目录分发（./data/sub2api_desktop.db）
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString dbPath = QDir(appDir).filePath(QStringLiteral("data/sub2api_desktop.db"));
    const QString schemaPath = QDir(appDir).filePath(QStringLiteral("sql/schema.sql"));

    sub2api::DatabaseManager db;
    QString err;
    if (!db.open(dbPath, schemaPath, err)) {
        QMessageBox::critical(nullptr, QStringLiteral("数据库初始化失败"), err);
        return 1;
    }

    // 3. 主口令初始化 / 解锁（用于派生 AES-256-CTR + HMAC-SHA256 密钥）
    // 关键：弹窗作为首个独立顶层窗口关闭前必须暂时关闭 quitOnLastWindowClosed，
    // 否则弹窗关闭时会向 QApplication 投递退出事件，导致随后打开的 MainWindow 瞬间退出。
    app.setQuitOnLastWindowClosed(false);

    sub2api::MasterCipher cipher;
    const bool firstSetup = db.getSetting(QStringLiteral("master_verifier")).isEmpty();
    {
        sub2api::PassphraseDialog passDlg(&db, &cipher, firstSetup);
        if (passDlg.exec() != QDialog::Accepted) {
            return 0;
        }
    }

    // 首次启动写入演示渠道、单价与历史日聚合数据
    if (firstSetup) {
        QString seedErr;
        db.seedInitialDataIfEmpty(cipher, seedErr);
    }

    // 4. 初始化多线程网关与主界面
    sub2api::GatewayServer server(&db, &cipher);
    sub2api::MainWindow window(&db, &cipher, &server);
    QObject::connect(&instanceGuard, &sub2api::SingleInstanceGuard::secondInstanceActivated,
                     &window, &sub2api::MainWindow::bringToFront);

    window.show();
    window.raise();
    window.activateWindow();
    app.setQuitOnLastWindowClosed(true);
    return app.exec();
}

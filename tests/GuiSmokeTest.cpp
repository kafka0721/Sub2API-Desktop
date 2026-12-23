#include "core/Models.h"
#include "core/SecureCrypto.h"
#include "db/DatabaseManager.h"
#include "gateway/GatewayServer.h"
#include "ui/MainWindow.h"
#include "ui/PassphraseDialog.h"
#include "ui/ThemeManager.h"

#include <QApplication>
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace sub2api;

class GuiLifecycleSmokeTest : public QObject {
    Q_OBJECT

private slots:
    void testPassphraseDialogThenMainWindowStaysOpen() {
        qRegisterMetaType<sub2api::RequestLog>("sub2api::RequestLog");
        qRegisterMetaType<sub2api::ChannelRuntimeCard>("sub2api::ChannelRuntimeCard");
        qRegisterMetaType<sub2api::BenchmarkResult>("sub2api::BenchmarkResult");

        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());

        DatabaseManager db;
        QString err;
        QVERIFY2(db.open(tmpDir.filePath(QStringLiteral("gui_smoke.db")), QString(), err), qPrintable(err));

        // 避免监听测试冲突，配置为随机端口 0
        GatewayConfig initCfg;
        initCfg.listenPort = 0;
        QVERIFY2(db.saveGatewayConfig(initCfg, err), qPrintable(err));

        MasterCipher cipher;
        qApp->setQuitOnLastWindowClosed(false);

        {
            PassphraseDialog dlg(&db, &cipher, true);
            const auto edits = dlg.findChildren<QLineEdit*>();
            QCOMPARE(edits.size(), 2);
            edits[0]->setText(QStringLiteral("smokePass123"));
            edits[1]->setText(QStringLiteral("smokePass123"));
            QTimer::singleShot(50, &dlg, [&]() {
                for (auto* btn : dlg.findChildren<QPushButton*>()) {
                    if (btn->isDefault()) {
                        btn->click();
                        break;
                    }
                }
            });
            QCOMPARE(dlg.exec(), static_cast<int>(QDialog::Accepted));
        }

        QVERIFY(cipher.isUnlocked());
        QVERIFY2(db.seedInitialDataIfEmpty(cipher, err), qPrintable(err));

        GatewayServer server(&db, &cipher);
        MainWindow window(&db, &cipher, &server);
        window.show();
        qApp->setQuitOnLastWindowClosed(true);

        // 验证事件循环在 300ms 内持续运行且主窗口保持可见（不会因弹窗关闭遗留事件而瞬间退出）
        bool stayedAlive = false;
        QTimer::singleShot(300, &window, [&]() {
            stayedAlive = window.isVisible() && server.isRunning();
            window.close();
        });
        QVERIFY(QTest::qWaitFor([&]() { return stayedAlive; }, 2000));
        QVERIFY(stayedAlive);
    }
};

QTEST_MAIN(GuiLifecycleSmokeTest)
#include "GuiSmokeTest.moc"

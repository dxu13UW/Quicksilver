// Log files: the size cap during a run (SECURITY_REVIEW #2). A flood of
// lines stops at the cap with one "log truncated" line; nothing after it.

#include "core/app_log.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace qs;

class TestAppLog : public QObject {
    Q_OBJECT
private slots:
    void appendCapped_stopsAtCap_withOneMarker()
    {
        QTemporaryDir dir;
        QFile f(dir.filePath("backend.log"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Append));
        const QByteArray line(99, 'x');
        int written = 0;
        for (int i = 0; i < 100; ++i)
            written += applog::appendCapped(f, line + '\n', 1000) ? 1 : 0;
        QCOMPARE(written, 10);
        f.close();
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray all = f.readAll();
        QCOMPARE(all.count("log truncated"), 1);
        QVERIFY(all.endsWith("restarts]\n"));
        QVERIFY(all.size() < 1000 + 200);
    }

    void appendCapped_closedFile_writesNothing()
    {
        QFile f;
        QVERIFY(!applog::appendCapped(f, "x\n", 10));
    }

    void defaultCap_isFiveMegabytes() { QCOMPARE(applog::kMaxLogBytes, qint64(5 * 1024 * 1024)); }
};

QTEST_GUILESS_MAIN(TestAppLog)
#include "tst_app_log.moc"

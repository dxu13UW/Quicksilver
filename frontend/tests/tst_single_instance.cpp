// One instance per user (UX M5): the first launch holds the lock and
// listens; a second one pokes it (activateRequested) and is told to exit.
// Uses its own lock file and server name, so it never touches a running
// Quicksilver.

#include "core/single_instance.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QElapsedTimer>
#include <QLockFile>
#include <QUuid>

using namespace qs;

class TestSingleInstance : public QObject {
    Q_OBJECT
private slots:
    void secondLaunch_pokesFirst_andIsRefused()
    {
        QTemporaryDir dir;
        const QString lock = dir.filePath("sub/instance.lock");
        const QString name = QStringLiteral("qs-test-") + QUuid::createUuid().toString(QUuid::Id128);
        SingleInstance first(lock, name);
        QVERIFY(first.tryBecomePrimary());
        QSignalSpy poked(&first, &SingleInstance::activateRequested);

        {
            SingleInstance second(lock, name);
            QVERIFY(!second.tryBecomePrimary(2000));
        }
        QVERIFY(poked.wait(3000));
        QCOMPARE(poked.count(), 1);
    }

    void afterFirstExits_nextLaunchIsFirst()
    {
        QTemporaryDir dir;
        const QString lock = dir.filePath("instance.lock");
        const QString name = QStringLiteral("qs-test-") + QUuid::createUuid().toString(QUuid::Id128);
        {
            SingleInstance first(lock, name);
            QVERIFY(first.tryBecomePrimary());
        }
        SingleInstance next(lock, name);
        QVERIFY(next.tryBecomePrimary());
    }

    void noFirst_butLockHeld_givesUpQuickly()
    {
        // A lock held with nobody listening: refused after the timeout, no hang.
        QTemporaryDir dir;
        const QString lock = dir.filePath("instance.lock");
        QLockFile held(lock);
        QVERIFY(held.tryLock(0));
        SingleInstance late(lock, QStringLiteral("qs-test-") + QUuid::createUuid().toString(QUuid::Id128));
        QElapsedTimer t;
        t.start();
        QVERIFY(!late.tryBecomePrimary(300));
        QVERIFY(t.elapsed() < 3000);
    }

    void defaultName_isPerUser()
    {
        const QString n = SingleInstance::defaultServerName();
        QVERIFY(n.startsWith(QStringLiteral("Quicksilver-instance-")));
        QCOMPARE(n, SingleInstance::defaultServerName());
        QVERIFY(SingleInstance::defaultLockPath().endsWith(QStringLiteral("/Quicksilver/instance.lock")));
    }
};

QTEST_GUILESS_MAIN(TestSingleInstance)
#include "tst_single_instance.moc"

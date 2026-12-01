/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/ClipboardFiles.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

class ClipboardFilesTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void copiesFilesAndDirectories()
  {
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    const auto folder = source.filePath(QStringLiteral("folder"));
    QVERIFY(QDir().mkpath(folder + QStringLiteral("/empty")));
    const auto name = QStringLiteral("文字 sample.txt");
    QFile file(QDir(folder).filePath(name));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("payload"), 7);
    file.close();
    const auto packet = deskflow::clipboard_files::pack({folder});
    QVERIFY(!packet.empty());
    const auto roots = deskflow::clipboard_files::stage(packet, destination.path());
    QCOMPARE(roots.size(), 1);
    const QDir staged(roots.front());
    QVERIFY(staged.exists(QStringLiteral("empty")));
    QFile received(staged.filePath(name));
    QVERIFY(received.open(QIODevice::ReadOnly));
    QCOMPARE(received.readAll(), "payload");
    QCOMPARE(deskflow::clipboard_files::stage(packet, destination.path()), roots);
  }

  void rejectsUnsafeOrIncompletePaths()
  {
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    QFile file(source.filePath(QStringLiteral("aa123.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("payload"), 7);
    file.close();
    auto packet = deskflow::clipboard_files::pack({file.fileName()});
    QVERIFY(!packet.empty());
    QVERIFY(
        deskflow::clipboard_files::stage(std::string_view(packet).substr(0, packet.size() - 1), destination.path())
            .isEmpty()
    );
    packet.replace(packet.find("aa123.txt"), 9, "../23.txt");
    QVERIFY(deskflow::clipboard_files::stage(packet, destination.path()).isEmpty());
    QVERIFY(QDir(destination.path()).isEmpty());
  }

  void readsNativeFileSelection()
  {
    QTemporaryDir source;
    QVERIFY(source.isValid());
    QFile file(source.filePath(QStringLiteral("a file.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const auto uri = QUrl::fromLocalFile(file.fileName()).toEncoded();
    const QByteArray gnome = "copy\n" + uri + '\n';
    QCOMPARE(deskflow::clipboard_files::fromMime(gnome), deskflow::clipboard_files::pack({file.fileName()}));
    QVERIFY(deskflow::clipboard_files::fromMime("file://another-host/share/file").empty());
  }
};

QTEST_GUILESS_MAIN(ClipboardFilesTests)
#include "ClipboardFilesTests.moc"

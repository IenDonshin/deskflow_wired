/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Wired contributors
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/WiredDiscovery.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

namespace deskflow::gui {
namespace {

const QHostAddress firstAdapter(QStringLiteral("169.254.11.10"));
const QHostAddress secondAdapter(QStringLiteral("169.254.23.10"));
const QHostAddress remoteAddress(QStringLiteral("169.254.23.20"));
const QString pairedFingerprint(64, u'a');

QNetworkDatagram announcement(uint interfaceIndex, const QString &fingerprint = pairedFingerprint)
{
  const QJsonObject packet{
      {QStringLiteral("type"), QStringLiteral("deskflow-wired/1")},
      {QStringLiteral("server"), true},
      {QStringLiteral("name"), QStringLiteral("server")},
      {QStringLiteral("fingerprint"), fingerprint},
      {QStringLiteral("port"), 24800},
  };
  QNetworkDatagram datagram(QJsonDocument(packet).toJson(QJsonDocument::Compact));
  datagram.setSender(remoteAddress, WiredDiscovery::kPort);
  datagram.setInterfaceIndex(interfaceIndex);
  return datagram;
}

} // namespace

class WiredDiscoveryTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void discoversPeerOnSecondAdapter();
  void rejectsTrafficOutsideThePairedEthernetLink();
};

void WiredDiscoveryTests::discoversPeerOnSecondAdapter()
{
  WiredDiscovery discovery;
  QSignalSpy changes(&discovery, &WiredDiscovery::changed);
  discovery.updateInterfaces({{1, firstAdapter}, {2, secondAdapter}});
  discovery.receiveDatagram(announcement(2));
  QCOMPARE(discovery.localAddress(), secondAdapter);
  QCOMPARE(discovery.peer().address, remoteAddress);
  QCOMPARE(changes.size(), 1);

  discovery.receiveDatagram(announcement(1));
  QCOMPARE(discovery.localAddress(), secondAdapter);
  QCOMPARE(changes.size(), 1);

  discovery.updateInterfaces({{1, firstAdapter}});
  QVERIFY(discovery.peer().address.isNull());
  QVERIFY(discovery.localAddress().isNull());
  QCOMPARE(changes.size(), 2);

  discovery.receiveDatagram(announcement(1));
  QCOMPARE(discovery.localAddress(), firstAdapter);
  QCOMPARE(discovery.peer().address, remoteAddress);
  QCOMPARE(changes.size(), 3);
}

void WiredDiscoveryTests::rejectsTrafficOutsideThePairedEthernetLink()
{
  WiredDiscovery discovery;
  discovery.updateInterfaces({{2, secondAdapter}});
  discovery.pinPeer(pairedFingerprint);
  discovery.receiveDatagram(announcement(0));
  discovery.receiveDatagram(announcement(1));
  discovery.receiveDatagram(announcement(2, QString(64, u'b')));
  QVERIFY(discovery.peer().address.isNull());

  discovery.receiveDatagram(announcement(2));
  QCOMPARE(discovery.peer().fingerprint, pairedFingerprint);
}

} // namespace deskflow::gui

QTEST_GUILESS_MAIN(deskflow::gui::WiredDiscoveryTests)

#include "WiredDiscoveryTests.moc"

/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/WiredDiscovery.h"
#include "gui/core/NetworkMonitor.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QRegularExpression>

namespace deskflow::gui {
namespace {

constexpr auto kAnnouncement = "deskflow-wired/1";
constexpr auto kExpiryMs = 4500;
constexpr auto kMaxDatagram = 640;

bool isWiredAddress(const QHostAddress &address)
{
  return address.protocol() == QAbstractSocket::IPv4Protocol && address.isLinkLocal();
}

bool isEthernet(const QNetworkInterface &interface)
{
  const auto flags = interface.flags();
  return interface.type() == QNetworkInterface::Ethernet && flags.testFlag(QNetworkInterface::IsUp) &&
         flags.testFlag(QNetworkInterface::IsRunning) && !flags.testFlag(QNetworkInterface::IsLoopBack) &&
         !NetworkMonitor::isVirtualInterface(interface.humanReadableName());
}

} // namespace

WiredDiscovery::WiredDiscovery(QObject *parent) : QObject(parent)
{
  connect(&m_tick, &QTimer::timeout, this, &WiredDiscovery::announce);
  connect(&m_socket, &QUdpSocket::readyRead, this, &WiredDiscovery::receive);
}

void WiredDiscovery::start(
    bool server, const QString &name, const QString &fingerprint, quint16 port, const QString &pairedPeer
)
{
  stop();
  m_server = server;
  m_pairedPeer = pairedPeer;
  const QJsonObject announcement{
      {QStringLiteral("type"), QString::fromLatin1(kAnnouncement)},
      {QStringLiteral("server"), server},
      {QStringLiteral("name"), name},
      {QStringLiteral("fingerprint"), fingerprint},
      {QStringLiteral("port"), port},
  };
  auto payload = announcement;
#ifdef Q_OS_LINUX
  // An account name only addresses the SSH client. OpenSSH still verifies
  // the host key and authenticates the account independently.
  if (!server)
    payload.insert(QStringLiteral("sshUser"), qEnvironmentVariable("USER"));
#endif
  m_announcement = QJsonDocument(payload).toJson(QJsonDocument::Compact);
  if (!m_socket.bind(QHostAddress::AnyIPv4, kPort)) {
    Q_EMIT transportError();
    return;
  }
  m_tick.start(1000);
  announce();
}

void WiredDiscovery::stop()
{
  m_tick.stop();
  m_socket.close();
  m_interfaceIndex = 0;
  m_localAddress.clear();
  m_peer = {};
  m_lastSeen.invalidate();
}

void WiredDiscovery::announce()
{
  const auto previousAddress = m_localAddress;
  auto previousIndex = m_interfaceIndex;
  m_localAddress.clear();
  m_interfaceIndex = 0;

  for (const auto &interface : QNetworkInterface::allInterfaces()) {
    if (!isEthernet(interface))
      continue;
    for (const auto &entry : interface.addressEntries()) {
      if (isWiredAddress(entry.ip())) {
        m_localAddress = entry.ip();
        m_interfaceIndex = interface.index();
        break;
      }
    }
    if (!m_localAddress.isNull())
      break;
  }

  const auto linkChanged = previousAddress != m_localAddress || previousIndex != m_interfaceIndex;
  const auto peerExpired = !m_peer.address.isNull() && m_lastSeen.hasExpired(kExpiryMs);
  if (linkChanged || peerExpired) {
    m_peer = {};
    m_lastSeen.invalidate();
    Q_EMIT changed();
  }

  if (!m_localAddress.isNull() && m_announcement.size() <= kMaxDatagram) {
    QNetworkDatagram datagram(m_announcement, QHostAddress(QStringLiteral("169.254.255.255")), kPort);
    datagram.setInterfaceIndex(m_interfaceIndex);
    datagram.setSender(m_localAddress, kPort);
    m_socket.writeDatagram(datagram);
  }
}

void WiredDiscovery::receive()
{
  static const QRegularExpression computerName{QStringLiteral(R"(^[A-Za-z0-9_.-]{1,255}$)")};
  static const QRegularExpression fingerprintPattern{QStringLiteral("^[0-9a-fA-F]{64}$")};
  static const QRegularExpression accountName{QStringLiteral("^[a-zA-Z_][a-zA-Z0-9_.-]{0,63}$")};

  while (m_socket.hasPendingDatagrams()) {
    const auto datagram = m_socket.receiveDatagram(kMaxDatagram + 1);
    const auto address = datagram.senderAddress();
    if (m_localAddress.isNull() || !isWiredAddress(address) || address == m_localAddress ||
        datagram.interfaceIndex() != m_interfaceIndex || datagram.data().size() > kMaxDatagram)
      continue;
    const auto packet = QJsonDocument::fromJson(datagram.data()).object();
    if (packet.value(QStringLiteral("type")).toString() != QLatin1String(kAnnouncement) ||
        !packet.value(QStringLiteral("server")).isBool() || packet.value(QStringLiteral("server")).toBool() == m_server)
      continue;
    const auto port = packet.value(QStringLiteral("port")).toInt();
    const auto name = packet.value(QStringLiteral("name")).toString();
    const auto fingerprint = packet.value(QStringLiteral("fingerprint")).toString().toLower();
    auto sshUser = packet.value(QStringLiteral("sshUser")).toString();
    if (port <= 0 || port > 65535 || !computerName.match(name).hasMatch() ||
        !fingerprintPattern.match(fingerprint).hasMatch())
      continue;
    if (!m_pairedPeer.isEmpty() && fingerprint != m_pairedPeer)
      continue;
    if (!accountName.match(sshUser).hasMatch())
      sshUser.clear();
    const Peer peer{address, name, fingerprint, sshUser, static_cast<quint16>(port)};
    // Keep a selected peer until its advertisements actually stop.
    if (!m_peer.address.isNull() && m_peer.address != address)
      continue;
    m_lastSeen.start();
    if (peer != m_peer) {
      m_peer = peer;
      Q_EMIT changed();
    }
  }
}

} // namespace deskflow::gui

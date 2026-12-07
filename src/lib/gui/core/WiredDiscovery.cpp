/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/WiredDiscovery.h"
#include "gui/core/NetworkMonitor.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRegularExpression>

#include <utility>

#ifdef Q_OS_MACOS
#include <QSet>
#include <SystemConfiguration/SystemConfiguration.h>
#endif

namespace deskflow::gui {
namespace {

constexpr auto kAnnouncement = "deskflow-wired/1";
constexpr auto kExpiryMs = 4500;
constexpr auto kMaxDatagram = 640;

bool isWiredAddress(const QHostAddress &address)
{
  return address.protocol() == QAbstractSocket::IPv4Protocol && address.isLinkLocal();
}

#ifdef Q_OS_MACOS
QSet<QString> macEthernetInterfaces()
{
  QSet<QString> names;
  const auto interfaces = SCNetworkInterfaceCopyAll();
  if (!interfaces)
    return names;
  for (CFIndex i = 0; i < CFArrayGetCount(interfaces); ++i) {
    const auto interface = static_cast<SCNetworkInterfaceRef>(CFArrayGetValueAtIndex(interfaces, i));
    const auto type = SCNetworkInterfaceGetInterfaceType(interface);
    const auto name = SCNetworkInterfaceGetBSDName(interface);
    if (type && name && CFEqual(type, kSCNetworkInterfaceTypeEthernet))
      names.insert(QString::fromCFString(name));
  }
  CFRelease(interfaces);
  return names;
}
#endif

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
  m_interfaces.clear();
  m_interfaceIndex = 0;
  m_localAddress.clear();
  m_peer = {};
  m_lastSeen.invalidate();
}

void WiredDiscovery::announce()
{
  QHash<uint, QHostAddress> interfaces;
#ifdef Q_OS_MACOS
  // System Configuration distinguishes dock Ethernet ports from other BSD en* interfaces.
  const auto ethernetInterfaces = macEthernetInterfaces();
#endif
  for (const auto &interface : QNetworkInterface::allInterfaces()) {
    const auto flags = interface.flags();
    if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning) ||
        flags.testFlag(QNetworkInterface::IsLoopBack) || flags.testFlag(QNetworkInterface::IsPointToPoint) ||
        NetworkMonitor::isVirtualInterface(interface.humanReadableName()))
      continue;
#ifdef Q_OS_MACOS
    if (!ethernetInterfaces.contains(interface.name()))
      continue;
#else
    if (interface.type() != QNetworkInterface::Ethernet)
      continue;
#endif
    for (const auto &entry : interface.addressEntries()) {
      if (isWiredAddress(entry.ip())) {
        interfaces.insert(static_cast<uint>(interface.index()), entry.ip());
        break;
      }
    }
  }
  updateInterfaces(std::move(interfaces));

  if (m_announcement.size() > kMaxDatagram)
    return;
  const QHostAddress broadcast(QStringLiteral("169.254.255.255"));
  for (auto it = m_interfaces.cbegin(); it != m_interfaces.cend(); ++it) {
    QNetworkDatagram datagram(m_announcement, broadcast, kPort);
    datagram.setInterfaceIndex(it.key());
    datagram.setSender(it.value(), kPort);
    m_socket.writeDatagram(datagram);
  }
}

void WiredDiscovery::updateInterfaces(QHash<uint, QHostAddress> interfaces)
{
  m_interfaces = std::move(interfaces);
  if (!m_peer.address.isNull() &&
      (m_interfaces.value(m_interfaceIndex) != m_localAddress || m_lastSeen.hasExpired(kExpiryMs))) {
    m_peer = {};
    m_localAddress.clear();
    m_interfaceIndex = 0;
    m_lastSeen.invalidate();
    Q_EMIT changed();
  }
}

void WiredDiscovery::receive()
{
  while (m_socket.hasPendingDatagrams())
    receiveDatagram(m_socket.receiveDatagram(kMaxDatagram + 1));
}

void WiredDiscovery::receiveDatagram(const QNetworkDatagram &datagram)
{
  static const QRegularExpression computerName{QStringLiteral(R"(^[A-Za-z0-9_.-]{1,255}$)")};
  static const QRegularExpression fingerprintPattern{QStringLiteral("^[0-9a-fA-F]{64}$")};
  static const QRegularExpression accountName{QStringLiteral("^[a-zA-Z_][a-zA-Z0-9_.-]{0,63}$")};

  const auto address = datagram.senderAddress();
  const auto interfaceIndex = datagram.interfaceIndex();
  const auto localAddress = m_interfaces.value(interfaceIndex);
  if (localAddress.isNull() || !isWiredAddress(address) || address == localAddress ||
      datagram.data().size() > kMaxDatagram)
    return;
  const auto packet = QJsonDocument::fromJson(datagram.data()).object();
  if (packet.value(QStringLiteral("type")).toString() != QLatin1String(kAnnouncement) ||
      !packet.value(QStringLiteral("server")).isBool() || packet.value(QStringLiteral("server")).toBool() == m_server)
    return;
  const auto port = packet.value(QStringLiteral("port")).toInt();
  const auto name = packet.value(QStringLiteral("name")).toString();
  const auto fingerprint = packet.value(QStringLiteral("fingerprint")).toString().toLower();
  auto sshUser = packet.value(QStringLiteral("sshUser")).toString();
  if (port <= 0 || port > 65535 || !computerName.match(name).hasMatch() ||
      !fingerprintPattern.match(fingerprint).hasMatch())
    return;
  if (!m_pairedPeer.isEmpty() && fingerprint != m_pairedPeer)
    return;
  if (!accountName.match(sshUser).hasMatch())
    sshUser.clear();
  const Peer peer{address, name, fingerprint, sshUser, static_cast<quint16>(port)};
  // Keep the current peer and adapter while the cable and advertisements are active.
  if (!m_peer.address.isNull() &&
      (m_peer.address != address || m_peer.fingerprint != fingerprint || m_interfaceIndex != interfaceIndex))
    return;
  m_lastSeen.start();
  if (peer != m_peer) {
    m_peer = peer;
    m_localAddress = localAddress;
    m_interfaceIndex = interfaceIndex;
    Q_EMIT changed();
  }
}

} // namespace deskflow::gui

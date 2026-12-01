/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>

namespace deskflow::gui {

class WiredDiscovery final : public QObject
{
  Q_OBJECT

public:
  struct Peer
  {
    QHostAddress address;
    QString name;
    QString fingerprint;
    QString sshUser;
    quint16 port = 0;

    bool operator==(const Peer &) const = default;
  };

  static constexpr quint16 kPort = 24801;

  explicit WiredDiscovery(QObject *parent = nullptr);
  void start(bool server, const QString &name, const QString &fingerprint, quint16 port, const QString &pairedPeer);
  void stop();
  void pinPeer(const QString &fingerprint)
  {
    m_pairedPeer = fingerprint;
  }

  [[nodiscard]] bool running() const
  {
    return m_tick.isActive();
  }
  [[nodiscard]] const QHostAddress &localAddress() const
  {
    return m_localAddress;
  }
  [[nodiscard]] const Peer &peer() const
  {
    return m_peer;
  }

Q_SIGNALS:
  void changed();
  void transportError();

private:
  void announce();
  void receive();

  QTimer m_tick;
  QElapsedTimer m_lastSeen;
  QUdpSocket m_socket;
  QHostAddress m_localAddress;
  uint m_interfaceIndex = 0;
  Peer m_peer;
  QByteArray m_announcement;
  QString m_pairedPeer;
  bool m_server = false;
};

} // namespace deskflow::gui

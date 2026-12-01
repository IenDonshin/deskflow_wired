/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/WiredSsh.h"

#ifdef Q_OS_WIN
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <Windows.h>
#endif

namespace deskflow::gui {

bool openWiredSsh(const QHostAddress &localAddress, const WiredDiscovery::Peer &peer)
{
#ifdef Q_OS_WIN
  const auto openSsh = QDir(qEnvironmentVariable("SystemRoot")).filePath(QStringLiteral("System32/OpenSSH"));
  const auto sshPath = QDir(openSsh).filePath(QStringLiteral("ssh.exe"));
  const auto keygenPath = QDir(openSsh).filePath(QStringLiteral("ssh-keygen.exe"));
  if (!QFileInfo::exists(sshPath) || !QFileInfo::exists(keygenPath) || peer.sshUser.isEmpty())
    return false;
  const auto dataDirectory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  const auto sshDirectory = dataDirectory + QStringLiteral("/wired-ssh");
  if (dataDirectory.isEmpty() || !QDir().mkpath(sshDirectory))
    return false;

  const auto key = QDir(sshDirectory).filePath(QStringLiteral("%1_ed25519").arg(peer.fingerprint));
  const auto publicKeyPath = key + QStringLiteral(".pub");
  if (!QFileInfo::exists(key) && !QFileInfo::exists(publicKeyPath)) {
    QProcess keygen;
    keygen.start(
        keygenPath, {QStringLiteral("-q"), QStringLiteral("-t"), QStringLiteral("ed25519"), QStringLiteral("-N"),
                     QString(), QStringLiteral("-f"), key}
    );
    if (!keygen.waitForFinished(4000) || keygen.exitStatus() != QProcess::NormalExit || keygen.exitCode() != 0)
      return false;
  }
  if (!QFileInfo::exists(key))
    return false;
  QFile publicFile(publicKeyPath);
  if (!publicFile.open(QIODevice::ReadOnly))
    return false;
  const auto publicKey = QString::fromLatin1(publicFile.readLine(512)).section(u' ', 0, 1);
  static const QRegularExpression publicKeyPattern(QStringLiteral("^ssh-ed25519 [A-Za-z0-9+/]+={0,2}$"));
  if (!publicKeyPattern.match(publicKey).hasMatch())
    return false;

  // Standard OpenSSH host-key confirmation and account authentication occur
  // before this command can authorize the local public key on the Linux user.
  const auto remoteCommand =
      QStringLiteral(
          R"(set -e; umask 077; mkdir -p "$HOME/.ssh"; keyfile="$HOME/.ssh/authorized_keys"; )"
          R"(entry='restrict,pty,from="169.254.0.0/16" %1 deskflow-wired'; )"
          R"(touch "$keyfile"; grep -Fxq -- "$entry" "$keyfile" || printf '\n%s\n' "$entry" >> "$keyfile"; )"
          R"(exec /bin/bash -l)"
      )
          .arg(publicKey);

  QProcess terminal;
  terminal.setProgram(sshPath);
  terminal.setArguments({
      QStringLiteral("-tt"),
      QStringLiteral("-b"),
      localAddress.toString(),
      QStringLiteral("-i"),
      key,
      QStringLiteral("-o"),
      QStringLiteral("IdentitiesOnly=yes"),
      QStringLiteral("-o"),
      QStringLiteral("StrictHostKeyChecking=ask"),
      QStringLiteral("-o"),
      QStringLiteral("UpdateHostKeys=no"),
      QStringLiteral("-o"),
      QStringLiteral("ClearAllForwardings=yes"),
      QStringLiteral("-o"),
      QStringLiteral("ConnectTimeout=7"),
      QStringLiteral("-o"),
      QStringLiteral("ServerAliveInterval=5"),
      QStringLiteral("-o"),
      QStringLiteral("ServerAliveCountMax=2"),
      QStringLiteral("-o"),
      QStringLiteral("UserKnownHostsFile=\"%1/known_hosts\"").arg(sshDirectory),
      QStringLiteral("-o"),
      QStringLiteral("HostKeyAlias=deskflow-wired-%1").arg(peer.fingerprint),
      QStringLiteral("-l"),
      peer.sshUser,
      peer.address.toString(),
      remoteCommand,
  });
  terminal.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) {
    arguments->flags &= ~(CREATE_NO_WINDOW | DETACHED_PROCESS);
    arguments->flags |= CREATE_NEW_CONSOLE;
    arguments->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
    arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
    arguments->startupInfo->wShowWindow = SW_SHOWNORMAL;
  });
  return terminal.startDetached();
#else
  Q_UNUSED(localAddress)
  Q_UNUSED(peer)
  return false;
#endif
}

} // namespace deskflow::gui

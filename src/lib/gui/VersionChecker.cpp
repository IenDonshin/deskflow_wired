/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "VersionChecker.h"

#include "common/Settings.h"
#include "common/VersionInfo.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QVersionNumber>

#include <chrono>
#include <memory>
#include <utility>

namespace {
using namespace std::chrono_literals;

constexpr auto kReleaseLimit = 2 * 1024 * 1024;
#ifdef Q_OS_WIN
constexpr auto kInstallerLimit = 256 * 1024 * 1024;
#endif

QNetworkRequest updateRequest(const QUrl &url)
{
  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Deskflow-Wired/%1").arg(kVersion));
  request.setTransferTimeout(30s);
  return request;
}
} // namespace

VersionChecker::VersionChecker(QObject *parent) : QObject(parent), m_network(new QNetworkAccessManager(this))
{
  m_timer.setInterval(std::chrono::duration_cast<std::chrono::milliseconds>(12h));
  connect(&m_timer, &QTimer::timeout, this, [this] { checkLatest(); });
}

void VersionChecker::setAutomaticChecks(bool enabled)
{
  if (!enabled || !*kWiredReleaseRepository || QFile::exists(QStringLiteral("/.flatpak-info"))) {
    m_timer.stop();
    return;
  }
  if (!m_timer.isActive()) {
    m_timer.start();
    checkLatest();
  }
}

void VersionChecker::checkLatest(bool manual)
{
  const auto repo = QString::fromLatin1(kWiredReleaseRepository);
  if (repo.isEmpty()) {
    if (manual)
      Q_EMIT notice(tr("This build has no Deskflow Wired update repository configured."));
    return;
  }

  m_manualCheck |= manual;
  if (m_checking)
    return;
  m_checking = true;

  const QUrl url(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(repo));
  auto request = updateRequest(url);
  request.setRawHeader("Accept", "application/vnd.github+json");
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  auto *reply = m_network->get(request);
  reply->setReadBufferSize(kReleaseLimit + 1);
  connect(reply, &QIODevice::readyRead, this, [reply] {
    if (reply->bytesAvailable() > kReleaseLimit)
      reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this, [this, reply, repo] {
    reply->deleteLater();
    m_checking = false;
    const auto manual = std::exchange(m_manualCheck, false);
    if (reply->error() != QNetworkReply::NoError || reply->bytesAvailable() > kReleaseLimit ||
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
      if (manual)
        Q_EMIT notice(tr("Could not check the Deskflow Wired release repository."));
      return;
    }

    const auto release = QJsonDocument::fromJson(reply->readAll()).object();
    const auto tag = release.value(QStringLiteral("tag_name")).toString();
    static const QRegularExpression stableTag(QStringLiteral(R"(^v\d+\.\d+\.\d+$)"));
    const auto version = tag.mid(1);
    const auto newest = QVersionNumber::fromString(version).normalized();
    if (!stableTag.match(tag).hasMatch() || newest.isNull() ||
        release.value(QStringLiteral("draft")) != QJsonValue(false) ||
        release.value(QStringLiteral("prerelease")) != QJsonValue(false)) {
      if (manual)
        Q_EMIT notice(tr("The release repository did not return a stable Deskflow Wired version."));
      return;
    }
    if (newest <= QVersionNumber::fromString(QString::fromLatin1(kVersion)).normalized()) {
      if (manual)
        Q_EMIT notice(tr("Deskflow Wired is up to date."));
      return;
    }

    const auto releaseBase = QStringLiteral("https://github.com/%1/releases/").arg(repo);
    m_release = {};
    m_release.page = QUrl(releaseBase + QStringLiteral("tag/") + tag);
#ifdef Q_OS_WIN
    if (!Settings::isPortableMode()) {
      const auto fileName =
          QStringLiteral("deskflow-wired-%1-win-%2.msi").arg(version, QString::fromLatin1(kBuildArchitecture));
      const auto installer = releaseBase + QStringLiteral("download/%1/%2").arg(tag, fileName);
      static const QRegularExpression checksum(QStringLiteral(R"(^sha256:([0-9a-fA-F]{64})$)"));
      const auto assets = release.value(QStringLiteral("assets")).toArray();
      for (const auto &value : assets) {
        const auto asset = value.toObject();
        const auto size = asset.value(QStringLiteral("size")).toInteger();
        const auto digest = checksum.match(asset.value(QStringLiteral("digest")).toString());
        if (asset.value(QStringLiteral("name")).toString() == fileName &&
            asset.value(QStringLiteral("browser_download_url")).toString() == installer &&
            asset.value(QStringLiteral("state")).toString() == QStringLiteral("uploaded") && digest.hasMatch() &&
            size > 0 && size <= kInstallerLimit) {
          m_release.installer = QUrl(installer);
          m_release.fileName = fileName;
          m_release.sha256 = QByteArray::fromHex(digest.captured(1).toLatin1());
          m_release.size = size;
          break;
        }
      }
    }
#endif
    Q_EMIT updateFound(version);
  });
}

void VersionChecker::installLatest()
{
  if (m_downloading || m_release.page.isEmpty())
    return;
  const auto release = m_release;
  if (release.installer.isEmpty()) {
    QDesktopServices::openUrl(release.page);
    return;
  }

  struct Download
  {
    QTemporaryDir directory;
    QFile file;
    QCryptographicHash hash{QCryptographicHash::Sha256};
  };
  auto download = std::make_shared<Download>();
  if (!download->directory.isValid()) {
    Q_EMIT notice(tr("Could not create the update download directory."));
    return;
  }
  download->file.setFileName(download->directory.filePath(release.fileName));
  if (!download->file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    Q_EMIT notice(tr("Could not write the update installer."));
    return;
  }

  m_downloading = true;
  Q_EMIT notice(tr("Downloading the Deskflow Wired update…"));
  auto request = updateRequest(release.installer);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
  auto *reply = m_network->get(request);
  reply->setReadBufferSize(128 * 1024);
  connect(reply, &QNetworkReply::redirected, this, [reply](const QUrl &target) {
    const auto host = target.host();
    if (target.scheme() == QStringLiteral("https") && target.userInfo().isEmpty() && target.port(443) == 443 &&
        (host == QStringLiteral("github.com") || host == QStringLiteral("release-assets.githubusercontent.com") ||
         host == QStringLiteral("objects.githubusercontent.com")))
      Q_EMIT reply->redirectAllowed();
    else
      reply->abort();
  });
  connect(reply, &QIODevice::readyRead, this, [reply, download, release] {
    const auto data = reply->readAll();
    if (download->file.pos() + data.size() > release.size || download->file.write(data) != data.size()) {
      reply->abort();
      return;
    }
    download->hash.addData(data);
  });
  connect(reply, &QNetworkReply::finished, this, [this, reply, download, release] {
    reply->deleteLater();
    m_downloading = false;
    const auto written = download->file.pos();
    const auto flushed = download->file.flush();
    download->file.close();
    if (reply->error() != QNetworkReply::NoError || !flushed || written != release.size ||
        download->hash.result() != release.sha256) {
      Q_EMIT notice(tr("The update installer could not be downloaded and verified."));
      return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(download->file.fileName()))) {
      Q_EMIT notice(tr("Could not start the verified update installer."));
      return;
    }
    download->directory.setAutoRemove(false);
    Q_EMIT notice(tr("The update installer was opened."));
  });
}

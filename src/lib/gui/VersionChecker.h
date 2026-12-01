/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QTimer>
#include <QUrl>

class QNetworkAccessManager;

class VersionChecker : public QObject
{
  Q_OBJECT
public:
  explicit VersionChecker(QObject *parent = nullptr);
  void setAutomaticChecks(bool enabled);
  void checkLatest(bool manual = false);
  void installLatest();

Q_SIGNALS:
  void updateFound(const QString &version);
  void notice(const QString &message);

private:
  struct Release
  {
    QUrl page;
    QUrl installer;
    QString fileName;
    QByteArray sha256;
    qint64 size = 0;
  };

  QNetworkAccessManager *m_network;
  QTimer m_timer;
  Release m_release;
  bool m_checking = false;
  bool m_manualCheck = false;
  bool m_downloading = false;
};

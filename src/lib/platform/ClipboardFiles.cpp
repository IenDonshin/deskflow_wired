/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/ClipboardFiles.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QUuid>
#include <QtEndian>

namespace deskflow::clipboard_files {
namespace {

constexpr auto kMagic = "DFWF1";
constexpr auto kMaxEntries = 4096;
constexpr auto kMaxPathBytes = 4096;
constexpr auto kMaxDepth = 32;

bool validPath(const QString &path)
{
  static const QRegularExpression invalid{QStringLiteral(R"([\\:\x00-\x1f<>"|?*])")};
  static const QRegularExpression reserved{
      QStringLiteral(R"(^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])($|\.))"), QRegularExpression::CaseInsensitiveOption
  };
  const auto parts = path.split(u'/');
  if (parts.size() > kMaxDepth || path.contains(invalid))
    return false;
  for (const auto &part : parts) {
    if (part.isEmpty() || part.endsWith(u'.') || part.endsWith(u' ') || part.contains(reserved))
      return false;
  }
  return true;
}

void appendUInt(std::string &output, quint32 value)
{
  const auto encoded = qToBigEndian(value);
  output.append(reinterpret_cast<const char *>(&encoded), sizeof(encoded));
}

bool packEntry(const QFileInfo &info, const QString &path, std::string &output, QSet<QString> &seen)
{
  if (!validPath(path) || info.isSymLink() || info.isJunction() || !info.isReadable() || seen.size() >= kMaxEntries)
    return false;
  const auto folded = path.toCaseFolded();
  if (seen.contains(folded))
    return false;
  seen.insert(folded);
  const auto name = path.toUtf8();
  if (name.size() > kMaxPathBytes || output.size() + 9 + name.size() > kMaxBytes)
    return false;
  if (!info.isDir() && !info.isFile())
    return false;

  QByteArray content;
  if (info.isFile()) {
    const auto available = static_cast<qint64>(kMaxBytes - output.size() - 9 - name.size());
    if (info.size() < 0 || info.size() > available)
      return false;
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
      return false;
    content = file.read(available + 1);
    if (file.error() != QFileDevice::NoError || content.size() > available || !file.atEnd())
      return false;
  }

  output.push_back(info.isDir() ? 'D' : 'F');
  appendUInt(output, static_cast<quint32>(name.size()));
  appendUInt(output, static_cast<quint32>(content.size()));
  output.append(name.constData(), name.size());
  output.append(content.constData(), content.size());

  if (info.isDir()) {
    const auto children = QDir(info.absoluteFilePath())
                              .entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for (const auto &child : children) {
      if (!packEntry(child, path + u'/' + child.fileName(), output, seen))
        return false;
    }
  }
  return true;
}

struct Entry
{
  QString path;
  std::string_view contents;
  bool directory;
};

QList<Entry> readEntries(std::string_view data)
{
  if (data.size() > kMaxBytes || !data.starts_with(kMagic))
    return {};
  data.remove_prefix(std::char_traits<char>::length(kMagic));
  QList<Entry> entries;
  QHash<QString, QString> directories;
  QSet<QString> paths;
  while (!data.empty()) {
    if (data.size() < 9 || entries.size() >= kMaxEntries)
      return {};
    const char type = data[0];
    const auto nameSize = qFromBigEndian<quint32>(data.data() + 1);
    const auto contentSize = qFromBigEndian<quint32>(data.data() + 5);
    data.remove_prefix(9);
    if ((type != 'F' && type != 'D') || (type == 'D' && contentSize != 0) || nameSize == 0 ||
        nameSize > kMaxPathBytes || nameSize > data.size() || contentSize > data.size() - nameSize)
      return {};
    const auto rawPath = QByteArrayView(data.data(), nameSize);
    const auto path = QString::fromUtf8(rawPath);
    const auto key = path.toCaseFolded();
    if (path.toUtf8() != rawPath || !validPath(path) || paths.contains(key))
      return {};
    const auto separator = path.lastIndexOf(u'/');
    if (separator >= 0) {
      const auto parent = path.left(separator);
      if (directories.value(parent.toCaseFolded()) != parent)
        return {};
    }
    if (type == 'D')
      directories.insert(key, path);
    paths.insert(key);
    entries.append({path, data.substr(nameSize, contentSize), type == 'D'});
    data.remove_prefix(nameSize + contentSize);
  }
  return entries;
}

} // namespace

std::string pack(const QStringList &paths)
{
  if (paths.isEmpty() || paths.size() > kMaxEntries)
    return {};
  std::string output(kMagic);
  QSet<QString> seen;
  for (const auto &path : paths) {
    const QFileInfo info(path);
    if (!info.isAbsolute() || !packEntry(info, info.fileName(), output, seen))
      return {};
  }
  return output;
}

QStringList stage(std::string_view data, const QString &directory)
{
  const auto entries = readEntries(data);
  if (entries.isEmpty())
    return {};
  auto cachePath = directory;
  if (cachePath.isEmpty()) {
    cachePath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cachePath.isEmpty())
      return {};
    cachePath += QStringLiteral("/clipboard-files");
  }
  if (!QDir().mkpath(cachePath))
    return {};
  QDir cache(cachePath);
  const auto hash = QString::fromLatin1(
      QCryptographicHash::hash(QByteArrayView(data.data(), data.size()), QCryptographicHash::Sha256).toHex()
  );
  const auto finalPath = cache.filePath(hash);
  if (QFileInfo(finalPath).isSymLink() || QFileInfo(finalPath).isJunction())
    return {};
  if (!QFileInfo(finalPath).isDir()) {
    // Only remove old directories created by this transfer format.
    static const QRegularExpression bundleName{QStringLiteral("^[0-9a-f]{64}$")};
    for (const auto &entry : cache.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
      if (!entry.isJunction() && bundleName.match(entry.fileName()).hasMatch() &&
          entry.lastModified().secsTo(QDateTime::currentDateTime()) > 86400)
        QDir(entry.absoluteFilePath()).removeRecursively();
    }

#ifdef Q_OS_WIN
    // QTemporaryDir builds its ACL from the process token. A SYSTEM core can
    // be copying as the desktop user, so inherit that user's cache ACL.
    const auto temporaryName = QStringLiteral(".receiving-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!cache.mkdir(temporaryName))
      return {};
    const QDir staging(cache.filePath(temporaryName));
    const auto cleanup = qScopeGuard([&staging] { QDir(staging).removeRecursively(); });
#else
    QTemporaryDir temporary(cache.filePath(QStringLiteral(".receiving-XXXXXX")));
    if (!temporary.isValid())
      return {};
    const QDir staging(temporary.path());
#endif
    for (const auto &entry : entries) {
      if (entry.directory) {
        if (!staging.mkdir(entry.path))
          return {};
        continue;
      }
      QFile output(staging.filePath(entry.path));
      if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
          output.write(entry.contents.data(), entry.contents.size()) != static_cast<qint64>(entry.contents.size()) ||
          !output.flush())
        return {};
    }
    if (!cache.rename(staging.dirName(), hash) &&
        (!QFileInfo(finalPath).isDir() || QFileInfo(finalPath).isSymLink() || QFileInfo(finalPath).isJunction()))
      return {};
  }

  QStringList roots;
  const QDir finalDirectory(finalPath);
  for (const auto &entry : entries) {
    if (!entry.path.contains(u'/')) {
      const auto root = finalDirectory.filePath(entry.path);
      if (!QFileInfo::exists(root))
        return {};
      roots.append(root);
    }
  }
  return roots;
}

std::string fromMime(QByteArrayView data)
{
  constexpr auto kMaxUriBytes = 2 * 1024 * 1024;
  if (data.size() > kMaxUriBytes)
    return {};
  QStringList paths;
  for (const auto &line : data.toByteArray().split('\n')) {
    const auto encoded = line.endsWith('\r') ? line.chopped(1) : line;
    if (encoded.isEmpty() || encoded == "copy" || encoded == "cut" || encoded.startsWith('#'))
      continue;
    const auto url = QUrl::fromEncoded(encoded, QUrl::StrictMode);
    if (!url.isValid() || !url.isLocalFile() || (!url.host().isEmpty() && url.host() != QStringLiteral("localhost")))
      return {};
    paths.append(url.toLocalFile());
  }
  return pack(paths);
}

std::string toMime(std::string_view data, bool gnome)
{
  const auto paths = stage(data);
  if (paths.isEmpty())
    return {};
  QByteArray mime;
  if (gnome)
    mime = "copy\n";
  for (const auto &path : paths) {
    mime += QUrl::fromLocalFile(path).toEncoded();
    mime += gnome ? "\n" : "\r\n";
  }
  return mime.toStdString();
}

} // namespace deskflow::clipboard_files

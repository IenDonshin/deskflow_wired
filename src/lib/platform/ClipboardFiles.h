/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QByteArrayView>
#include <QStringList>

#include <string>
#include <string_view>

namespace deskflow::clipboard_files {

inline constexpr auto kGnomeMime = "x-special/gnome-copied-files";
inline constexpr auto kUriMime = "text/uri-list";
inline constexpr auto kMaxBytes = 64 * 1024 * 1024;

// Empty results indicate that the selection could not be copied completely.
std::string pack(const QStringList &paths);
QStringList stage(std::string_view data, const QString &directory = {});
std::string fromMime(QByteArrayView data);
std::string toMime(std::string_view data, bool gnome);

} // namespace deskflow::clipboard_files

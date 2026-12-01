/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2002 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/MSWindowsClipboard.h"

#include "base/Log.h"
#include "platform/ClipboardFiles.h"
#include "platform/MSWindowsClipboardBitmapConverter.h"
#include "platform/MSWindowsClipboardFacade.h"
#include "platform/MSWindowsClipboardHTMLConverter.h"
#include "platform/MSWindowsClipboardUTF16Converter.h"
#include "platform/MSWindowsHandle.h"

#include <QCoreApplication>
#include <QDir>
#include <QScopeGuard>
#include <Wtsapi32.h>
#include <cstring>
#include <shellapi.h>
#include <shlobj.h>

namespace {

class ClipboardFileUser
{
public:
  ClipboardFileUser()
  {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
      LOG_WARN("could not open clipboard process token (%lu)", GetLastError());
      return;
    }
    const MSWindowsHandle processToken(token);
    struct
    {
      TOKEN_USER user;
      BYTE sid[SECURITY_MAX_SID_SIZE];
    } info{};
    DWORD size = 0;
    if (!GetTokenInformation(processToken.get(), TokenUser, &info, sizeof(info), &size)) {
      LOG_WARN("could not identify clipboard process user (%lu)", GetLastError());
      return;
    }

    if (!IsWellKnownSid(info.user.User.Sid, WinLocalSystemSid)) {
      m_ready = true;
      return;
    }

    // The service puts a SYSTEM core in the interactive session. File copies
    // must use that session's account for both file access and the paste cache.
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || !WTSQueryUserToken(session, &token)) {
      LOG_WARN("could not get clipboard desktop user token (%lu)", GetLastError());
      return;
    }
    const MSWindowsHandle desktopToken(token);
    PWSTR localAppData = nullptr;
    const HRESULT status =
        SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, desktopToken.get(), &localAppData);
    const auto freePath = qScopeGuard([localAppData] { CoTaskMemFree(localAppData); });
    if (FAILED(status) || !localAppData) {
      LOG_WARN("could not locate clipboard desktop user cache (0x%lx)", static_cast<unsigned long>(status));
      return;
    }

    m_directory = QDir(QString::fromWCharArray(localAppData))
                      .filePath(QCoreApplication::applicationName() + QStringLiteral("/cache/clipboard-files"));
    m_impersonating = ImpersonateLoggedOnUser(desktopToken.get());
    if (!m_impersonating)
      LOG_WARN("could not impersonate clipboard desktop user (%lu)", GetLastError());
    m_ready = m_impersonating;
  }

  ClipboardFileUser(const ClipboardFileUser &) = delete;
  ClipboardFileUser &operator=(const ClipboardFileUser &) = delete;

  ~ClipboardFileUser()
  {
    if (m_impersonating && !RevertToSelf())
      qFatal("could not revert clipboard file impersonation");
  }

  bool ready() const
  {
    return m_ready;
  }
  const QString &directory() const
  {
    return m_directory;
  }

private:
  QString m_directory;
  bool m_impersonating = false;
  bool m_ready = false;
};

class FileDropConverter final : public IMSWindowsClipboardConverter
{
public:
  IClipboard::Format getFormat() const override
  {
    return IClipboard::Format::Files;
  }

  UINT getWin32Format() const override
  {
    return CF_HDROP;
  }

  HANDLE fromIClipboard(const std::string &data) const override
  {
    QStringList paths;
    {
      const ClipboardFileUser user;
      if (!user.ready())
        return nullptr;
      paths = deskflow::clipboard_files::stage(data, user.directory());
    }
    if (paths.isEmpty()) {
      LOG_WARN("could not stage the received clipboard files");
      return nullptr;
    }
    std::wstring names;
    for (const auto &path : paths) {
      names += QDir::toNativeSeparators(path).toStdWString();
      names.push_back(L'\0');
    }
    names.push_back(L'\0');
    const auto size = names.size() * sizeof(wchar_t);
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(DROPFILES) + size);
    if (!memory)
      return nullptr;
    auto *destination = static_cast<char *>(GlobalLock(memory));
    if (!destination) {
      GlobalFree(memory);
      return nullptr;
    }
    DROPFILES header{};
    header.pFiles = sizeof(header);
    header.fWide = TRUE;
    std::memcpy(destination, &header, sizeof(header));
    std::memcpy(destination + sizeof(header), names.data(), size);
    GlobalUnlock(memory);
    return memory;
  }

  std::string toIClipboard(HANDLE data) const override
  {
    const auto drop = static_cast<HDROP>(data);
    const auto count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
    if (count == 0 || count > 4096) {
      LOG_WARN("invalid Windows clipboard file count (%u)", count);
      return {};
    }
    QStringList paths;
    for (UINT i = 0; i < count; ++i) {
      const auto length = DragQueryFileW(drop, i, nullptr, 0);
      if (length == 0 || length > 32767)
        return {};
      std::wstring path(length + 1, L'\0');
      if (DragQueryFileW(drop, i, path.data(), length + 1) != length)
        return {};
      paths.append(QString::fromWCharArray(path.data(), length));
    }
    const ClipboardFileUser user;
    if (!user.ready())
      return {};
    auto packed = deskflow::clipboard_files::pack(paths);
    if (packed.empty())
      LOG_WARN("could not package the selected clipboard files");
    else
      LOG_DEBUG("packed %zu bytes of Windows clipboard files", packed.size());
    return packed;
  }
};

} // namespace

//
// MSWindowsClipboard
//

UINT MSWindowsClipboard::s_ownershipFormat = 0;

MSWindowsClipboard::MSWindowsClipboard(HWND window)
    : m_window(window),
      m_time(0),
      m_facade(new MSWindowsClipboardFacade()),
      m_deleteFacade(true)
{
  // add converters, most desired first
  m_converters.push_back(new MSWindowsClipboardUTF16Converter);
  m_converters.push_back(new MSWindowsClipboardBitmapConverter);
  m_converters.push_back(new MSWindowsClipboardHTMLConverter);
  m_converters.push_back(new FileDropConverter);
}

MSWindowsClipboard::~MSWindowsClipboard()
{
  clearConverters();

  // dependency injection causes confusion over ownership, so we need
  // logic to decide whether or not we delete the facade. there must
  // be a more elegant way of doing this.
  if (m_deleteFacade)
    delete m_facade;
}

void MSWindowsClipboard::setFacade(IMSWindowsClipboardFacade &facade)
{
  delete m_facade;
  m_facade = &facade;
  m_deleteFacade = false;
}

bool MSWindowsClipboard::emptyUnowned()
{
  LOG_DEBUG("empty clipboard");

  // empty the clipboard (and take ownership)
  if (!EmptyClipboard()) {
    // unable to cause this in integ tests, but this error has never
    // actually been reported by users.
    LOG_WARN("failed to grab clipboard");
    return false;
  }

  return true;
}

bool MSWindowsClipboard::empty()
{
  if (!emptyUnowned()) {
    return false;
  }

  // mark clipboard as being owned by deskflow
  HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 1);
  if (nullptr == SetClipboardData(getOwnershipFormat(), data)) {
    LOG_WARN("failed to set clipboard data");
    GlobalFree(data);
    return false;
  }

  return true;
}

void MSWindowsClipboard::add(Format format, const std::string &data)
{
  // exit early if there is no data to prevent spurious "failed to convert clipboard data" errors
  if (data.empty()) {
    LOG_DEBUG("not adding 0 bytes to clipboard format: %d", format);
    return;
  }
  bool isSucceeded = false;
  // convert data to win32 form
  for (ConverterList::const_iterator index = m_converters.begin(); index != m_converters.end(); ++index) {
    IMSWindowsClipboardConverter *converter = *index;

    // skip converters for other formats
    if (converter->getFormat() == format) {
      HANDLE win32Data = converter->fromIClipboard(data);
      if (win32Data != nullptr) {
        LOG_DEBUG("add %d bytes to clipboard format: %d", data.size(), format);
        m_facade->write(win32Data, converter->getWin32Format());
        isSucceeded = true;
        break;
      } else {
        LOG_DEBUG("failed to convert clipboard data to platform format");
      }
    }
  }

  if (!isSucceeded) {
    LOG_DEBUG("missed clipboard data convert for format: %d", format);
  }
}

bool MSWindowsClipboard::open(Time time) const
{
  LOG_DEBUG("open clipboard");

  // The clipboard is a global mutex on Windows. We aren't always going to
  // get the lock on the first try, so try a few times before giving up.
  // Based on Chromium's ScopedClipboard::Acquire() retry loop.
  static const int kMaxRetries = 5;
  static const int kRetryDelayMs = 5;

  for (int i = 0; i < kMaxRetries; ++i) {
    if (OpenClipboard(m_window)) {
      std::scoped_lock lock{m_mutex};
      m_time = time;
      return true;
    }

    if (i < kMaxRetries - 1) {
      LOG_DEBUG("failed to open clipboard (attempt %d/%d, error=%d), retrying", i + 1, kMaxRetries, GetLastError());
      Sleep(kRetryDelayMs);
    }
  }

  LOG_WARN("failed to open clipboard after %d attempts: %d", kMaxRetries, GetLastError());
  return false;
}

void MSWindowsClipboard::close() const
{
  LOG_DEBUG("close clipboard");
  CloseClipboard();
}

IClipboard::Time MSWindowsClipboard::getTime() const
{
  std::scoped_lock lock{m_mutex};
  return m_time;
}

bool MSWindowsClipboard::has(Format format) const
{
  for (ConverterList::const_iterator index = m_converters.begin(); index != m_converters.end(); ++index) {
    IMSWindowsClipboardConverter *converter = *index;
    if (converter->getFormat() == format) {
      if (IsClipboardFormatAvailable(converter->getWin32Format())) {
        return true;
      }
    }
  }
  return false;
}

std::string MSWindowsClipboard::get(Format format) const
{
  // find the converter for the first clipboard format we can handle
  IMSWindowsClipboardConverter *converter = nullptr;
  for (ConverterList::const_iterator index = m_converters.begin(); index != m_converters.end(); ++index) {

    converter = *index;
    if (converter->getFormat() == format) {
      break;
    }
    converter = nullptr;
  }

  // if no converter then we don't recognize any formats
  if (converter == nullptr) {
    LOG_WARN("no converter for format %d", format);
    return std::string();
  }

  // get a handle to the clipboard data
  HANDLE win32Data = GetClipboardData(converter->getWin32Format());
  if (win32Data == nullptr) {
    if (format == Format::Files)
      LOG_WARN("could not read Windows clipboard file list (%lu)", GetLastError());
    // nb: can't cause this using integ tests; this is only caused when
    // the selected converter returns an invalid format -- which you
    // cannot cause using public functions.
    return std::string();
  }

  // convert
  return converter->toIClipboard(win32Data);
}

void MSWindowsClipboard::clearConverters()
{
  for (ConverterList::iterator index = m_converters.begin(); index != m_converters.end(); ++index) {
    delete *index;
  }
  m_converters.clear();
}

bool MSWindowsClipboard::isOwnedByDeskflow()
{
  // create ownership format if we haven't yet
  if (s_ownershipFormat == 0) {
    s_ownershipFormat = RegisterClipboardFormat(TEXT("Deskflow Ownership"));
  }
  return (IsClipboardFormatAvailable(getOwnershipFormat()) != 0);
}

UINT MSWindowsClipboard::getOwnershipFormat()
{
  // create ownership format if we haven't yet
  if (s_ownershipFormat == 0) {
    s_ownershipFormat = RegisterClipboardFormat(TEXT("Deskflow Ownership"));
  }

  // return the format
  return s_ownershipFormat;
}

/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "gui/core/WiredDiscovery.h"

namespace deskflow::gui {

bool openWiredSsh(const QHostAddress &localAddress, const WiredDiscovery::Peer &peer);

} // namespace deskflow::gui

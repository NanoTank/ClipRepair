// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cliprepair/version.hpp>

namespace cliprepair {

std::string_view version() noexcept
{
    return CLIPREPAIR_VERSION;
}

} // namespace cliprepair

// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <iosfwd>

int detect_command(int argc, char* argv[]);
void print_detection_help(std::ostream&);

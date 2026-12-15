// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cliprepair/version.hpp>

int main(int argc, char* argv[])
{
    return argc == 2 && cliprepair::version() == argv[1] ? 0 : 1;
}

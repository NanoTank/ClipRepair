// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "decode.hpp"

#include <sys/stat.h>

namespace cliprepair {

class SourceFile {
public:
    explicit SourceFile(const std::filesystem::path&);
    ~SourceFile();
    SourceFile(const SourceFile&) = delete;
    SourceFile& operator=(const SourceFile&) = delete;

    [[nodiscard]] std::string digest() const;
    void verify_stable() const;
    AVIOContext* io() const { return context; }
    int descriptor() const { return fd; }
    std::uintmax_t size() const { return initial.st_size; }

private:
    static int read(void*, std::uint8_t*, int);
    static std::int64_t seek(void*, std::int64_t, int);
    const std::filesystem::path path;
    int fd = -1;
    struct stat initial{};
    AVIOContext* context = nullptr;
};

}

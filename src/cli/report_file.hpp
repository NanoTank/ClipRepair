// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <unistd.h>

namespace cliprepair::cli {

class ReportFile {
public:
    explicit ReportFile(const std::filesystem::path& destination) : destination(destination)
    {
        std::error_code error;
        const auto status = std::filesystem::symlink_status(destination, error);
        if (status.type() != std::filesystem::file_type::not_found || destination.filename().empty()) {
            throw std::runtime_error("Report destination already exists or is inaccessible.");
        }
        auto name = (destination.parent_path() / ".cliprepair-XXXXXX").string();
        const int file = mkstemp(name.data());
        if (file < 0) {
            throw std::runtime_error("Cannot create a temporary report file.");
        }
        close(file);
        temporary = std::move(name);
    }

    ReportFile(const ReportFile&) = delete;
    ReportFile& operator=(const ReportFile&) = delete;

    ~ReportFile()
    {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        std::filesystem::remove(scratch, ignored);
    }

    template<class Serialize>
    void write(Serialize serialize) const
    {
        std::ofstream output(temporary, std::ios::binary);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        serialize(output);
        output.close();
    }

    void publish() const
    {
        // A hard link publishes a complete file and fails atomically if the target exists.
        std::error_code error;
        std::filesystem::create_hard_link(temporary, destination, error);
        if (error) {
            throw std::runtime_error("Cannot publish report at its destination.");
        }
    }

private:
    std::filesystem::path destination;
    std::filesystem::path scratch, temporary;
};

} // namespace cliprepair::cli

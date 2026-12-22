// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "source_file.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <memory>
#include <stdexcept>

#include <fcntl.h>
#include <openssl/evp.h>
#include <unistd.h>

namespace cliprepair {
namespace {

bool equal_timespec(timespec a, timespec b)
{
    return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
}

bool same_file(const struct stat& a, const struct stat& b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
        equal_timespec(a.st_mtim, b.st_mtim) && equal_timespec(a.st_ctim, b.st_ctim);
}

}

SourceFile::SourceFile(const std::filesystem::path& input) : path(std::filesystem::absolute(input))
{
    fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0 || fstat(fd, &initial) < 0 || !S_ISREG(initial.st_mode) || initial.st_size < 1) {
        if (fd >= 0)
            close(fd);
        throw std::runtime_error("Input must be a nonempty local regular file.");
    }
    constexpr int size = 64 * 1024;
    auto* buffer = static_cast<std::uint8_t*>(av_malloc(size));
    if (buffer)
        context = avio_alloc_context(buffer, size, 0, this, read, nullptr, seek);
    if (!context) {
        av_free(buffer);
        close(fd);
        throw std::bad_alloc();
    }
}

SourceFile::~SourceFile()
{
    av_freep(&context->buffer);
    avio_context_free(&context);
    close(fd);
}

int SourceFile::read(void* opaque, std::uint8_t* buffer, int size)
{
    const auto& file = *static_cast<const SourceFile*>(opaque);
    ssize_t count;
    do { count = ::read(file.fd, buffer, size); } while (count < 0 && errno == EINTR);
    return count < 0 ? AVERROR(errno) : (count == 0 ? AVERROR_EOF : static_cast<int>(count));
}

std::int64_t SourceFile::seek(void* opaque, std::int64_t offset, int mode)
{
    const auto& file = *static_cast<const SourceFile*>(opaque);
    if (mode == AVSEEK_SIZE)
        return file.initial.st_size;
    const auto position = lseek(file.fd, offset, mode & ~AVSEEK_FORCE);
    return position < 0 ? AVERROR(errno) : position;
}

void SourceFile::verify_stable() const
{
    struct stat opened{}, named{};
    if (fstat(fd, &opened) < 0 || stat(path.c_str(), &named) < 0 ||
        !same_file(initial, opened) || !same_file(initial, named))
        throw std::runtime_error("Source changed during analysis.");
}

std::string SourceFile::digest() const
{
    verify_stable();
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!hash || EVP_DigestInit_ex(hash.get(), EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("Cannot initialize SHA-256.");
    std::array<unsigned char, 256 * 1024> buffer;
    for (off_t offset = 0; offset < initial.st_size;) {
        const auto limit = std::min<off_t>(buffer.size(), initial.st_size - offset);
        const auto count = pread(fd, buffer.data(), limit, offset);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0 || EVP_DigestUpdate(hash.get(), buffer.data(), count) != 1)
            throw std::runtime_error("Cannot hash the complete source file.");
        offset += count;
    }
    unsigned char bytes[32];
    unsigned length = 0;
    if (EVP_DigestFinal_ex(hash.get(), bytes, &length) != 1 || length != sizeof(bytes))
        throw std::runtime_error("Cannot finish SHA-256.");
    verify_stable();
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(2 * length);
    for (const auto byte : bytes) {
        result += hex[byte / 16];
        result += hex[byte % 16];
    }
    return result;
}

}

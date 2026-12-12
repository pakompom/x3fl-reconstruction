#include "file_commands.hpp"

#include "save/stream.hpp"
#include "story/native/native_commands.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <limits>
#include <zlib.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
#include <unistd.h>
#endif

namespace x3::story {
namespace {
namespace fs = std::filesystem;
using View = std::string_view;
using Int = std::int32_t;

Int narrow(std::uint64_t n) {
    return std::bit_cast<Int>(static_cast<std::uint32_t>(n));
}

// S_MakeConfigDirectory. Linux 0x08161ae0 | Windows 0x004ec190
bool makeDirectory(const fs::path& path) {
#ifdef _WIN32
    return _wmkdir(path.c_str()) == 0;
#else
    return mkdir(path.c_str(), 0700) == 0;
#endif
}

std::FILE* openFile(const fs::path& path, std::string mode) {
#ifdef _WIN32
    return _wfopen(path.c_str(), std::wstring(mode.begin(), mode.end()).c_str());
#else
    return std::fopen(path.c_str(), mode.c_str());
#endif
}

// XF_gzOpen and XF_Write. Linux 0x080dc1c0, 0x080dc4f0 | Windows 0x00506b60, 0x00506da0
bool writeGzip(std::FILE* file, View text) {
    // The shipped Win32 zlib and current UCRT builds have separate descriptor tables.
    // Let zlib produce gzip bytes while the CRT that opened the wide path owns all file I/O.
    z_stream stream{};
    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) !=
        Z_OK) {
        return false;
    }
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(text.data()));
    stream.avail_in = static_cast<uInt>(text.size());
    std::array<Bytef, 16384> buffer;
    bool complete = false;
    for (;;) {
        stream.next_out = buffer.data();
        stream.avail_out = static_cast<uInt>(buffer.size());
        auto status = deflate(&stream, Z_FINISH);
        auto size = buffer.size() - stream.avail_out;
        if (std::fwrite(buffer.data(), 1, size, file) != size) {
            break;
        }
        if (status == Z_STREAM_END) {
            complete = true;
            break;
        }
        if (status != Z_OK) {
            break;
        }
    }
    deflateEnd(&stream);
    return complete;
}

// SE_WriteFile. Linux 0x080b5960 | Windows 0x004c89e0
Int writeFile(const fs::path& path, View text, bool compressed) {
    if (text.size() > std::numeric_limits<unsigned>::max()) {
        return 0;
    }
    auto* file = openFile(path, "wb");
    if (!file) {
        return 0;
    }
    // ORIGINAL_BUG: XF_Write returns a byte count for gzip and an item count for stdio.
    // SE_WriteFile tests for exactly one in both cases, even though the gzip file was written.
    bool oneItem = compressed ? writeGzip(file, text) && text.size() == 1
                              : std::fwrite(text.data(), text.size(), 1, file) == 1;
    std::fclose(file);
    return oneItem ? narrow(text.size()) : 0;
}

// X_ftime. Linux 0x080d80f0 | Windows 0x00504c30
Int fileTime(const fs::path& path) {
    std::error_code error;
    const auto stamp = fs::last_write_time(path, error);
    if (error) {
        return 0;
    }
    const auto seconds = std::chrono::floor<std::chrono::seconds>(fs::file_time_type::clock::to_sys(stamp));
    return narrow(seconds.time_since_epoch().count());
}

// SB_SaveAllTexts, SB_LoadAllTexts. Linux 0x080aa010, 0x080aa2b0 | Windows 0x004c2a90, 0x004c2f60
bool processCache(const vfs::AssetStore& assets, text::TextDatabase& texts, View name, bool saveCache) {
    const auto path = "tc\\" + std::string(name) + ".txc";
    if (!saveCache) {
        auto file = assets.open(path);
        if (!file) {
            return false;
        }
        save::Reader input([&](auto bytes) { return file->read(bytes); });
        return texts.readCache(input);
    }
    auto* file = openFile(assets.resolvePath(path), "wb");
    if (!file) {
        return false;
    }
    std::unique_ptr<std::FILE, decltype(&std::fclose)> close(file, std::fclose);
    save::Writer output(
        [&](auto bytes) { return std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size(); });
    texts.writeCache(output);
    // ORIGINAL_BUG: Once the cache opens the native command reports success even on a short write.
    return true;
}

} // namespace

// SE_DispatchNativeCommand (SE_FOpen through SE_ChangeDir). Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> FileCommands::dispatch(const Program& p, const vfs::AssetStore& assets,
                                                   text::TextDatabase& texts, std::uint16_t command,
                                                   std::span<const Value> args, const fs::path* userDir) {
    if ((command < SE_FOpen || command > SE_ChangeDir || command == SE_ReadFile) &&
        command != SE_SaveAllTexts && command != SE_LoadAllTexts) {
        return {};
    }
    const auto string = [&](std::size_t i) {
        return i < args.size() ? stringValue(p, args[i]) : std::nullopt;
    };
    const auto location = [&](bool user) -> const fs::path* {
        if (user && !userDir) {
            throw StoryFormatError("story file operation requires a user directory");
        }
        return user ? userDir : nullptr;
    };
    Value result = Int{0};
    auto name = string(0);
    switch (command) {
    case SE_FOpen: { // XF_Open. Linux 0x080dbef0 | Windows 0x00506940
        auto mode = string(1);
        if (!name || !mode || mode->empty() || View("rwa").find(mode->front()) == View::npos) {
            break;
        }
        auto* user = location(nativeInlineWord(args, 2) != 0);
        auto path = assets.resolvePath(*name, user);
        bool catalog = false;
        std::uint32_t offset = 0;
        if (!user && *mode != "w" && *mode != "wb") {
            auto member = assets.locate(*name);
            if (member && member->memberLength) {
                catalog = true;
                path = member->physicalFile;
                offset = member->offset;
            }
        }
        // ORIGINAL_DEVIATION: Retail opens the DAT in the requested mode even though
        // XF_Write rejects catalogue streams. Open it read-only to protect other members.
        File file{std::unique_ptr<std::FILE, Close>(openFile(path, catalog ? "rb" : std::string(*mode))),
                  catalog};
        if (file.stream && (!catalog || vfs::seekPhysical(file.stream.get(), offset, SEEK_SET))) {
            result = handles_.allocateKey(std::move(file));
        }
        break;
    }

    case SE_FClose:
        handles_.remove(nativeInlineWord(args, 0));
        break;

    case SE_FPrintf: {
        auto format = string(1);
        if (!format) {
            break;
        }
        auto formatted = formatTemporaryAssetString(p, *format, args.subspan(2));
        const auto length = std::strlen(formatted.c_str());
        auto* file = handles_.find(nativeInlineWord(args, 0));
        if (file && !file->catalog) {
            result = narrow(std::fwrite(formatted.data(), 1, length, file->stream.get()));
        }
        break;
    }

    case SE_WriteFile: {
        auto contents = string(1);
        if (name && contents) {
            result = writeFile(assets.resolvePath(*name, location(nativeInlineWord(args, 2) != 0)), *contents,
                               nativeInlineWord(args, 3) != 0);
        }
        break;
    }

    case SE_DeleteFile: { // X_RemoveFile. Linux 0x080dcaa0 | Windows 0x00507120
        if (name) {
            auto path = assets.resolvePath(*name, location(nativeInlineWord(args, 1) != 0));
#ifdef _WIN32
            result = Int(_wremove(path.c_str()) == 0);
#else
            // DeleteFile rejects directories, even when empty.
            result = Int(::unlink(path.c_str()) == 0);
#endif
        }
        break;
    }

    case SE_MoveFile: { // X_RenameFile. Linux 0x080dc9f0 | Windows 0x00507030
        auto dest = string(1);
        if (name && dest) {
            auto* user = location(nativeInlineWord(args, 2) != 0);
            auto old = assets.resolvePath(*name, user);
            auto next = assets.resolvePath(*dest, user);
            // TC 0x00512eea and AP 0x005122f6 use MoveFileA. FL 0x0053e7c6 also disallows replacement.
#ifdef _WIN32
            result = Int(_wrename(old.c_str(), next.c_str()) == 0);
#elif defined(__APPLE__)
            result = Int(::renamex_np(old.c_str(), next.c_str(), RENAME_EXCL) == 0);
#elif defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
            // Android supported the syscall before exposing renameat2 in libc.
            result = Int(::syscall(SYS_renameat2, AT_FDCWD, old.c_str(), AT_FDCWD, next.c_str(),
                                   RENAME_NOREPLACE) == 0);
#else
            std::error_code error;
            if (fs::symlink_status(next, error).type() == fs::file_type::not_found) {
                result = Int(std::rename(old.c_str(), next.c_str()) == 0);
            }
#endif
        }
        break;
    }

    case SE_FSize:
        result = name ? assets.fileSize(*name, location(nativeInlineWord(args, 1) != 0)) : -1;
        break;
    case SE_FTime:
        if (name) {
            result = fileTime(assets.resolvePath(*name, location(nativeInlineWord(args, 1) != 0)));
        }
        break;

    case SE_GetDir: { // S_OpenDirectorySearch. Linux 0x08161940 | Windows 0x004ec080
        if (!name) {
            break;
        }
        auto* user = location(nativeInlineWord(args, 2) != 0);
        auto directory = assets.resolvePath(*name, user);
        auto pattern = directory / std::string(string(1).value_or("*"));
        auto names = assets.directoryEntries(pattern.string());
        if (names.empty()) {
            break;
        }
        auto array = makeArray();
        array->elements.reserve(names.size());
        for (auto& entry : names) {
            array->elements.emplace_back(std::move(entry));
        }
        result = std::move(array);
        break;
    }

    case SE_MakeDir:
        if (name) {
            result = Int(makeDirectory(assets.resolvePath(*name, location(true))));
        }
        break;
    case SE_ChangeDir:
        if (name) {
            result = Int(assets.changeDirectory(*name));
        }
        break;
    case SE_SaveAllTexts:
    case SE_LoadAllTexts:
        if (name) {
            result = Int(processCache(assets, texts, *name, command == SE_SaveAllTexts));
        }
        break;
    }
    return nativeReturn(std::move(result));
}

} // namespace x3::story

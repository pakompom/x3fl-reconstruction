#include "asset_store.hpp"

#include "game/profile.hpp"
#include "system/ascii.hpp"
#include "system/native_sort.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>

#ifdef _WIN32
#include <io.h>
#else
#include <glob.h>
#endif

namespace x3::vfs {
namespace fs = std::filesystem;

namespace {

// Linux 0x080ca7d0 | Windows inlined at 0x00504a9b (XF_FindCatalogEntry)
char dosCharacter(char ch) {
    if (ch == '/') {
        return '\\';
    }
    if (ch >= 'a' && ch <= 'z') {
        return static_cast<char>(ch - 'a' + 'A');
    }
    return ch;
}

std::string dosPath(std::string_view path) {
    std::string key(path);
    std::transform(key.begin(), key.end(), key.begin(), dosCharacter);
    return key;
}

// Linux 0x081617a0 | Windows 0x004ebfd0 (S_ResolveUserConfigPath, game-directory branch)
fs::path hostPath(std::string_view path) {
    std::string result(path);
    std::replace(result.begin(), result.end(), '\\', '/');
    return fs::path(result);
}

// Linux 0x080ca770 | Windows inlined at 0x0050b451
std::size_t lastFieldSeparator(std::string_view line) {
    return line.find_last_of(" \t");
}

// Linux 0x08161840, 0x08161940, 0x08161ab0 | Windows 0x004ec080, 0x00506ff0
std::vector<std::string> looseCandidates(const fs::path& pattern) {
    std::vector<std::string> names;
#ifdef _WIN32
    _wfinddata_t entry{};
    const auto handle = _wfindfirst(pattern.c_str(), &entry);
    if (handle != -1) {
        do {
            names.push_back(fs::path(entry.name).string());
        } while (_wfindnext(handle, &entry) == 0);
        _findclose(handle);
    }
#else
    glob_t matches{};
    if (glob(pattern.c_str(), 0, nullptr, &matches) == 0) {
        for (std::size_t i = 0; i < matches.gl_pathc; ++i) {
            names.push_back(fs::path(matches.gl_pathv[i]).filename().string());
        }
    }
    globfree(&matches);
#endif
    return names;
}

// A load can request hundreds of scripts from one directory. POSIX glob enumerates
// the whole directory for every stem, even when only a single file matches.
std::vector<std::string> preferredCandidates(const fs::path& directory, const std::string& stem) {
#ifndef _WIN32
    if (!stem.empty() && stem.front() != '.' && stem.find_first_of("*?[") == stem.npos &&
        directory.native().find_first_of("*?[\\") == std::string::npos) {
        std::error_code ec;
        const auto modified = fs::last_write_time(directory, ec);
        if (!ec) {
            struct Listing {
                fs::path path;
                fs::file_time_type modified;
                std::vector<std::string> names;
            };

            static thread_local Listing last;
            // Windows finds the prefix without regard to case. Keep the spelling on disk
            // so the same loose mod also opens on a case-sensitive filesystem.
            auto less = [](std::string_view a, std::string_view b) {
                return std::ranges::lexicographical_compare(a, b, {}, system::asciiLower, system::asciiLower);
            };
            if (last.path != directory || last.modified != modified) {
                auto names = looseCandidates(directory / "*.*");
                std::stable_sort(names.begin(), names.end(), less);
                last = {directory, modified, std::move(names)};
            }
            auto first = std::lower_bound(last.names.begin(), last.names.end(), stem, less);
            auto end = first;
            while (end != last.names.end() && system::startsIgnoreCase(*end, stem)) {
                ++end;
            }
            return {first, end};
        }
    }
#endif
    return looseCandidates(directory / (stem + "*.*"));
}

// Linux 0x080d8d10 | Windows 0x00504ff0
std::size_t matchingExtension(std::string_view candidate, std::string_view stem,
                              const std::vector<std::string>& extensions) {
    if (candidate.size() <= stem.size() || candidate[stem.size()] != '.' ||
        candidate.substr(0, stem.size()) != stem) {
        return extensions.size();
    }
    const auto it = std::find(extensions.begin(), extensions.end(), candidate.substr(stem.size() + 1));
    return static_cast<std::size_t>(it - extensions.begin());
}

// Extracted from XF_GetAvailableFileInfo, Linux 0x080d8e90 | Windows 0x005050f0
std::vector<std::string> splitExtensions(std::string_view list) {
    std::vector<std::string> extensions;
    for (auto start = list.find_first_not_of(' '); start != list.npos;) {
        auto end = list.find(' ', start);
        extensions.emplace_back(list.substr(start, end - start));
        if (end == list.npos) {
            break;
        }
        start = list.find_first_not_of(' ', end);
    }
    return extensions;
}

AssetLocation looseLocation(const fs::path& root, std::string_view path) {
    return {std::string(path), root / hostPath(path), 0, std::nullopt};
}

} // namespace

// S_ResolveUserConfigPath. Linux 0x081617a0 | Windows 0x004ebfd0
fs::path AssetStore::resolvePath(std::string_view name, const fs::path* user) const {
    auto path = hostPath(name);
    // The user branch constructs "<user>/<argument>" even for a leading slash.
    return user ? *user / path.relative_path() : root_ / path;
}

// S_ChangeDirectory. Linux 0x08161b30 | Windows inlined in 0x004c89e0
bool AssetStore::changeDirectory(std::string_view directory) const {
    std::error_code error;
    auto target = fs::canonical(root_ / fs::path(directory), error);
    if (error || !fs::is_directory(target, error)) {
        return false;
    }
    root_ = std::move(target);
    return true;
}

// X_fsize. Linux 0x080d8030 | Windows 0x00504b60
std::int32_t AssetStore::fileSize(std::string_view name, const fs::path* user) const {
    if (!user) {
        auto member = locate(name);
        if (member && member->memberLength) {
            return static_cast<std::int32_t>(*member->memberLength);
        }
    }
    auto path = resolvePath(name, user);
    std::error_code error;
    if (fs::is_directory(path, error)) {
        return -2;
    }
    auto bytes = fs::file_size(path, error);
    return error || bytes > INT32_MAX ? -1 : static_cast<std::int32_t>(bytes);
}

std::vector<std::string> AssetStore::directoryEntries(std::string_view pattern) const {
    return looseCandidates(root_ / hostPath(pattern));
}

// Linux 0x080ca840 | Windows 0x0050a380 (catalogue mounting in X_InitGeneral)
AssetStore::AssetStore(fs::path assetRoot) : root_(fs::absolute(std::move(assetRoot))) {
    auto mount = [&](const fs::path& directory) {
        // ORIGINAL_BEHAVIOR: A gap ends this series even if higher numbered CATs exist.
        for (int number = 1;; ++number) {
            char filename[24];
            std::snprintf(filename, sizeof filename, "%02d.cat", number);
            if (!loadCatalog(directory / filename)) {
                break;
            }
        }
    };
    mount(root_);
    if (gameEdition() != GameEdition::TC) {
        mount(root_ / gameProfile().prefix);
    }
}

// Linux 0x080cbd60 | Windows 0x0050b6b0 (one selected mod per call)
bool AssetStore::appendMod(std::string_view name) {
    // ORIGINAL_BEHAVIOR: Mounted catalogs can supply the selected mod's index. Its DAT
    // still comes from the mods directory. Numbered startup catalogs use loose indexes.
    const auto path = gamePath("mods/") + std::string(name) + ".cat";
    auto index = readRaw(path);
    if (!index) {
        return false;
    }
    return decodeCatalog(root_ / hostPath(path), {reinterpret_cast<char*>(index->data()), index->size()});
}

// Linux 0x080cb8b0 | Windows 0x0050b070
bool AssetStore::loadCatalog(const fs::path& indexFile) {
    std::ifstream input(indexFile, std::ios::binary | std::ios::ate);
    if (!input) {
        return false;
    }
    const auto length = input.tellg();
    if (length <= 0 || length > INT32_MAX) {
        throw std::runtime_error("Invalid catalogue length: " + indexFile.string());
    }
    system::NativeVector<char, 0> index(static_cast<std::size_t>(length));
    input.seekg(0);
    if (!input.read(index.data(), length)) {
        throw std::runtime_error("Short catalogue: " + indexFile.string());
    }
    return decodeCatalog(indexFile, index);
}

bool AssetStore::decodeCatalog(const fs::path& indexFile, std::span<char> index) {
    std::uint8_t mask = 0xdb;
    for (char& ch : index) {
        ch = static_cast<char>(static_cast<unsigned char>(ch) ^ mask++);
    }

    Catalog catalog;
    // ORIGINAL_BEHAVIOR: The DAT name in line one is ignored. All five FL add-on indexes say "foo.dat".
    auto dataName = indexFile.filename().string();
    if (dataName.size() < 4 || dataName[dataName.size() - 4] != '.') {
        throw std::runtime_error("Invalid catalogue filename: " + indexFile.string());
    }
    dataName[dataName.size() - 3] = 'd';
    catalog.dataFile = (indexFile.parent_path() / dataName).lexically_relative(root_);

    for (char& c : index) {
        if (c == '\r' || c == '\n') {
            c = 0;
        }
    }
    std::string_view decoded(index.data(), index.size());
    auto isStart = [&](std::size_t i) {
        return !index[i - 1] && index[i] && index[i] != ' ' && index[i] != '#';
    };
    std::size_t count = 0;
    for (std::size_t i = 1; i < index.size(); ++i) {
        count += isStart(i);
    }
    if (count > INT16_MAX) {
        throw std::runtime_error("Too many catalogue entries: " + indexFile.string());
    }
    system::NativeVector<std::uint32_t, 0> starts;
    starts.reserve(count);
    for (std::size_t i = 1; i < index.size(); ++i) {
        if (isStart(i)) {
            starts.push_back(static_cast<std::uint32_t>(i));
        }
    }
    auto lineAt = [&](std::uint32_t start) {
        return decoded.substr(start, decoded.find('\0', start) - start);
    };
    std::size_t nameBytes = 0;
    std::uint32_t offset = 0;
    catalog.entries.reserve(count);
    for (auto start : starts) {
        const auto line = lineAt(start);
        auto separator = lastFieldSeparator(line);
        if (separator == line.npos) {
            throw std::runtime_error("Missing member size in " + indexFile.string());
        }
        auto field = line.substr(separator + 1);
        if (field.starts_with('+')) {
            field.remove_prefix(1);
        }
        std::int32_t parsed = 0;
        auto conversion = std::from_chars(field.data(), field.data() + field.size(), parsed);
        if (conversion.ec == std::errc::result_out_of_range) {
            parsed = field.starts_with('-') ? INT32_MIN : INT32_MAX;
        }
        // ORIGINAL_BEHAVIOR: Strtol accepts a signed decimal prefix and the 32-bit cumulative offset wraps.
        auto size = static_cast<std::uint32_t>(parsed);
        catalog.entries.push_back({static_cast<std::uint32_t>(nameBytes), offset, size});
        nameBytes += separator + 1;
        offset += size;
    }
    catalog.names.resize(nameBytes);
    for (std::size_t i = 0; i < count; ++i) {
        auto name = lineAt(starts[i]);
        name = name.substr(0, lastFieldSeparator(name));
        std::transform(name.begin(), name.end(), catalog.names.begin() + catalog.entries[i].nameOffset,
                       dosCharacter);
    }
    // Linux 0x080ca820 | Windows 0x0050a340 (X_CompareCatalogEntryNames)
    system::nativeSort(std::span(catalog.entries), [&](const Entry& a, const Entry& b) {
        return catalog.name(a).compare(catalog.name(b));
    });
    catalogs_.push_back(std::move(catalog));
    return true;
}

// Linux 0x080d7f40, 0x080d7ef0, 0x080d7f00 | Windows 0x00504a40, 0x005049d0, 0x00504a10
std::optional<std::size_t> AssetStore::Catalog::search(std::string_view path, bool prefix) const {
    std::size_t first = 0;
    std::size_t after = entries.size();
    while (first < after) {
        // The Windows CRT picks the lower midpoint. In-place mesh masking makes the choice observable.
        const auto mid = first + (after - first - 1) / 2; // Windows 0x00533c9c
        std::string_view key = name(entries[mid]);
        if (prefix) {
            key = key.substr(0, path.size());
        }
        const int compared = path.compare(key);
        if (compared == 0) {
            return mid;
        }
        if (compared < 0) {
            after = mid;
        } else {
            first = mid + 1;
        }
    }
    return std::nullopt;
}

// Linux 0x08063790 | Windows 0x00486290
void AssetStore::fixModelCatalogs() {
    for (std::size_t current = 0; current < catalogs_.size(); ++current) {
        for (const auto& entry : catalogs_[current].entries) {
            auto name = catalogs_[current].name(entry);
            if (name.size() < 4 || name.compare(name.size() - 4, 3, ".PB") != 0) {
                continue;
            }
            // ORIGINAL_BUG: Every .PB? name masks both older spellings. The last letter
            // is changed in place, without re-sorting, so a later bsearch can miss a key.
            std::string target(name);
            for (std::size_t older = 0; older < current; ++older) {
                auto& catalog = catalogs_[older];
                for (char extension : {'D', 'B'}) {
                    target.back() = extension;
                    if (auto found = catalog.search(target)) {
                        catalog.names[catalog.entries[*found].nameOffset + target.size() - 1] = 'X';
                    }
                }
            }
        }
    }
}

// Linux 0x080d7fb0, 0x080dbef0 | Windows 0x00504af0, 0x00506940
std::optional<AssetLocation> AssetStore::locate(std::string_view path) const {
    auto key = dosPath(path);
    for (auto cat = catalogs_.rbegin(); cat != catalogs_.rend(); ++cat) {
        if (auto index = cat->search(key)) {
            const auto& entry = cat->entries[*index];
            return AssetLocation{std::string(path), root_ / cat->dataFile, entry.offset, entry.size};
        }
    }
    auto file = looseLocation(root_, path);
    std::error_code ec;
    if (fs::exists(file.physicalFile, ec)) {
        return file;
    }
    return std::nullopt;
}

// Linux 0x080d8e90 | Windows 0x005050f0
std::optional<AssetLocation> AssetStore::locatePreferred(std::string_view stem,
                                                         std::string_view extensionList, int languageId,
                                                         const fs::path* looseRoot) const {
    const auto& directory = looseRoot ? *looseRoot : root_;
    auto extensions = splitExtensions(extensionList);
    std::vector<std::string> folded;
    for (const auto& extension : extensions) {
        folded.push_back(dosPath(extension));
    }
    char suffix[24];
    std::snprintf(suffix, sizeof suffix, "-L%03d", languageId);

    struct Match {
        std::size_t rank;
        bool localized = false;
        std::optional<AssetLocation> location;
    };

    const auto host = hostPath(stem);
    const auto folder = directory / host.parent_path();
    const auto consider = [&](Match& best, std::string_view candidate, const std::string& base,
                              const std::string& translated, const Catalog* cat, const Entry* entry,
                              std::string_view looseName = {}) {
        const auto localized = matchingExtension(candidate, translated, folded);
        const bool useLanguage = localized != extensions.size();
        const auto rank = useLanguage ? localized : matchingExtension(candidate, base, folded);
        if (rank == extensions.size() || (best.localized && !useLanguage)) {
            return;
        }
        if (useLanguage == best.localized && rank >= best.rank) {
            return;
        }
        best.rank = rank;
        best.localized = useLanguage;
        std::string path = std::string(stem) + (useLanguage ? suffix : "") + "." + extensions[rank];
        if (entry) {
            best.location = AssetLocation{std::move(path), root_ / cat->dataFile, entry->offset, entry->size};
        } else {
            best.location = AssetLocation{std::move(path), folder / looseName, 0, std::nullopt};
        }
    };

    // ORIGINAL_BEHAVIOR: Extension-aware lookup prefers any matching loose file over every CAT.
    // Within each source the current language beats the generic name, then extension order wins.
    auto leaf = dosPath(host.filename().string());
    auto translated = leaf + suffix;
    Match loose{extensions.size(), false, std::nullopt};
    for (const auto& name : preferredCandidates(folder, host.filename().string())) {
        consider(loose, dosPath(name), leaf, translated, nullptr, nullptr, name);
    }
    if (loose.location || looseRoot) {
        return loose.location;
    }

    auto key = dosPath(stem);
    translated = key + suffix;
    for (auto cat = catalogs_.rbegin(); cat != catalogs_.rend(); ++cat) {
        auto index = cat->search(key, true);
        if (!index) {
            continue;
        }
        Match match{extensions.size(), false, std::nullopt};
        const auto check = [&](std::size_t i) {
            const auto& entry = cat->entries[i];
            consider(match, cat->name(entry), key, translated, &*cat, &entry);
        };
        check(*index);
        for (auto i = *index; i > 0 && cat->name(cat->entries[i - 1]).starts_with(key); --i) {
            check(i - 1);
        }
        for (auto i = *index + 1; i < cat->entries.size() && cat->name(cat->entries[i]).starts_with(key);
             ++i) {
            check(i);
        }
        if (match.location) {
            return match.location;
        }
    }
    return std::nullopt;
}

// Linux 0x080dbef0 | Windows 0x00506940 (read path of XF_Open)
std::optional<AssetInput> AssetStore::open(std::string_view path) const {
    auto file = locate(path);
    return file ? AssetInput::open(*file) : std::nullopt;
}

// Linux 0x080d8170 | Windows 0x00504cd0
std::optional<FileContents> AssetStore::readRaw(std::string_view path) const try {
    auto file = open(path);
    if (!file || !file->seek(0, SeekFrom::End)) {
        return std::nullopt;
    }
    const auto length = file->tell();
    // X_ReadWholeFile checks the signed 32-bit result of X_fsize before allocating.
    if (length <= 0 || length > INT32_MAX || !file->seek(0, SeekFrom::Begin)) {
        return std::nullopt;
    }
    FileContents bytes(static_cast<std::size_t>(length));
    // ORIGINAL_BUG: The whole-file reader returns its zero-filled allocation after a short read.
    file->read(bytes);
    return bytes;
} catch (const std::bad_alloc&) {
    return std::nullopt;
}

// Linux 0x080d82a0 (X_Unpack) | Windows EGOFile_InitFromPath 0x005071f0 specializes away its read branch.
std::optional<FileContents> AssetStore::readPacked(std::string_view path) const {
    auto file = open(path);
    return file ? file->unpack(PackedInput::RequireGzip) : std::nullopt;
}

// Convenience composition of XF_Open and XF_UnpackStream for an exact name.
std::optional<FileContents> AssetStore::read(std::string_view path) const {
    auto file = open(path);
    return file ? file->unpack() : std::nullopt;
}

// Linux 0x080dbe40, 0x080db680 | Windows 0x005068d0, 0x00506380
std::optional<FileContents> AssetStore::readPreferred(std::string_view stem, std::string_view extensions,
                                                      int languageId, const fs::path* looseRoot) const {
    auto location = locatePreferred(stem, extensions, languageId, looseRoot);
    if (location && location->memberLength) {
        // XF_OpenForRead repeats the exact-name bsearch after the extension-aware lookup.
        // A prefix match in a mesh-masked catalogue can subsequently fail to open.
        auto resolved = locate(location->logicalPath);
        if (!resolved || !resolved->memberLength) {
            return std::nullopt;
        }
        location = std::move(resolved);
    }
    if (!location) {
        return std::nullopt;
    }
    auto file = AssetInput::open(*location);
    return file ? file->unpack() : std::nullopt;
}

} // namespace x3::vfs

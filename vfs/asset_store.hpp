#pragma once

#include "../system/native_memory.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace x3fl::vfs {

using Bytes = std::vector<std::uint8_t>;
using FileContents = system::NativeVector<std::uint8_t, 0>;

// Physical DAT positions can exceed a signed 32-bit offset on every target.
bool seekPhysical(std::FILE* file, std::int64_t offset, int origin);

struct AssetLocation {
    std::string logicalPath;
    std::filesystem::path physicalFile;
    std::uint32_t offset = 0;
    std::optional<std::uint32_t> memberLength; // Engaged for a DAT member, including an empty one.
};

enum class SeekFrom { Begin, Current, End };
enum class PackedInput { AllowPlain, RequireGzip };

class AssetInput {
public:
    static std::optional<AssetInput> open(const AssetLocation& location);

    std::size_t read(std::span<std::uint8_t> destination);
    std::size_t readItems(std::span<std::uint8_t> destination, std::size_t itemSize, std::size_t itemCount);
    int getChar();
    bool seek(std::int32_t offset, SeekFrom origin);
    std::int64_t tell() const;
    void enableChecksum(std::uint32_t seed);
    std::uint32_t checksum() const;

    std::optional<FileContents> unpack(PackedInput mode = PackedInput::AllowPlain);

private:
    struct Close {
        void operator()(std::FILE* file) const {
            std::fclose(file);
        }
    };

    AssetInput(std::FILE* file, const AssetLocation& location);

    std::unique_ptr<std::FILE, Close> file_;
    std::uint32_t start_;
    std::optional<std::uint32_t> length_;
    std::int64_t memberPosition_ = 0;
    std::optional<std::uint32_t> checksum_;
};

class AssetStore {
public:
    // assetRoot contains both the base CAT/DAT pairs and the addon2 directory.
    explicit AssetStore(std::filesystem::path assetRoot);
    bool appendMod(std::string_view name);
    void fixModelCatalogs();
    std::vector<std::string> directoryEntries(std::string_view pattern) const;

    const std::filesystem::path& rootPath() const {
        return root_;
    }

    std::int32_t fileSize(std::string_view name, const std::filesystem::path* user = nullptr) const;
    bool changeDirectory(std::string_view directory) const;
    std::filesystem::path resolvePath(std::string_view name,
                                      const std::filesystem::path* user = nullptr) const;

    std::optional<AssetLocation> locate(std::string_view path) const;
    std::optional<AssetLocation> locatePreferred(std::string_view stem, std::string_view extensions,
                                                 int languageId = 44,
                                                 const std::filesystem::path* looseRoot = nullptr) const;
    std::optional<AssetInput> open(std::string_view path) const;
    std::optional<FileContents> readRaw(std::string_view path) const;
    std::optional<FileContents> readPacked(std::string_view path) const;
    std::optional<FileContents> read(std::string_view path) const;
    std::optional<FileContents> readPreferred(std::string_view stem, std::string_view extensions,
                                              int languageId = 44,
                                              const std::filesystem::path* looseRoot = nullptr) const;

private:
    struct Entry {
        std::uint32_t nameOffset;
        std::uint32_t offset;
        std::uint32_t size;
    };

    struct Catalog {
        std::filesystem::path dataFile;
        system::NativeVector<Entry, 0> entries;
        system::NativeVector<char, 0> names;

        std::string_view name(const Entry& entry) const {
            return names.data() + entry.nameOffset;
        }

        std::optional<std::size_t> search(std::string_view dosPath, bool prefix = false) const;
    };

    bool loadCatalog(const std::filesystem::path& indexFile);
    bool decodeCatalog(const std::filesystem::path& indexFile, std::span<char> index);
    mutable std::filesystem::path root_;
    std::vector<Catalog> catalogs_;
};

} // namespace x3fl::vfs

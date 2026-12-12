#pragma once

#include "../system/hash_table.hpp"

#include <array>
#include <memory>
#include <string_view>
#include <vector>

namespace x3fl::vfs {
class AssetStore;
}

namespace x3fl::movie {

struct VoiceEntry {
    int startMs;
    int lengthMs;
    int stream;
};

class Voices {
public:
    enum class Initialization { Immediate, Deferred };
    explicit Voices(Initialization = Initialization::Immediate);
    bool initialize();

    bool active() const {
        return index_ != nullptr;
    }

    bool load(const vfs::AssetStore& assets, int fileId, int currentLanguage = 44);
    bool import(int fileId, std::string_view document, std::string_view sourceName);
    void clear();
    const VoiceEntry* find(int language, int page, int id) const;
    int start(int language, int page, int id) const;
    int length(int language, int page, int id) const;
    int stream(int language, int page, int id) const;
    std::vector<std::int32_t> loadedFiles() const;

private:
    using Entry = system::RecordPtr<VoiceEntry, 0, 12>;

    struct Page {
        system::HashTable<Entry> entries;
        int stream{};
    };

    const Page* findPage(int language, int page) const;
    using Language = system::HashTable<system::RecordPtr<Page, 0, 4>>;

    struct Index {
        std::array<std::unique_ptr<Language>, 999> languages;
        system::HashTable<bool> files;
    };

    system::RecordPtr<Index, 0, 0xfb0> index_;
};

} // namespace x3fl::movie

#pragma once

#include "../story/heap_string.hpp"
#include "../story/memory.hpp"
#include "../system/hash_table.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace x3fl::vfs {
class AssetStore;
}

namespace x3fl::save {
class Reader;
class Writer;
}

namespace x3fl::text {

class TextDatabase {
public:
    using Report = std::function<void(std::string_view)>;
    explicit TextDatabase(int language = 44, Report report = {});
    using StringRegistration = std::function<void(const story::HeapStringRef&)>;
    using MemorySource = std::function<std::shared_ptr<story::StoryMemory>()>;
    void setStringRegistration(StringRegistration registration, MemorySource memory = {});

    bool importXml(std::string_view xml, std::string_view sourceName = "SE_XMLImportText");
    bool importAsset(const vfs::AssetStore& assets, std::string_view stem,
                     std::string_view extensions = "pck xml");
    void clear();

    int language() const {
        return language_;
    }

    std::optional<std::string_view> commandLookup(std::span<const std::int32_t> arguments) const;
    story::HeapStringRef commandString(std::span<const std::int32_t> args, bool read) const;

    std::optional<std::string_view> find(int page, int id) const;
    std::optional<std::string_view> find(int page, int language, int id) const;
    std::string_view get(int page, int id) const;
    std::string readText(std::span<const std::int32_t> arguments) const;
    std::string expand(std::string_view source) const;
    std::string convert(std::string source) const;

    bool readCache(save::Reader& input);
    bool writeCache(save::Writer& output) const;

private:
    struct Index {
        std::int32_t id;
        std::size_t slot;
    };

    struct Page {
        std::vector<Index> entries;
        std::vector<story::HeapStringRef> strings;
        story::AllocationStorage header{story::AllocationClass::TextPage};
        story::AllocationStorage slots{story::AllocationClass::TextPage};
        const Index* search(std::int32_t textId) const;
    };

    using Pages = system::HashTable<Page>;

    struct NewText {
        std::int32_t id;
        std::string text;
    };

    void merge(int page, int language, std::vector<NewText> incoming);
    std::size_t convertInPlace(std::string& text) const;
    story::HeapStringRef findString(int page, int language, int id, bool reportMissing) const;
    story::HeapStringRef makeString(std::string text) const;

    int language_;
    Report report_;
    StringRegistration registerString_;
    MemorySource memory_;
    std::vector<Page> unlinkedPages_;
    std::map<int, Pages> languages_;
};

} // namespace x3fl::text

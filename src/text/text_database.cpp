#include "text_database.hpp"

#include "game/profile.hpp"
#include "save/stream.hpp"
#include "system/native_sort.hpp"
#include "vfs/asset_store.hpp"
#include "xml.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

namespace x3::text {
namespace {

constexpr int kLanguageSlots = 999;
constexpr std::string_view kMissingText = "=TextIDNotFound=";

// XMLImportTextPage. Windows TC 0x004a54cd, AP 0x004a4e3d, FL 0x004c2530
int basePage(int page) {
    if (page <= 300000 || page >= 400000) {
        return page;
    }
    // Each expansion splits the previous game's highest range. The boundary itself stays literal.
    int base = 300000;
    if (gameEdition() == GameEdition::FL && page >= 390000) {
        base = 390000;
    } else if (gameEdition() != GameEdition::TC && page >= 380000) {
        base = 380000;
    } else if (page >= 350000) {
        base = 350000;
    }
    return page == base ? page : page - base;
}

bool digit(char ch) {
    return ch >= '0' && ch <= '9';
}

} // namespace

TextDatabase::TextDatabase(int language, Report report) : language_(language), report_(std::move(report)) {}

void TextDatabase::setStringRegistration(StringRegistration registration, MemorySource memory) {
    registerString_ = std::move(registration);
    memory_ = std::move(memory);
    if (!registerString_) {
        return;
    }
    for (auto& [language, pages] : languages_) {
        for (int key = pages.nextKey(); key; key = pages.nextKey(key)) {
            auto& page = *pages.find(key);
            if (memory_) {
                page.header.bind(memory_());
                page.slots.bind(memory_());
            }
            for (const auto& string : page.strings) {
                registerString_(string);
            }
        }
    }
}

// SV_SetStringN. Linux 0x080adf30 | Windows 0x004c5c40
story::HeapStringRef TextDatabase::makeString(std::string text) const {
    auto value = story::makeHeapRef<story::HeapString>(std::move(text));
    if (registerString_) {
        registerString_(value);
    }
    return value;
}

// Linux 0x080bdf20 | Windows 0x004cd810
const TextDatabase::Index* TextDatabase::Page::search(std::int32_t textId) const {
    std::span<const Index> remaining = entries;
    while (!remaining.empty()) {
        // ORIGINAL_BEHAVIOR: Both builds test the upper midpoint of an even range.
        // Duplicate IDs can make the midpoint choice observable.
        const auto mid = remaining.size() / 2;
        const auto& entry = remaining[mid];
        if (entry.id == textId) {
            return &entry;
        }
        if (entry.id > textId) {
            remaining = remaining.first(mid);
        } else {
            remaining = remaining.subspan(mid + 1);
        }
    }
    return nullptr;
}

// Linux 0x080a9600 | Windows 0x004c20e0
std::size_t TextDatabase::convertInPlace(std::string& text) const {
    std::size_t written = 0;
    bool inComment = false;
    for (std::size_t i = 0; i < text.size();) {
        char ch = text[i++];
        if (ch == '\\') {
            ch = i < text.size() ? text[i++] : '\0';
            switch (ch) {
            case 'n':
                ch = '\n';
                break;
            case 'b':
                ch = '\b';
                break;
            case 't':
                ch = '\t';
                break;
            case 'r':
                ch = '\r';
                break;
            default:
                // ORIGINAL_BEHAVIOR: Octal escapes consume all consecutive octal digits and wrap to a byte.
                if (ch >= '0' && ch <= '7') {
                    unsigned byte = static_cast<unsigned>(ch - '0');
                    while (i < text.size() && text[i] >= '0' && text[i] <= '7') {
                        byte = (8 * byte + static_cast<unsigned>(text[i++] - '0')) & 0xff;
                    }
                    ch = static_cast<char>(byte);
                }
            }
        } else if (ch == '(' || ch == ')') {
            // ORIGINAL_BEHAVIOR: Parentheses toggle a single comment flag. Escaped parentheses are literal.
            inComment = ch == '(';
            continue;
        } else if (ch == '\n') {
#ifndef _WIN32
            if (report_) {
                report_("SB_ConvertText: Found newline in text!\n");
            }
#endif
            ch = ' ';
        }
        if (!inComment) {
            text[written++] = ch;
        }
    }
    return written;
}

// Linux 0x080b5960 | Windows 0x004c89e0 (native string conversion command)
std::string TextDatabase::convert(std::string source) const {
    auto length = convertInPlace(source);
    source.resize(std::min(length, source.find('\0')));
    return source;
}

// Linux 0x080a9740 | Windows 0x004c21b0
void TextDatabase::merge(int pageId, int language, std::vector<NewText> incoming) {
    auto& pages = languages_[language];
    const auto memory = memory_ ? memory_() : nullptr;
    story::AllocationStorage importNodes(story::AllocationClass::TextPage);
    importNodes.bind(memory);
    if (!incoming.empty()) {
        importNodes.add(20 * incoming.size(), static_cast<unsigned>(incoming.size()));
    }
    auto* existing = pages.find(pageId);
    if (!existing) {
        // ORIGINAL_BEHAVIOR: Key zero fails X_TableAdd, but the importer still fills the detached page.
        if (!pageId) {
            existing = &unlinkedPages_.emplace_back();
        } else {
            pages.add(pageId, Page{});
            existing = pages.find(pageId);
        }
        existing->header.bind(memory);
        existing->slots.bind(memory);
        existing->header.add(8);
    }
    auto& page = *existing;
    std::vector<Index> newEntries;
    for (auto& item : incoming) {
        if (auto* old = page.search(item.id)) {
            // ORIGINAL_BEHAVIOR: Existing Story values reference this same string object. A later
            // XML import changes the text even for code which already read the entry.
            page.strings[old->slot]->replaceText(std::move(item.text));
            importNodes.remove(20);
        } else {
            // ORIGINAL_BUG: Two occurrences of a previously unseen ID in one XML page
            // survive as separate entries. Updating an already present ID is immediate.
            newEntries.push_back({item.id, page.strings.size()});
            page.strings.push_back(makeString(std::move(item.text)));
        }
    }
    const auto bytes = 12 * (page.entries.size() + newEntries.size());
    if (page.entries.empty()) {
        page.slots.add(bytes);
    } else {
        page.slots.replace(bytes);
    }
    importNodes.clear();
    page.entries.insert(page.entries.end(), newEntries.begin(), newEntries.end());
    // Linux 0x080a95c0 | Windows 0x004c20c0
    system::nativeSort(std::span(page.entries), [](const Index& left, const Index& right) {
        return int(left.id > right.id) - int(left.id < right.id);
    });
}

// Linux 0x080ccce0, 0x080a9ce0, 0x080a9c20, 0x080a9a30 | Windows 0x00504660, 0x004c27c0, 0x004c2740, 0x004c2530
bool TextDatabase::importXml(std::string_view xml, std::string_view sourceName) {
    auto doc = text::xml::read(xml, sourceName);
    if (!doc) {
        return false;
    }
    auto* languageNode = xmlDocGetRootElement(doc.get());
    while (languageNode && !text::xml::named(languageNode, "language")) {
        languageNode = languageNode->next;
    }
    if (!languageNode) {
        return false;
    }
    const auto language = text::xml::intProperty(languageNode, "id");
    // ORIGINAL_DEVIATION: Retail reports success after seeing <language> and can write outside
    // its 999 pointer slots. Keep the success result and skip invalid IDs.
    if (language <= 0 || language >= kLanguageSlots) {
        return true;
    }
    for (auto* node = languageNode->children; node; node = node->next) {
        if (!text::xml::named(node, "page")) {
            continue;
        }
        std::vector<NewText> imported;
        for (auto* child = node->children; child; child = child->next) {
            if (!text::xml::named(child, "t")) {
                continue;
            }
            text::xml::String content(xmlNodeGetContent(child));
            if (!content) {
                continue;
            }
            std::string text(reinterpret_cast<const char*>(content.get()));
            auto length = convertInPlace(text);
            // ORIGINAL_BUG: Import stores the length in a signed short. A negative result
            // copies through the old terminator, including bytes beyond the compacted text.
            auto count = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(length));
            auto copied = count < 0 ? text.size() : static_cast<std::size_t>(count);
            text.resize(std::min(copied, text.find('\0')));
            imported.push_back({text::xml::intProperty(child, "id"), std::move(text)});
        }
        merge(basePage(text::xml::intProperty(node, "id")), language, std::move(imported));
    }
    return true;
}

bool TextDatabase::importAsset(const vfs::AssetStore& assets, std::string_view stem,
                               std::string_view extensions) {
    auto bytes = assets.readPreferred(stem, extensions, language_);
    if (!bytes || bytes->empty()) {
        return false;
    }
    return importXml({reinterpret_cast<const char*>(bytes->data()), bytes->size()}, stem);
}

// Linux 0x080a9d50 | Windows 0x004c2810
void TextDatabase::clear() {
    languages_.clear();
}

// Linux 0x080a9f90 | Windows 0x004c2a30
std::optional<std::string_view> TextDatabase::find(int page, int language, int id) const {
    if (auto value = findString(page, language, id, false)) {
        return value->text;
    }
    return std::nullopt;
}

// Linux 0x080a9ec0 | Windows folded with SB_FindText at 0x004c2a30
story::HeapStringRef TextDatabase::findString(int page, int language, int id, bool reportMissing) const {
    const auto table = languages_.find(language);
    if (table != languages_.end()) {
        if (auto* p = table->second.find(page)) {
            if (auto* entry = p->search(id)) {
                return p->strings[entry->slot];
            }
        }
    }
#ifndef _WIN32
    if (reportMissing && report_) {
        std::string reason;
        if (table == languages_.end()) {
            reason = "TextPageTable for language " + std::to_string(language);
        } else if (!table->second.find(page)) {
            reason = "TextPage " + std::to_string(page);
        } else {
            reason = "TextID " + std::to_string(id);
        }
        report_("SB_ReadText(" + std::to_string(page) + "," + std::to_string(language) + "," +
                std::to_string(id) + ") " + reason + " not found!\n");
    }
#endif
    return {};
}

// Linux 0x080b4e80 | Windows 0x004c2a30 (SB_FindText with the current language)
std::optional<std::string_view> TextDatabase::find(int page, int id) const {
    return find(page, language_, id);
}

// Linux 0x080b4e20 | Windows 0x004c84a0
std::string_view TextDatabase::get(int page, int id) const {
    if (auto text = findString(page, language_, id, true)) {
        return text->text;
    }
    return kMissingText;
}

// Linux 0x080b5960 | Windows 0x004c89e0 (SE_ReadText and SE_ExistsText argument handling)
std::optional<std::string_view> TextDatabase::commandLookup(std::span<const std::int32_t> args) const {
    if (auto value = commandString(args, false)) {
        return value->text;
    }
    return std::nullopt;
}

// Linux 0x080b5960 | Windows 0x004c89e0 (SE_ReadText)
std::string TextDatabase::readText(std::span<const std::int32_t> args) const {
    return commandString(args, true)->text;
}

// SE_ReadText, SE_ExistsText. Linux 0x080b5960 | Windows 0x004c89e0
story::HeapStringRef TextDatabase::commandString(std::span<const std::int32_t> args, bool read) const {
    if (args.empty()) {
        return read ? makeString({}) : nullptr;
    }
    const bool hasPage = args.size() == 2 || args.size() == 3;
    if (auto text = findString(hasPage ? args[0] : 0, args.size() == 3 ? args[1] : language_,
                               hasPage ? args.back() : args[0], read)) {
        return text;
    }
    if (!read) {
        return {};
    }
    // ORIGINAL_BEHAVIOR: The command's placeholder includes exactly the arguments in its selected overload.
    auto missing = "ReadText" + std::to_string(args.front());
    if (args.size() == 2 || args.size() == 3) {
        missing += "-" + std::to_string(args[1]);
    }
    if (args.size() == 3) {
        missing += "-" + std::to_string(args[2]);
    }
    return makeString(std::move(missing));
}

// Linux 0x080b4ee0 | Windows 0x004c84f0
std::string TextDatabase::expand(std::string_view source) const {
    using Key = std::pair<int, int>;

    struct Frame {
        std::string_view source;
        std::optional<Key> reference;
        std::size_t cursor;
    };

    source = source.substr(0, source.find('\0'));
    std::vector<Frame> stack{{source, std::nullopt, 0}};
    std::set<Key> active;
    std::string output;
    while (!stack.empty()) {
        auto& frame = stack.back();
        auto open = frame.source.find('{', frame.cursor);
        auto close = open;
        if (open != source.npos) {
            std::size_t depth = 1;
            while (++close < frame.source.size()) {
                if (frame.source[close] == '{') {
                    ++depth;
                }
                if (frame.source[close] == '}' && --depth == 0) {
                    break;
                }
            }
        }
        if (open == source.npos || close == frame.source.size()) {
            output += frame.source.substr(frame.cursor);
            if (frame.reference) {
                active.erase(*frame.reference);
            }
            stack.pop_back();
            continue;
        }
        output += frame.source.substr(frame.cursor, open - frame.cursor);
        frame.cursor = close + 1;
        auto argument = frame.source.substr(open + 1, close - open - 1);
        auto comma = argument.find(',');
        // ORIGINAL_BEHAVIOR: Only the first byte of each argument must be a digit. Trailing junk
        // is accepted by decimal conversion. A page of zero leaves the complete brace group literal.
        int page = 0;
        int id = 0;
        if (comma != argument.npos && comma + 1 < argument.size() && digit(argument.front()) &&
            digit(argument[comma + 1])) {
            page = text::xml::decimal(std::string(argument.substr(0, comma)).c_str());
            id = text::xml::decimal(std::string(argument.substr(comma + 1)).c_str());
        }
        if (!page) {
            output += frame.source.substr(open, close - open + 1);
        } else {
            Key key{page, id};
            // ORIGINAL_DEVIATION: Retail recurses through text reference cycles until stack exhaustion.
            // Raise an error when the same reference is encountered again.
            if (!active.insert(key).second) {
                throw std::runtime_error("Cycle in game text references");
            }
            stack.push_back({get(page, id), key, 0});
        }
    }
    return output;
}

// Linux 0x080aa010 | Windows 0x004c2a90
bool TextDatabase::writeCache(save::Writer& out) const {
    out.cookie("TSAV");
    out.u32(kLanguageSlots);
    for (int language = 0; language < kLanguageSlots; ++language) {
        const auto table = languages_.find(language);
        if (table == languages_.end()) {
            out.u32(0);
            continue;
        }
        out.u32(out.checkedCount(table->second.count()));
        for (auto key = table->second.nextKey(); key; key = table->second.nextKey(key)) {
            const auto& page = *table->second.find(key);
            out.u32(static_cast<std::uint32_t>(key));
            out.u32(out.checkedCount(page.entries.size()));
            for (const auto& entry : page.entries) {
                const auto& text = page.strings[entry.slot]->text;
                out.u32(static_cast<std::uint32_t>(entry.id));
                out.u32(out.checkedSize(text.size()));
                out.bytes({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
            }
        }
    }
    out.cookie("/TSA");
    return out.good();
}

// Linux 0x080aa2b0 | Windows 0x004c2f60
bool TextDatabase::readCache(save::Reader& in) {
    if (!in.cookie("TSAV")) {
        return false;
    }
    const auto languages = std::bit_cast<std::int32_t>(in.u32());
    if (languages > kLanguageSlots) {
        return false;
    }
    for (int language = 0; language < languages; ++language) {
        const auto count = std::bit_cast<std::int32_t>(in.u32());
        if (!in.good()) {
            return false;
        }
        // ORIGINAL_BEHAVIOR: Languages with zero cached pages retain any previously imported pages.
        // Nonempty tables are replaced while reading, before the closing cookie is checked.
        if (!count) {
            continue;
        }
        auto& table = languages_[language];
        // ORIGINAL_BUG: SB_LoadAllTexts overwrites the language's table pointer. Its old
        // pages and their held Story strings survive a later SB_FreeAllTexts.
        for (int id = table.nextKey(); id; id = table.nextKey(id)) {
            unlinkedPages_.push_back(std::move(*table.find(id)));
        }
        table = Pages{};
        for (int p = 0; p < count; ++p) {
            Page page;
            const auto pageId = std::bit_cast<std::int32_t>(in.u32());
            const auto textCount = std::bit_cast<std::int32_t>(in.u32());
            if (!in.good() || textCount < 0) {
                return false;
            }
            const auto owner = memory_ ? memory_() : nullptr;
            page.header.bind(owner);
            page.slots.bind(owner);
            page.header.add(8);
            page.slots.add(12 * std::size_t(textCount));
            story::AllocationStorage buffer(story::AllocationClass::TemporaryText);
            buffer.bind(owner);
            for (int i = 0; i < textCount; ++i) {
                auto id = std::bit_cast<std::int32_t>(in.u32());
                auto length = in.u32();
                auto data = in.bytes(length);
                if (!in.good()) {
                    return false;
                }
                page.entries.push_back({id, page.strings.size()});
                std::string text;
                if (!data.empty()) {
                    buffer.add(length);
                    auto end = std::find(data.begin(), data.end(), 0);
                    text.assign(reinterpret_cast<const char*>(data.data()),
                                static_cast<std::size_t>(end - data.begin()));
                }
                page.strings.push_back(makeString(std::move(text)));
                buffer.clear();
            }
            // The cache stores already-sorted entries. The original loader preserves their order.
            if (pageId) {
                if (auto* old = table.find(pageId)) {
                    unlinkedPages_.push_back(std::move(*old));
                }
                table.add(pageId, std::move(page));
            } else {
                unlinkedPages_.push_back(std::move(page));
            }
        }
    }
    return in.cookie("/TSA");
}

} // namespace x3::text

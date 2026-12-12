#include "voices.hpp"

#include "../game_profile.hpp"
#include "../text/xml.hpp"
#include "../vfs/asset_store.hpp"

#include <bit>
#include <cstdio>
#include <string>

namespace x3fl::movie {
namespace {

// The game reserves key zero in its integer hash tables. Voice text ID zero is valid.
std::int32_t voiceKey(int id) {
    return std::bit_cast<std::int32_t>(std::uint32_t(id) + 1);
}

} // namespace

// MOV_Init / S_InitMovieSystem. Linux 0x08097bc0, 0x081836d0 | Windows 0x004b44f0
Voices::Voices(Initialization init) {
    if (init == Initialization::Immediate && !initialize()) {
        throw std::bad_alloc();
    }
}

bool Voices::initialize() {
    if (index_) {
        return true;
    }
    try {
        index_ = system::makeRecord<Index, 0, 0xfb0>();
    } catch (const std::bad_alloc&) {
        return false;
    }
    return true;
}

// Linux 0x080995d0 | Windows 0x004b5b20
bool Voices::load(const vfs::AssetStore& assets, int fileId, int currentLanguage) {
    char path[48];
    std::snprintf(path, sizeof path, "%smov/%05d", gameProfile().prefix, fileId);
    auto data = assets.readPreferred(path, "pck xml", currentLanguage);
    if (!data || data->empty()) {
        return false;
    }
    return import(fileId, {reinterpret_cast<const char*>(data->data()), data->size()}, path);
}

// Linux 0x080995d0, 0x080994e0, 0x08099280 | Windows 0x004b5b20, 0x004b5a60, 0x004b5820
bool Voices::import(int fileId, std::string_view document, std::string_view sourceName) {
    namespace xml = text::xml;
    if (!index_) {
        return false;
    }
    auto doc = xml::readBuffer(document, sourceName);
    if (!doc) {
        return false;
    }
    for (auto* lang = xmlDocGetRootElement(doc.get()); lang; lang = lang->next) {
        if (!xml::named(lang, "language")) {
            continue;
        }
        const int id = xml::intProperty(lang, "id");
        // ORIGINAL_DEVIATION: Both builds accept any positive language ID and index a
        // 999-slot array. Skip IDs beyond that array instead of reading and writing past it.
        if (id <= 0 || id >= 999) {
            continue;
        }
        auto& language = index_->languages[id];
        if (!language) {
            language = std::make_unique<Language>();
        }
        auto& pages = *language;
        for (auto* node = lang->children; node; node = node->next) {
            if (!xml::named(node, "page")) {
                continue;
            }
            const int pageId = xml::intProperty(node, "id");
            if (!pageId) {
                continue;
            }
            const int streamId = xml::intProperty(node, "stream");
            if (!pages.contains(pageId)) {
                auto page = system::makeRecord<Page, 0, 4>();
                page->stream = streamId;
                pages.add(pageId, std::move(page));
            }
            auto& page = (*pages.find(pageId))->entries;
            for (auto* t = node->children; t; t = t->next) {
                if (!xml::named(t, "t")) {
                    continue;
                }
                const auto key = voiceKey(xml::intProperty(t, "id"));
                auto* previous = page.find(key);
                // ORIGINAL_BEHAVIOR: Only FL allows a higher stream number to override an entry.
                // Repeated IDs in the same stream retain the first time range.
                if (previous && (gameEdition() != GameEdition::FL || streamId <= (*previous)->stream)) {
                    continue;
                }
                VoiceEntry entry{xml::intProperty(t, "s"), xml::intProperty(t, "l"), streamId};
                if (previous) {
                    **previous = entry;
                } else {
                    page.add(key, system::makeRecord<VoiceEntry, 0, 12>(entry));
                }
            }
        }
    }
    // ORIGINAL_BEHAVIOR: A well-formed document counts as loaded even when it had no usable languages.
    index_->files.add(fileId, true);
    return true;
}

// Linux 0x08099110 | Windows 0x004b5560
void Voices::clear() {
    // ORIGINAL_BEHAVIOR: FreeVoiceInfo discards all language pages but retains the save-file ID list.
    if (index_) {
        for (auto& lang : index_->languages) {
            lang.reset();
        }
    }
}

// Linux 0x08099960, 0x080999c0 | Windows 0x004b5d70
const Voices::Page* Voices::findPage(int language, int page) const {
    // ORIGINAL_DEVIATION: Retail indexes the language array without a bounds check.
    // Return no entry for an invalid language.
    if (!index_ || language <= 0 || language >= int(index_->languages.size())) {
        return nullptr;
    }
    const auto& lang = index_->languages[language];
    if (!lang) {
        return nullptr;
    }
    auto* entries = lang->find(page);
    return entries ? entries->get() : nullptr;
}

const VoiceEntry* Voices::find(int language, int page, int id) const {
    auto* entries = findPage(language, page);
    if (!entries) {
        return nullptr;
    }
    auto* entry = entries->entries.find(voiceKey(id));
    return entry ? entry->get() : nullptr;
}

// Linux 0x08099a20 | Windows inlined in 0x004b5e20
int Voices::start(int language, int page, int id) const {
    const auto* entry = find(language, page, id);
    return entry ? entry->startMs : -1;
}

// Linux 0x08099a80 | Windows inlined in 0x004b5e20
int Voices::length(int language, int page, int id) const {
    const auto* entry = find(language, page, id);
    return entry ? entry->lengthMs : -1;
}

// Linux 0x08099ae0 | Windows inlined in 0x004b5e20
int Voices::stream(int language, int page, int id) const {
    // TC 0x00499e20 takes only language and page. AP 0x004997a0 and FL use the entry.
    if (gameEdition() == GameEdition::TC) {
        auto* record = findPage(language, page);
        return record ? record->stream : -1;
    }
    const auto* entry = find(language, page, id);
    return entry ? entry->stream : -1;
}

// Linux 0x080987e0 | Windows 0x004b4da0 (MOV_SaveGame)
std::vector<std::int32_t> Voices::loadedFiles() const {
    std::vector<std::int32_t> result;
    if (!index_) {
        return result;
    }
    for (auto key = index_->files.nextKey(); key; key = index_->files.nextKey(key)) {
        result.push_back(key);
    }
    return result;
}

} // namespace x3fl::movie

#include "resource_catalog.hpp"

#include "../save/stream.hpp"
#include "../types/ego_reader.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <new>
#include <optional>
#include <type_traits>
#include <utility>

namespace x3fl::engine3d {
namespace {
// The four spellings are compared literally before the case-insensitive filename lookup.
std::optional<Word> literalId(std::string_view name) {
    if (name.empty() || name == "NULL" || name == "Null" || name == "null") {
        return 0;
    }
    bool negative = name.front() == '-';
    if (negative) {
        name.remove_prefix(1);
    }
    if (name.empty() || name.front() < '0' || name.front() > '9') {
        return {};
    }
    // ORIGINAL_BEHAVIOR: sscanf("%d") accepts a numeric prefix followed by a name or extension.
    std::uint32_t n = 0;
    for (char c : name) {
        if (c < '0' || c > '9') {
            break;
        }
        n = n * 10u + static_cast<unsigned>(c - '0');
    }
    return static_cast<Word>(negative ? 0u - n : n);
}

std::string foldedName(std::string_view name) {
    std::string key(name);
    for (char& c : key) {
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
    }
    return key;
}

// Both catalogs hold an extra thousand records, and grow when the dynamic
// count reaches a multiple of a thousand (including the exactly-full case).
template <class Entries>
void reserveRecords(Entries& entries, std::size_t base, std::size_t dynamic, bool forceReallocation = false) {
    constexpr auto kStride = std::is_same_v<typename Entries::value_type, BodyDefinition> ? 28u : 8u;
    const auto capacity = base + (dynamic / 1000 + 1) * 1000;
    if (capacity > UINT32_MAX / kStride || capacity > entries.max_size()) {
        throw std::bad_alloc();
    }
    if (capacity > entries.capacity()) {
        entries.reserve(capacity);
    } else if (capacity < entries.capacity()) {
        Entries smaller;
        smaller.reserve(capacity);
        smaller.insert(smaller.end(), std::make_move_iterator(entries.begin()),
                       std::make_move_iterator(entries.end()));
        entries.swap(smaller);
    } else if (forceReallocation) {
        auto bytes = static_cast<std::uint32_t>(kStride * capacity);
        system::accountRepresentedReallocation(0, bytes, bytes);
    }
}

template <class Entries> void ensureBaseRecords(Entries& entries, std::size_t base) {
    if (!entries.empty()) {
        return;
    }
    reserveRecords(entries, base, 0);
    entries.resize(base);
}

template <class Entries> Word intern(Entries& entries, std::size_t base, auto& index, std::string_view name) {
    using Entry = typename Entries::value_type;
    ensureBaseRecords(entries, base);
    // Index newly appended records in slot order, including names restored from a save.
    // The first slot wins if several records share a case-insensitive name.
    for (; index.indexed < entries.size(); ++index.indexed) {
        const auto& filename = entries[index.indexed].filename;
        if (!filename.empty()) {
            index.byName.try_emplace(foldedName(filename.view()), static_cast<Word>(index.indexed));
        }
    }
    if (auto it = index.byName.find(foldedName(name)); it != index.byName.end()) {
        return it->second;
    }
    reserveRecords(entries, base, entries.size() - base + 1);
    Entry entry;
    entry.filename = CatalogFilename(name);
    entries.push_back(std::move(entry));
    return static_cast<Word>(entries.size() - 1);
}

std::string numberedFilename(Word id, const char* format) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, format, int(id));
    return buffer;
}

void writeName(save::Writer& out, std::string_view name) {
    // ORIGINAL_BEHAVIOR: Names use strlen modulo 256 for both the length and the bytes actually written.
    const auto length = static_cast<std::uint8_t>(name.size());
    out.u8(length);
    if (length) {
        out.bytes({reinterpret_cast<const std::uint8_t*>(name.data()), length});
    }
}

std::string readName(save::Reader& in) {
    auto length = in.u8();
    if (!length) {
        return {};
    }
    auto data = in.bytes(length);
    if (!in.good()) {
        return {};
    }
    const auto end = std::find(data.begin(), data.end(), 0);
    return {reinterpret_cast<const char*>(data.data()), static_cast<std::size_t>(end - data.begin())};
}
} // namespace

// Linux 0x08063cf0, 0x08063de0 | Windows inlined into 0x0048aac0 (B3DB_InitCatalogs)
ResourceCatalog::ResourceCatalog(Initialization init) {
    if (init == Initialization::Immediate) {
        resetDefinitions();
    }
}

void ResourceCatalog::resetDefinitions() {
    bodyNames_ = {};
    cutNames_ = {};
    bodies_.clear();
    cuts_.clear();
    ensureBaseRecords(bodies_, kBaseBodies);
    ensureBaseRecords(cuts_, kBaseCuts);
}

// Linux inlined into 0x08064110 | Windows inlined into 0x00486cc0
Word ResourceCatalog::bodyIndex(Word id) {
    // ORIGINAL_BEHAVIOR: IDs 9000..9999 alias the first thousand body slots, including body zero.
    return id < 1000 ? id : id < 20000 ? id - 9000 : id - (20000 - kBaseBodies);
}

// Linux inlined into 0x08064450 | Windows inlined into 0x00487000
Word ResourceCatalog::cutIndex(Word id) {
    return id < 50000 ? id : id - (50000 - kBaseCuts);
}

Word ResourceCatalog::bodyNumber(Word index) {
    return index < 1000 ? index : index < kBaseBodies ? index + 9000 : add(index, 20000 - kBaseBodies);
}

Word ResourceCatalog::cutNumber(Word index) {
    return index < kBaseCuts ? index : add(index, 50000 - kBaseCuts);
}

bool ResourceCatalog::hasBody(Word i) const {
    ensureBaseRecords(bodies_, kBaseBodies);
    return i >= 0 && static_cast<std::size_t>(i) < bodies_.size();
}

bool ResourceCatalog::hasCut(Word i) const {
    ensureBaseRecords(cuts_, kBaseCuts);
    return i >= 0 && static_cast<std::size_t>(i) < cuts_.size();
}

// Linux 0x08064650 | Windows 0x00487170
Word ResourceCatalog::bodyId(std::string_view name) {
    if (auto id = literalId(name)) {
        return *id;
    }
    try {
        return bodyNumber(intern(bodies_, kBaseBodies, bodyNames_, name));
    } catch (const std::bad_alloc&) {
        return -1;
    }
}

// Linux 0x080648f0 | Windows 0x00487400
Word ResourceCatalog::cutId(std::string_view name) {
    if (auto id = literalId(name)) {
        return *id;
    }
    try {
        return cutNumber(intern(cuts_, kBaseCuts, cutNames_, name));
    } catch (const std::bad_alloc&) {
        return -1;
    }
}

// Linux 0x08064080 | Windows 0x00486bf0
void ResourceCatalog::setBodyFilename(Word id, std::string_view name) {
    Word i = bodyIndex(id);
    // ORIGINAL_DEVIATION: Retail setters and file readers overwrite the old filename without freeing it.
    // Release the host allocation while retaining the native memory charge.
    if (hasBody(i)) {
        bodyNames_ = {};
        bodies_[i].filename.overwrite(name);
    }
}

// Linux 0x080643d0 | Windows 0x00486f40
void ResourceCatalog::setCutFilename(Word id, std::string_view name) {
    Word i = cutIndex(id);
    if (hasCut(i)) {
        cutNames_ = {};
        cuts_[i].filename.overwrite(name);
    }
}

// Linux 0x08064110 | Windows 0x00486cc0
std::string ResourceCatalog::bodyFilename(Word id, bool directory) const {
    Word i = bodyIndex(id);
    if (!hasBody(i)) {
        return {};
    }
    if (!bodies_[i].filename.empty()) {
        return std::string(bodies_[i].filename.view());
    }
    return numberedFilename(id, directory ? "v\\%05d" : "%d");
}

// Linux 0x08064450 | Windows 0x00487000
std::string ResourceCatalog::cutFilename(Word id, bool directory) const {
    Word i = cutIndex(id);
    if (!hasCut(i)) {
        return {};
    }
    if (!cuts_[i].filename.empty()) {
        return std::string(cuts_[i].filename.view());
    }
    return numberedFilename(id, directory ? "cut\\%05d" : "%d");
}

// Linux 0x08064230 | Windows 0x00486da0
Word ResourceCatalog::bodyIsDummy(Word id) const {
    Word i = bodyIndex(id);
    return id < 0 ? 1 : hasBody(i) ? bodies_[i].dummy : 0;
}

// Linux 0x080642a0 | Windows 0x00486e20
Word ResourceCatalog::bodyLoadFailure(Word id) const {
    Word i = bodyIndex(id);
    return id < 0 ? 1 : hasBody(i) ? bodies_[i].loadFailure : 0;
}

// Linux 0x08064310 | Windows 0x00486ea0
void ResourceCatalog::setBodyLoadFailure(Word id, Word failed) {
    Word i = bodyIndex(id);
    if (hasBody(i)) {
        bodies_[i].loadFailure = failed;
    }
}

// Linux 0x08064560 | Windows 0x004870c0
Word ResourceCatalog::cutLoadFailure(Word id) const {
    Word i = cutIndex(id);
    return id < 0 ? 1 : hasCut(i) ? cuts_[i].loadFailure : 0;
}

// Linux 0x080645b0 | Windows 0x00487120
void ResourceCatalog::setCutLoadFailure(Word id, Word failed) {
    Word i = cutIndex(id);
    if (hasCut(i)) {
        cuts_[i].loadFailure = failed;
    }
}

// Linux 0x08064fc0 | Windows no paired entry identified
Word ResourceCatalog::shadowBody(Word id) const {
    Word i = bodyIndex(id);
    return hasBody(i) ? bodies_[i].shadowBody : -1;
}

// Linux 0x08065020 | Windows 0x00487b70
bool ResourceCatalog::setCollisionBody(Word id, Word value) {
    Word i = bodyIndex(id);
    if (!hasBody(i)) {
        return false;
    }
    bodies_[i].collisionBody = value;
    return true;
}

// Linux 0x08065090 | Windows 0x00487be0
Word ResourceCatalog::collisionBody(Word id) const {
    Word i = bodyIndex(id);
    return hasBody(i) ? bodies_[i].collisionBody : 0;
}

// Linux 0x080650f0 | Windows inlined, e.g. 0x00413b60 (EO_CreateBreakupEffects)
Word ResourceCatalog::explosionEffect(Word id) const {
    Word i = bodyIndex(id);
    return hasBody(i) ? bodies_[i].explosionEffect : 0;
}

// Linux 0x08064b40 | Windows 0x00487610
bool ResourceCatalog::readBodyDefinitions(types::EgoReader* file) {
    bodyNames_ = {};
    ensureBaseRecords(bodies_, kBaseBodies);
    for (auto& body : bodies_) {
        // ORIGINAL_BEHAVIOR: Reloading BodyData resets the entire entry except the dummy flag.
        Word dummy = body.dummy;
        body.filename.overwrite({});
        body = BodyDefinition{};
        body.dummy = dummy;
    }
    if (!file) {
        return true;
    }
    Word count = file->integer();
    for (Word n = 0; n < count && !file->failed(); ++n) {
        Word id = file->integer();
        Word i = bodyIndex(id);
        if (!hasBody(i)) {
            return false; // Bound the native unchecked table write.
        }
        auto& body = bodies_[i];
        body.shadowBody = file->integer();
        body.collisionBody = file->integer();
        body.explosionEffect = file->integer();
        setBodyFilename(id, file->string());
    }
    return !file->failed();
}

// Linux 0x08064de0 | Windows 0x00487930
bool ResourceCatalog::readCutDefinitions(types::EgoReader* file) {
    cutNames_ = {};
    ensureBaseRecords(cuts_, kBaseCuts);
    for (auto& cut : cuts_) {
        cut.filename.overwrite({});
        cut.loadFailure = 0;
    }
    if (!file) {
        return true;
    }
    Word count = file->integer();
    for (Word n = 0; n < count && !file->failed(); ++n) {
        Word id = file->integer();
        setCutFilename(id, file->string());
    }
    return !file->failed();
}

// Linux 0x08065ab0 | Windows 0x004886c0
bool ResourceCatalog::readBodyDummies(types::EgoReader* file) {
    if (!file) {
        return true;
    }
    Word count = file->integer();
    for (Word n = 0; n < count && !file->failed(); ++n) {
        auto i = bodyIndex(bodyId(file->string()));
        if (hasBody(i)) {
            bodies_[i].dummy = 1;
        }
    }
    return !file->failed();
}

// Linux 0x08063ed0 | Windows 0x00486960
void ResourceCatalog::resetDynamicBodies() {
    if (resetCachedStarfield) {
        resetCachedStarfield();
    }
    bodyNames_ = {};
    bodies_.resize(kBaseBodies);
    reserveRecords(bodies_, kBaseBodies, 0, true);
}

// Linux 0x08063fb0 | Windows 0x00486ac0
void ResourceCatalog::resetDynamicCuts() {
    cutNames_ = {};
    cuts_.resize(kBaseCuts);
    reserveRecords(cuts_, kBaseCuts, 0, true);
}

// Linux 0x08065150 | Windows 0x00487c50
bool ResourceCatalog::readDynamic(save::Reader& in) {
    auto readRecords = [&](auto& entries, Word base) {
        const Word count = static_cast<Word>(in.u32());
        if (count <= 0) {
            return count == 0 && in.good();
        }
        // A streamed save may end immediately after the count. Allocate host-sized
        // catalogue records only once the corresponding names have been read.
        std::vector<CatalogFilename> names;
        if (static_cast<std::size_t>(count) > entries.max_size() - base) {
            return false;
        }
        try {
            for (Word i = 0; i < count; ++i) {
                auto name = readName(in);
                if (!in.good()) {
                    return false;
                }
                names.emplace_back(name);
            }
            reserveRecords(entries, base, names.size(), true);
            for (auto& name : names) {
                entries.emplace_back().filename = std::move(name);
            }
        } catch (const std::bad_alloc&) {
            return false;
        }
        return true;
    };
    resetDynamicBodies();
    if (!readRecords(bodies_, kBaseBodies)) {
        return false;
    }
    resetDynamicCuts();
    if (!readRecords(cuts_, kBaseCuts)) {
        return false;
    }
    if (reloadLensflaresAndDummies) {
        reloadLensflaresAndDummies();
    }
    return true;
}

// Linux 0x08065450 | Windows 0x00487f40
bool ResourceCatalog::writeDynamic(save::Writer& out) const {
    out.u32(static_cast<std::uint32_t>(dynamicBodyCount()));
    for (std::size_t i = kBaseBodies; i < bodies_.size(); ++i) {
        writeName(out, bodies_[i].filename.view());
    }
    out.u32(static_cast<std::uint32_t>(dynamicCutCount()));
    for (std::size_t i = kBaseCuts; i < cuts_.size(); ++i) {
        // ORIGINAL_BUG: An absent cut name takes four zero bytes, although the reader consumes only one.
        if (cuts_[i].filename.empty()) {
            out.u32(0);
        } else {
            writeName(out, cuts_[i].filename.view());
        }
    }
    return out.good();
}
} // namespace x3fl::engine3d

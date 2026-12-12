#pragma once

#include "engine3d/fixed_math.hpp"
#include "system/game_string.hpp"
#include "system/record_allocator.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace x3fl::types {
class EgoReader;
}

namespace x3fl::save {
class Reader;
class Writer;
}

namespace x3fl::engine3d {

struct SceneJobs;
using CatalogFilename = system::GameString<0>;

struct BodyDefinition {
    Word shadowBody{-2};
    Word collisionBody{-2};
    Word explosionEffect{-1};
    CatalogFilename filename;
    Word loadFailure{};
    Word dummy{};
    Word usage{};
};

struct CutDefinition {
    CatalogFilename filename;
    Word loadFailure{};
};

class ResourceCatalog {
public:
    enum class Initialization { Immediate, Deferred };
    explicit ResourceCatalog(Initialization = Initialization::Immediate);
    void resetDefinitions();
    Word bodyId(std::string_view filename);
    Word cutId(std::string_view filename);
    std::string bodyFilename(Word id, bool includeDirectory) const;
    std::string cutFilename(Word id, bool includeDirectory) const;

    bool readBodyDefinitions(types::EgoReader* file);
    bool readCutDefinitions(types::EgoReader* file);
    bool readBodyDummies(types::EgoReader* file);
    void setBodyFilename(Word id, std::string_view name);
    void setCutFilename(Word id, std::string_view name);
    void countBodyUses(const SceneJobs& jobs);
    Word bodyUses(Word id) const;
    void visitUsedBodies(const std::function<void(Word, Word)>& report) const;
    Word bodyLoadFailure(Word id) const;
    Word cutLoadFailure(Word id) const;
    void setBodyLoadFailure(Word id, Word failed);
    void setCutLoadFailure(Word id, Word failed);
    Word bodyIsDummy(Word id) const;
    Word shadowBody(Word id) const;
    Word collisionBody(Word id) const;
    bool setCollisionBody(Word id, Word collision);
    Word explosionEffect(Word id) const;

    Word dynamicBodyCount() const {
        return bodies_.empty() ? 0 : static_cast<Word>(bodies_.size()) - kBaseBodies;
    }

    Word dynamicCutCount() const {
        return cuts_.empty() ? 0 : static_cast<Word>(cuts_.size()) - kBaseCuts;
    }

    void resetDynamicBodies();
    void resetDynamicCuts();
    bool readDynamic(save::Reader& in);
    bool writeDynamic(save::Writer& out) const;

    // External S3D and B3DB work performed at these points by the original loader.
    std::function<void()> resetCachedStarfield;
    std::function<void()> reloadLensflaresAndDummies;

private:
    static constexpr Word kBaseBodies = 11000;
    static constexpr Word kBaseCuts = 15000;

    struct NameIndex {
        std::unordered_map<std::string, Word> byName;
        std::size_t indexed{};
    };

    NameIndex bodyNames_, cutNames_;
    mutable std::vector<BodyDefinition, system::RecordAllocator<BodyDefinition, 0, 28>> bodies_;
    mutable std::vector<CutDefinition, system::RecordAllocator<CutDefinition, 0, 8>> cuts_;
    static Word bodyIndex(Word id);
    static Word cutIndex(Word id);
    static Word bodyNumber(Word index);
    static Word cutNumber(Word index);
    bool hasBody(Word index) const;
    bool hasCut(Word index) const;
};

} // namespace x3fl::engine3d

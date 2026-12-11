#pragma once

#include "object_types.hpp"

namespace x3fl::types {
struct TypeId {
    MainType main;
    Word sub;
};

Word defaultRace(const ObjectDatabase&, TypeId);
Word sceneId(const ObjectDatabase&, TypeId);
std::optional<TypeId> typeFromBody(const ObjectDatabase&, Word body, std::optional<Word> race = {});
std::optional<TypeId> typeFromScene(const ObjectDatabase&, Word cut, std::optional<Word> race = {});
Word sceneTextId(const ObjectDatabase&, Word cut);
std::optional<TypeId> matchMine(const ObjectDatabase&, TypeId substrate, TypeId station,
                                std::optional<Word> race = {});
std::optional<TypeId> wreckFor(const ObjectDatabase&, TypeId);
Word debrisMap(const ObjectDatabase&, TypeId);
Word density(const ObjectDatabase&, TypeId);
bool canInstallLaser(const ObjectDatabase&, Word shipSubtype, Word turret, Word laserSubtype);
bool canInstallMissile(const ObjectDatabase&, Word shipSubtype, Word missileSubtype);
enum class BackgroundPart { Other, Stars, Nebula };
BackgroundPart backgroundPart(const ObjectDatabase&, Word body);
Word specialBodyFlags(const ObjectDatabase&, Word body);
} // namespace x3fl::types

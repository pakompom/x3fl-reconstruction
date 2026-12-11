#pragma once

#include "../story/runtime.hpp"
#include "../types/object_types.hpp"

namespace x3fl::client {

story::Value X2_XMLImportGalaxy(std::string_view source, int formatVersion,
                                const types::ObjectDatabase& objects, const types::Report& report = {});

} // namespace x3fl::client

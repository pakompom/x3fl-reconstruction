#include "galaxy_import.hpp"

#include "../game/profile.hpp"
#include "../text/xml.hpp"

#include <algorithm>
#include <array>

namespace x3fl::client {
namespace {
using story::ArrayRef;
using story::Value;
using text::xml::intProperty;
using types::MainType;

ArrayRef array(std::initializer_list<Value> fields, std::size_t spare = 0) {
    auto result = story::makeArray();
    result->elements.reserve(fields.size() + spare);
    result->elements.assign(fields);
    result->elements.resize(fields.size() + spare, 0);
    return result;
}

std::optional<std::string> property(xmlNode* node, const char* key) {
    text::xml::String str(xmlGetProp(node, BAD_CAST key));
    if (!str) {
        return {};
    }
    return reinterpret_cast<const char*>(str.get());
}

// Linux 0x080569d0 | Windows 0x00479f30
Value P_WriteWarDataToArray(xmlNode* node, const types::Report& report) {
    const int id = intProperty(node, "id");
    const int weight = intProperty(node, "ww");
    auto state = property(node, "ws");
    if (id <= 0 || !state || state->empty()) {
        return 0;
    }
    auto result = array({}, 6);
    for (std::size_t group = 0; group != 2; ++group) {
        std::uint32_t mask = 0;
        for (std::size_t i = group * 8; i < std::min(state->size(), group * 8 + 8); ++i) {
            char c = (*state)[i];
            if (c >= '0' && c <= '9') {
                mask = mask * 16 + (c - '0');
            } else if (c >= 'A' && c <= 'F') {
                mask = mask * 16 + (c - 'A' + 10);
            } else if (c >= 'a' && c <= 'f') {
                mask = mask * 16 + (c - 'a' + 10);
            } else {
                // ORIGINAL_BEHAVIOR: The parent already holds the six-cell array. Completed words survive the error.
                if (report) {
                    report("Unexpected character in war state '" + *state + "'");
                }
                return result;
            }
        }
        result->elements[group] = static_cast<std::int32_t>(mask);
    }
    result->elements[2] = id;
    result->elements[3] = weight;
    return result;
}

std::size_t childCount(const xmlNode* node) {
    std::size_t count = 0;
    for (auto child = node->children; child; child = child->next) {
        if (child->type == XML_ELEMENT_NODE) {
            ++count;
        }
    }
    return count;
}

// P_AssignGalaxy. Windows TC 0x00406860, AP 0x00405a00, FL 0x0047a1e0 | Linux FL 0x08056c90
int P_AssignGalaxy(Value& result, xmlNode* node, int formatVersion, const types::ObjectDatabase& objects,
                   const types::Report& report) {
    if (!node) {
        return 0;
    }
    const std::string_view name(reinterpret_cast<const char*>(node->name));
    const auto count = childCount(node);
    Value childValue;
    const bool tc = gameEdition() == GameEdition::TC;
    const bool ap = gameEdition() == GameEdition::AP;
    if (name == "universe") {
        bool supported = tc ? (formatVersion >= 1 && formatVersion <= 5)
                            : (formatVersion == 7 || (ap && formatVersion == 6));
        if (!supported || !count) {
            if (!supported && report) {
                report("Unknown universe format " + std::to_string(formatVersion));
            }
            result = 0;
        } else {
            auto universe = array({}, count);
            std::size_t i = 0;
            for (auto child = node->children; child; child = child->next) {
                if (child->type != XML_ELEMENT_NODE) {
                    continue;
                }
                P_AssignGalaxy(childValue, child, formatVersion, objects, report);
                universe->elements[i++] = story::copyValue(childValue);
            }
            result = universe;
        }
        return 0;
    }
    static constexpr std::string_view legacyTags[]{"ware",    "debris",    "asteroid",   "ship",
                                                   "special", "container", "dock",       "gate",
                                                   "planet",  "sun",       "background", "sector"};
    if (name != "o" && !(tc && std::ranges::find(legacyTags, name) != std::end(legacyTags))) {
        // ORIGINAL_BEHAVIOR: The caller reuses the preceding child's value for an unrecognized element.
        if (report) {
            report("Unknown galaxy element " + std::string(name));
        }
        return 0;
    }

    auto get = [&](const char* key, int fallback = 0) { return intProperty(node, key, fallback); };
    auto has = [&](const char* key) -> int { return xmlHasProp(node, BAD_CAST key) != nullptr; };
    using enum MainType;
    int type = get("t", -99);
    int sub = 0;
    if (auto s = property(node, "s")) {
        if (type == int(Dummy) || type == int(Command) || type == int(DataType)) {
            sub = text::xml::decimal(s->c_str());
        } else {
            sub = std::max(0, objects.subtype(static_cast<MainType>(type), *s, report));
        }
    }
    static constexpr std::array<int, 11> kDummyTypes{0, -6, -7, -9, -8, -1, -5, -4, -2, -3, -10};
    std::size_t start = 0;
    // The positions of all following children depend on the exact header length.
    // AP format 7 dropped the rotation-presence field. FL format 7 restored it.
    const bool orientationFlag = !(ap && formatVersion == 7);
    auto record = [&](std::initializer_list<Value> prefix, bool rotation, bool war, std::size_t spare = 0) {
        auto row = array(prefix, (rotation ? 5 + int(orientationFlag) : 0) + int(war && !tc) + 1 + spare);
        start = prefix.size();
        if (rotation) {
            if (orientationFlag) {
                row->elements[start++] = has("g");
            }
            for (int value : {get("a"), get("b"), get("g"), get("id"), get("n", -1)}) {
                row->elements[start++] = value;
            }
        }
        if (war && !tc) {
            row->elements[start++] = P_WriteWarDataToArray(node, report);
        }
        row->elements[start++] = get("f");
        result = row;
    };
    switch (type) {
    case int(Space): { // sector
        const bool fl = gameEdition() == GameEdition::FL;
        const std::initializer_list<Value> header{type,
                                                  get("x"),
                                                  get("y"),
                                                  get("r"),
                                                  get("id"),
                                                  get("size", 10000000),
                                                  get("m"),
                                                  get("p", -1),
                                                  get("qtrade", 100),
                                                  get("qfight", 100),
                                                  get("qbuild", 100),
                                                  get("qthink", 100)};
        auto sector = array(header, count + (fl ? 6 : 1));
        start = header.size();
        if (fl) {
            for (int value : {get("c"), get("planets", -1), get("moons", -1), get("nameid"), get("descid")}) {
                sector->elements[start++] = value;
            }
        }
        sector->elements[start++] = get("f");
        result = sector;
        break;
    }
    case int(Background):
        result = array({type, sub, get("neb"), get("stars")});
        break;
    case int(Sun):
        if (tc && formatVersion < 4) {
            auto color = static_cast<std::uint32_t>(get("color"));
            result = array({type, get("x"), get("y"), get("z"), int((color >> 16) & 255), int(color >> 24),
                            int(color & 255), sub, get("f")});
        } else {
            result = array({type, get("x"), get("y"), get("z"), sub, get("color"), get("f")});
        }
        break;
    case int(Planet):
        if (tc && formatVersion < 4) {
            result = array({type, get("x"), get("y"), get("z"), sub, get("fn"), get("f")});
        } else {
            result = array({type, get("x"), get("y"), get("z"), sub, get("color"), get("fn"), get("f")});
        }
        break;

    case int(Dock):
    case int(Factory):
        record({type, get("x"), get("y"), get("z"), sub, get("r")}, true, true, 2 * count);
        break;

    case int(Ship):
        record({type, get("x"), get("y"), get("z"), sub, get("r"), get("id"), get("n", -1)}, false, true,
               2 * count);
        break;

    case int(Laser):
    case int(Shield):
    case int(Missile):
    case int(Energy):
    case int(Natural):
    case int(Bio):
    case int(Food):
    case int(Minerals):
    case int(Tech):
        if (has("x")) {
            record({type, get("x"), get("y"), get("z"), sub, get("id"), std::max(1, get("n", -1))}, false,
                   true);
        } else {
            result = array(
                {type, sub, type == int(Laser) ? get(tc ? "index" : "i", -1) : std::max(1, get("n", -1))});
        }
        break;

    case int(Asteroid):
    case int(Debris):
        record({type, get("x"), get("y"), get("z"), sub, get("atype"), get("aamount")}, true, false);
        break;
    case int(WarpGate):
        record({type, get("x"), get("y"), get("z"), sub, get("r"), get("gid", -1), get("gx", -1),
                get("gy", -1), get("gtid", -1)},
               true, false);
        break;
    case int(Special):
        if (tc && formatVersion < 5) {
            result = array({type, get("x"), get("y"), get("z"), sub, get("a"), get("b"), get("g"), get("id"),
                            get("n", -1), get("f")});
        } else {
            record({type, get("x"), get("y"), get("z"), sub, get("a"), get("b"), get("g"), get("id"),
                    get("n", -1), get("v")},
                   false, true);
        }
        break;

    case int(Nebula): {
        int inner = get("size", 10000000);
        int outer = get("outer", -1);
        if (inner < 0 || outer < inner) {
            if (report) {
                report("Invalid nebula radii " + std::to_string(inner) + ", " + std::to_string(outer));
            }
            inner = 5000000;
            outer = 7500000;
        }
        result = array({type,          get("x"),    get("y"),  get("z"),  get("id"),  inner,
                        outer,         get("b"),    get("fn"), get("ff"), get("hue"), get("n"),
                        get("shield"), get("hull"), get("v"),  get("d0"), get("d1"),  get("d2"),
                        get("d3"),     get("d4"),   get("d5"), get("d6"), get("d7"),  get("f")});
        break;
    }

    case int(Dummy): // container dummy
        result = count ? Value(array({}, count)) : Value(0);
        if (sub <= 0 || sub >= static_cast<int>(kDummyTypes.size())) {
            return type;
        }
        type = kDummyTypes[sub];
        break;

    case int(Command):
    case int(DataType): {
        auto expression = property(node, "e");
        result =
            array({type, sub, expression ? Value(*expression) : Value(type == int(DataType) ? get("v") : 0)});
        break;
    }
    }
    const bool pairs = type >= int(Dock) && type <= int(Ship);
    if (type == int(Space) || pairs || (type >= -10 && type <= -1)) {
        auto out = result.getIf<ArrayRef>();
        // An unsupported negative object type can still recurse with the incoming result.
        auto put = [&](const Value& v) {
            if (out && *out && start < (*out)->elements.size()) {
                (*out)->elements[start] = story::copyValue(v);
            }
            ++start;
        };
        for (auto child = node->children; child; child = child->next) {
            if (child->type != XML_ELEMENT_NODE) {
                continue;
            }
            int childType = P_AssignGalaxy(childValue, child, formatVersion, objects, report);
            if (pairs) {
                auto dummy = std::find(kDummyTypes.begin() + 1, kDummyTypes.end(), childType);
                if (dummy != kDummyTypes.end()) {
                    put(static_cast<int>(dummy - kDummyTypes.begin()));
                }
                // ORIGINAL_BEHAVIOR: An unexpected type occupies one slot, leaving a zero at the tail.
                else if (report) {
                    report("Wrong container dummy type " + std::to_string(childType));
                }
            }
            put(childValue);
        }
    }
    return type;
}
}

// X2_SysCall command 8. Linux 0x08058bc0 | Windows 0x0047b680
story::Value X2_XMLImportGalaxy(std::string_view source, int formatVersion,
                                const types::ObjectDatabase& objects, const types::Report& report) {
    Value result = 0;
    auto doc = text::xml::read(source, "X2_XMLImportGalaxy");
    if (doc) {
        for (auto root = xmlDocGetRootElement(doc.get()); root; root = root->next) {
            if (root->type == XML_ELEMENT_NODE) {
                P_AssignGalaxy(result, root, formatVersion, objects, report);
            }
        }
    }
    return result;
}
} // namespace x3fl::client

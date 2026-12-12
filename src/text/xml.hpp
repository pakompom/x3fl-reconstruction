#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <memory>
#include <string>
#include <string_view>

namespace x3fl::text::xml {

void initialize();

struct FreeString {
    void operator()(xmlChar* data) const {
        xmlFree(data);
    }
};

using String = std::unique_ptr<xmlChar, FreeString>;
using Document = std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)>;

// Linux 0x080ccca0 | Windows inlined in MOV_LoadVoices at 0x004b5b20
inline Document readBuffer(std::string_view bytes, std::string_view path) {
    if (bytes.empty() || bytes.size() >= INT32_MAX) {
        return {nullptr, xmlFreeDoc};
    }
    return {xmlReadMemory(bytes.data(), static_cast<int>(bytes.size()), std::string(path).c_str(), nullptr,
                          XML_PARSE_PEDANTIC | XML_PARSE_NOBLANKS),
            xmlFreeDoc};
}

// Linux 0x080ccce0 | Windows 0x00504660
inline Document read(std::string_view bytes, std::string_view path) {
    return readBuffer(bytes.substr(0, bytes.find('\0')), path);
}

inline bool named(const xmlNode* node, const char* name) {
    return node->type == XML_ELEMENT_NODE && xmlStrcasecmp(node->name, BAD_CAST name) == 0;
}

inline int decimal(const char* str) {
    // long was 32 bits in both binaries.
    return static_cast<int>(std::clamp<long>(std::strtol(str, nullptr, 10), INT32_MIN, INT32_MAX));
}

// Linux 0x080cce10 | Windows 0x00504780
inline int intProperty(const xmlNode* node, const char* name, int fallback = 0) {
    String value(xmlGetProp(node, BAD_CAST name));
    return value ? decimal(reinterpret_cast<const char*>(value.get())) : fallback;
}

} // namespace x3fl::text::xml

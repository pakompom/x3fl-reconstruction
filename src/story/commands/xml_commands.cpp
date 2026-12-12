#include "story/native/native_commands.hpp"
#include "string_commands.hpp"
#include "text/xml.hpp"

#include <cstdio>
#include <unordered_set>

namespace x3fl::story {
namespace {

using Int = std::int32_t;
using namespace x3fl::text::xml;

std::string property(const xmlNode* node, const char* key) {
    String value(xmlGetProp(node, BAD_CAST key));
    return value ? reinterpret_cast<const char*>(value.get()) : "";
}

// SV_ImportXMLNode. Linux 0x080ad4e0 | Windows 0x004c5330
Value importNode(const Program& program, const xmlNode* node) {
    if (!node) {
        return Int{0};
    }
    auto array = makeArray();
    array->elements.emplace_back(reinterpret_cast<const char*>(node->name));
    if (node->properties) {
        auto attributes = makeTable();
        for (auto* attr = node->properties; attr; attr = attr->next) {
            if (!attr->name) {
                continue;
            }
            const char* name = reinterpret_cast<const char*>(attr->name);
            auto value = property(node, name);
            // ORIGINAL_BEHAVIOR: Attribute values like "007" and "-007" lose their
            // leading zeroes on import. A leading plus keeps "+007" a string.
            auto digits = std::string_view(value);
            if (digits.starts_with('-')) {
                digits.remove_prefix(1);
            }
            const bool integer = !digits.empty() && digits.find_first_not_of("0123456789") == digits.npos;
            attributes->add(program, std::string(name),
                            integer ? Value(decimal(value.c_str())) : Value(value));
        }
        array->elements.emplace_back(std::move(attributes));
    } else {
        array->elements.emplace_back(Int{0});
    }

    for (auto* child = node->children; child; child = child->next) {
        if (child->type == XML_ELEMENT_NODE) {
            array->elements.emplace_back(importNode(program, child));
        } else if (child->type == XML_TEXT_NODE) {
            array->elements.emplace_back(reinterpret_cast<const char*>(child->content));
        }
    }
    return array;
}

// SV_XMLAssign. Linux 0x080ad030 | Windows 0x004c5030
Value importValue(const Program& program, const xmlNode* node) {
    if (!named(node, "sval")) {
        return {};
    }
    auto type = property(node, "type");
    if (type == "int") {
        return Int(intProperty(node, "val"));
    }
    if (type == "string") {
        return makeString(property(node, "val"));
    }
    if (type == "float") {
        return std::strtod(property(node, "val").c_str(), nullptr);
    }
    const auto size = intProperty(node, "size");
    if (type == "array") {
        auto array = makeArray();
        array->elements.allocateZeroes(static_cast<unsigned>(std::max(0, size)));
        std::size_t i = 0;
        for (auto* child = node->children; child && i < array->elements.size(); child = child->next) {
            // ORIGINAL_BUG: The name comparison tests the parent again. Every child
            // element consumes an array slot, including non-sval elements.
            if (child->type == XML_ELEMENT_NODE) {
                array->elements[i++] = importValue(program, child);
            }
        }
        return array;
    }
    if (type == "table") {
        auto table = makeTable();
        Value key;
        bool readKey = false;
        for (auto* child = node->children; size > 0 && child; child = child->next) {
            if (child->type != XML_ELEMENT_NODE) {
                continue;
            }
            // ORIGINAL_BUG: Both ports read the first child as data under an undefined
            // key, the second as the next key, and so on. Export emits key first.
            if (readKey) {
                key = importValue(program, child);
            } else {
                table->add(program, key, importValue(program, child));
            }
            readKey = !readKey;
        }
        return table;
    }
    return {};
}

void set(xmlNode* node, const char* property, const std::string& value) {
    if (!xmlSetProp(node, BAD_CAST property, BAD_CAST value.c_str())) {
        throw std::bad_alloc{};
    }
}

// SV_ExportXMLValue. Linux 0x080ac9a0 | Windows 0x004c4d10
void exportValue(const Program& p, const Value& value, xmlNode* node,
                 std::unordered_set<const void*>& active) {
    auto child = [&](const Value& v) {
        auto* n = xmlNewChild(node, nullptr, BAD_CAST "sval", nullptr);
        if (!n) {
            throw std::bad_alloc{};
        }
        exportValue(p, v, n, active);
    };
    auto enter = [&](const void* owner) {
        if (!active.insert(owner).second) {
            throw StoryFormatError("cycle in story XML export");
        }
    };
    if (auto i = value.getIf<Int>()) {
        set(node, "type", "int");
        set(node, "val", std::to_string(*i));
    } else if (auto str = stringValue(p, value)) {
        set(node, "type", "string");
        set(node, "val", std::string(*str));
    } else if (auto* real = value.getIf<double>()) {
        char text[64];
        std::snprintf(text, sizeof(text), "%g", *real);
        set(node, "type", "float");
        set(node, "val", text);
    } else if (auto ref = value.getIf<ArrayRef>()) {
        if (!*ref) {
            throw StoryFormatError("null array in story XML export");
        }
        const auto& cells = (*ref)->elements;
        set(node, "type", "array");
        // ORIGINAL_BEHAVIOR: XML export uses the signed backing-store length. Untouched
        // arrays retain negative sizes and have no exported children.
        const auto size = static_cast<Int>(cells.size());
        set(node, "size", std::to_string(cells.deferred() ? -size : size));
        if (!cells.deferred()) {
            enter(ref->get());
            for (const auto& cell : cells) {
                child(cell);
            }
            active.erase(ref->get());
        }
    } else if (auto table = value.getIf<TableRef>()) {
        if (!*table) {
            throw StoryFormatError("null table in story XML export");
        }
        enter(table->get());
        set(node, "type", "table");
        set(node, "size", std::to_string((*table)->size()));
        const Value* key = nullptr;
        for (std::size_t i = 0; i < (*table)->size(); ++i) {
            key = (*table)->nextKey(p, key);
            const Value* field = key ? (*table)->find(p, *key) : nullptr;
            if (!field) {
                throw StoryFormatError("unmatchable key in story XML export");
            }
            child(*key);
            child(*field);
        }
        active.erase(table->get());
    } else {
        set(node, "type", "unknown");
        set(node, "typeid", std::to_string(static_cast<unsigned>(valueTag(value))));
    }
}

} // namespace

// SE_XMLExportValue/SE_XMLImportValue/SE_XMLImport, X_XMLFormatDocument.
// Linux 0x080b5960, 0x080ccd40 | Windows 0x004c89e0, 0x005046b0
std::optional<NativeResult> dispatchXmlCommand(const Program& program, std::uint16_t command,
                                               std::span<const Value> args) {
    if (command < SE_XMLExportValue || command > SE_XMLImport) {
        return {};
    }
    Value result = Int{0};
    if (!args.empty() && command == SE_XMLExportValue) {
        Document doc(xmlNewDoc(BAD_CAST "1.0"), xmlFreeDoc);
        if (!doc) {
            throw std::bad_alloc{};
        }
        auto* root = xmlNewNode(nullptr, BAD_CAST "sval");
        if (!root) {
            throw std::bad_alloc{};
        }
        xmlDocSetRootElement(doc.get(), root);
        std::unordered_set<const void*> active;
        exportValue(program, args.front(), root, active);
        xmlChar* bytes = nullptr;
        int count = 0;
        xmlDocDumpFormatMemory(doc.get(), &bytes, &count, 1);
        String text(bytes);
        if (text) {
            result = std::string(reinterpret_cast<const char*>(text.get()), count);
        }
    } else if (!args.empty()) {
        auto xml = stringValue(program, args.front());
        if (xml) {
            auto doc = read(*xml, command == SE_XMLImportValue ? "SE_XMLImportValue" : "SE_XMLImport");
            if (auto* root = doc ? xmlDocGetRootElement(doc.get()) : nullptr) {
                result =
                    command == SE_XMLImportValue ? importValue(program, root) : importNode(program, root);
            }
        }
    }
    return nativeReturn(std::move(result));
}

} // namespace x3fl::story

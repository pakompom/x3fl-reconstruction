#include "xml.hpp"

#include "../system/native_memory.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <libxml/xmlmemory.h>
#include <mutex>

namespace x3fl::text::xml {
namespace {

// X_XMLFree / X_XMLMalloc / X_XMLRealloc / X_XMLStrdup. Linux 0x080ccb50 through 0x080ccbd0
// Windows 0x004d9730 / 0x004d9670 / 0x005045b0 / 0x005045d0
void freeBlock(void* p) {
    system::freeMemory(p, 0, system::kExternalMemory);
}

void* mallocBlock(std::size_t size) {
    try {
        return system::allocateMemory(size, system::kExternalMemory);
    } catch (...) {
        return nullptr;
    }
}

void* reallocBlock(void* p, std::size_t size) {
    try {
        return system::reallocateMemory(p, size, 0, system::kExternalMemory);
    } catch (...) {
        return nullptr;
    }
}

char* copyString(const char* s) {
    auto length = std::strlen(s) + 1;
    auto* copy = static_cast<char*>(mallocBlock(length));
    if (copy) {
        std::memcpy(copy, s, length);
    }
    return copy;
}

// X_XMLLogError. Linux 0x080ccde0 | Windows empty callback in CL_GameMain 0x00476c60
void logError(void*, const char* message, ...) {
#ifndef _WIN32
    std::va_list args;
    va_start(args, message);
    std::vfprintf(stderr, message, args);
    va_end(args);
#else
    (void)message;
#endif
}
}

// X_InitXML. Linux 0x080ccc10 | Windows in CL_GameMain 0x00476c60
void initialize() {
    static std::once_flag installed;
    std::call_once(installed, [] {
        xmlCheckVersion(LIBXML_VERSION);
        xmlMemSetup(freeBlock, mallocBlock, reallocBlock, copyString);
    });
    xmlSetGenericErrorFunc(nullptr, logError);
}
} // namespace x3fl::text::xml

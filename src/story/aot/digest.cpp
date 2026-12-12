#include "story/execution.hpp"
#include "story/program.hpp"

#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#else
#include <openssl/evp.h>
#endif

namespace x3fl::story::aot {

std::optional<Digest> digest(const Program& program) {
    // The linked CODE includes native IDs and switch targets. A replacement can
    // also change entry points or call arity while leaving those bytes intact.
    // Sort by PC and arity so symbol sort ties on the host and target agree.
    using Record = std::array<std::uint32_t, 2>;
    static_assert(std::endian::native == std::endian::little && sizeof(Record) == 8);
    std::vector<Record> methods(1);
    for (const auto& type : program.classes) {
        for (const auto& method : type.ownMethods) {
            methods.push_back({method.entry, static_cast<std::uint32_t>(method.argumentCount)});
        }
    }
    std::sort(methods.begin() + 1, methods.end());
    methods[0] = {static_cast<std::uint32_t>(program.code.size()),
                  static_cast<std::uint32_t>(methods.size() - 1)};
    const auto header = std::as_bytes(std::span(methods));
    Digest result;
#ifdef _WIN32
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    DWORD size = static_cast<DWORD>(result.size());
    if (header.size() > UINT32_MAX ||
        !CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        return {};
    }
    const bool ok = CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) &&
                    CryptHashData(hash, reinterpret_cast<const BYTE*>(header.data()),
                                  static_cast<DWORD>(header.size()), 0) &&
                    CryptHashData(hash, program.code.data(), static_cast<DWORD>(program.code.size()), 0) &&
                    CryptGetHashParam(hash, HP_HASHVAL, result.data(), &size, 0) && size == result.size();
    if (hash) {
        CryptDestroyHash(hash);
    }
    CryptReleaseContext(provider, 0);
#else
    auto* ctx = EVP_MD_CTX_new();
    unsigned size = 0;
    const bool ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
                    EVP_DigestUpdate(ctx, header.data(), header.size()) == 1 &&
                    EVP_DigestUpdate(ctx, program.code.data(), program.code.size()) == 1 &&
                    EVP_DigestFinal_ex(ctx, result.data(), &size) == 1 && size == result.size();
    EVP_MD_CTX_free(ctx);
#endif
    return ok ? std::optional{result} : std::nullopt;
}

} // namespace x3fl::story::aot

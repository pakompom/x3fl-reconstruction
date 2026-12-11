#include "signatures.hpp"

#include "../vfs/asset_store.hpp"
#include "native_commands.hpp"

#include <algorithm>
#include <limits>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#else
#include <openssl/evp.h>
#include <openssl/x509.h>
#endif

namespace x3fl::story {
namespace {
using Bytes = std::vector<std::uint8_t>;
using Span = std::span<const std::uint8_t>;
using View = std::string_view;
constexpr View kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// S_VerifyStory's embedded PUBLICKEYBLOB. Linux 0x081c6c60 decoded by 0x081696f0 | Windows in 0x004f9360
constexpr std::array<std::uint8_t, 276> kStoryPublicKey{
    0x06, 0x02, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x52, 0x53, 0x41, 0x31, 0x00, 0x08, 0x00, 0x00, 0x01,
    0x00, 0x01, 0x00, 0x29, 0xcb, 0x35, 0x7f, 0xcc, 0x52, 0x6b, 0xa7, 0x2e, 0xc6, 0x51, 0x76, 0x2f, 0xaf,
    0x8b, 0x92, 0x81, 0x01, 0x58, 0xfa, 0x8d, 0x20, 0xa7, 0xa8, 0x2c, 0xff, 0xb2, 0xa4, 0x66, 0xdf, 0xfd,
    0x9c, 0x70, 0x17, 0xa2, 0x4d, 0x1e, 0x3e, 0xed, 0x18, 0xcd, 0xa9, 0xef, 0x93, 0x22, 0x8b, 0xf5, 0xcb,
    0xdc, 0x67, 0x1e, 0x16, 0xce, 0xa0, 0x3d, 0xc8, 0xd0, 0xc9, 0xf2, 0x77, 0x31, 0x12, 0xab, 0x75, 0x2c,
    0x59, 0xe1, 0xc7, 0x3f, 0x43, 0x4b, 0x6a, 0x94, 0xb4, 0x5f, 0xd0, 0xf3, 0xc9, 0x7a, 0x2d, 0xa0, 0xe2,
    0xa6, 0x51, 0x29, 0xaf, 0xb4, 0x92, 0x03, 0xd9, 0xc9, 0x98, 0xb9, 0xf0, 0xde, 0x92, 0xa7, 0xa3, 0x89,
    0xdd, 0x22, 0xec, 0x28, 0x16, 0x59, 0xba, 0xdf, 0x1c, 0xd1, 0xed, 0x7e, 0xfb, 0x4a, 0xf5, 0xbd, 0xf7,
    0xa4, 0x0e, 0x14, 0xae, 0x6b, 0x0e, 0xba, 0xa9, 0xe5, 0x12, 0xca, 0xbb, 0x9e, 0x8c, 0xc9, 0x70, 0x38,
    0xcd, 0xf2, 0x64, 0x00, 0x42, 0xf2, 0xe8, 0x6d, 0xbf, 0x8c, 0x69, 0xe6, 0xc6, 0x87, 0x91, 0xcf, 0xf8,
    0x31, 0x80, 0xe5, 0x01, 0x05, 0x39, 0xc3, 0x91, 0x81, 0x43, 0xc1, 0xcf, 0x0c, 0x14, 0xc3, 0x26, 0xc0,
    0xce, 0x7e, 0xc2, 0x11, 0x1c, 0x2f, 0x8c, 0x1f, 0x69, 0x68, 0xd1, 0x84, 0x8b, 0x55, 0x64, 0xc3, 0xb2,
    0xee, 0x06, 0x54, 0xaf, 0xe1, 0x8d, 0x90, 0x82, 0xc3, 0x5f, 0x36, 0xff, 0x61, 0x2a, 0x72, 0x22, 0x32,
    0x36, 0xc3, 0xa7, 0x90, 0xd7, 0xc9, 0x04, 0x68, 0xc7, 0xa9, 0xe0, 0xc6, 0x7c, 0x82, 0x25, 0xd7, 0xc6,
    0x0c, 0xdd, 0x46, 0xb7, 0xc1, 0x0e, 0xf5, 0x0e, 0x04, 0xf0, 0x6a, 0x2b, 0x8e, 0x2c, 0x67, 0x17, 0x99,
    0x1c, 0xf1, 0xcf, 0x39, 0x67, 0x49, 0x00, 0x96, 0xa1, 0x26, 0x61, 0x89, 0x05, 0xe7, 0xa8, 0x11, 0x97,
    0x71, 0x6e, 0xe0, 0xbd,
};

// S_DecodeBase64. Linux 0x08168ac0 | Windows 0x004f8050
Bytes decodeSignature(View input) {
    if (input.empty() || input.size() % 4) {
        return {};
    }
    auto length = input.size() / 4 * 3;
    if (input[input.size() - 2] == '=') {
        length -= 2;
    } else if (input.back() == '=') {
        --length;
    }
    Bytes result(length);
    auto digit = [](char c) -> unsigned {
        auto pos = kAlphabet.find(c);
        // ORIGINAL_BEHAVIOR: Nonalphabet characters decode to zero sextets, including whitespace.
        return pos == View::npos ? 0 : static_cast<unsigned>(pos);
    };
    for (std::size_t at = 0, n = 0; at < input.size(); at += 4) {
        unsigned bits = digit(input[at]) << 18 | digit(input[at + 1]) << 12 | digit(input[at + 2]) << 6 |
                        digit(input[at + 3]);
        if (n < length) {
            result[n++] = std::uint8_t(bits >> 16);
        }
        if (input[at + 2] == '=') {
            break;
        }
        if (n < length) {
            result[n++] = std::uint8_t(bits >> 8);
        }
        if (input[at + 3] == '=') {
            break;
        }
        if (n < length) {
            result[n++] = std::uint8_t(bits);
        }
    }
    return result;
}

// S_EncodeBase64. Linux 0x08168970 | Windows 0x004f7f30
std::string encodeDigest(Span data) {
    std::string result;
    for (std::size_t i = 0; i < data.size(); i += 3) {
        auto left = data.size() - i;
        unsigned bits = unsigned(data[i]) << 16;
        if (left > 1) {
            bits |= unsigned(data[i + 1]) << 8;
        }
        if (left > 2) {
            bits |= data[i + 2];
        }
        result += kAlphabet[bits >> 18];
        result += kAlphabet[(bits >> 12) & 63];
        result += left > 1 ? kAlphabet[(bits >> 6) & 63] : '=';
        result += left > 2 ? kAlphabet[bits & 63] : '=';
    }
    return result;
}

#ifndef _WIN32
std::uint32_t readLE(Span data) {
    return std::uint32_t(data[0]) | std::uint32_t(data[1]) << 8 | std::uint32_t(data[2]) << 16 |
           std::uint32_t(data[3]) << 24;
}

// Encode the two native RSA public numbers for the OpenSSL public-key decoder.
Bytes der(std::uint8_t tag, Span contents) {
    Bytes result{tag};
    auto n = contents.size();
    if (n < 128) {
        result.push_back(static_cast<std::uint8_t>(n));
    } else {
        std::array<std::uint8_t, sizeof(n)> size{};
        auto i = size.end();
        for (auto rest = n; rest; rest >>= 8) {
            *--i = static_cast<std::uint8_t>(rest);
        }
        result.push_back(static_cast<std::uint8_t>(0x80 | (size.end() - i)));
        result.insert(result.end(), i, size.end());
    }
    result.insert(result.end(), contents.begin(), contents.end());
    return result;
}

Bytes derUnsigned(Span littleEndian) {
    while (littleEndian.size() > 1 && !littleEndian.back()) {
        littleEndian = littleEndian.first(littleEndian.size() - 1);
    }
    Bytes value;
    if (littleEndian.back() & 0x80) {
        value.push_back(0);
    }
    value.insert(value.end(), littleEndian.rbegin(), littleEndian.rend());
    return der(2, value);
}

using PublicKey = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;

PublicKey importPublicKey(Span blob) {
    // Linux reads the size, exponent and little-endian modulus from the CryptoAPI layout.
    if (blob.size() < 20) {
        return {nullptr, EVP_PKEY_free};
    }
    auto length = readLE(blob.subspan(12)) / 8;
    if (!length || length > blob.size() - 20 || blob[19] & 0x80) {
        return {nullptr, EVP_PKEY_free};
    }
    auto numbers = derUnsigned(blob.subspan(20, length));
    auto exponent = derUnsigned(blob.subspan(16, 4));
    numbers.insert(numbers.end(), exponent.begin(), exponent.end());
    auto key = der(0x30, numbers);
    key.insert(key.begin(), 0); // BIT STRING unused-bit count
    auto bits = der(3, key);
    Bytes info{0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01, 0x05, 0x00};
    info.insert(info.end(), bits.begin(), bits.end());
    auto encoded = der(0x30, info);
    const unsigned char* cursor = encoded.data();
    return {d2i_PUBKEY(nullptr, &cursor, static_cast<long>(encoded.size())), EVP_PKEY_free};
}
#endif

View trimmedSection(View text, View open, View close) {
    auto first = text.find(open);
    auto last = text.find(close);
    if (first == View::npos || last == View::npos || first + open.size() > last) {
        return {};
    }
    auto body = text.substr(first + open.size(), last - first - open.size());
    auto begin = body.find_first_not_of(" \t\r\n");
    if (begin == View::npos) {
        return {};
    }
    return body.substr(begin, body.find_last_not_of(" \t\r\n") - begin + 1);
}

Span bytes(View text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

} // namespace

// S_VerifyData. Linux 0x081693a0 | Windows 0x004f90c0
std::optional<std::string> verifyData(Span data, View signature, Span publicKey) {
    if (data.empty() || publicKey.empty()) {
        return {};
    }
    auto decoded = decodeSignature(signature);
    if (decoded.empty()) {
        return {};
    }
    std::array<std::uint8_t, 16> digest{};
#ifdef _WIN32
    if (data.size() > MAXDWORD || publicKey.size() > MAXDWORD || decoded.size() > MAXDWORD) {
        return {};
    }
    HCRYPTPROV provider{};
    HCRYPTKEY key{};
    HCRYPTHASH hash{};
    DWORD size = static_cast<DWORD>(digest.size());
    if (!CryptAcquireContextA(&provider, nullptr, MS_DEF_PROV_A, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        return {};
    }
    bool ok =
        CryptImportKey(provider, publicKey.data(), static_cast<DWORD>(publicKey.size()), 0, 0, &key) &&
        CryptCreateHash(provider, CALG_MD5, 0, 0, &hash) &&
        CryptHashData(hash, data.data(), static_cast<DWORD>(data.size()), 0) &&
        CryptVerifySignatureA(hash, decoded.data(), static_cast<DWORD>(decoded.size()), key, nullptr, 0) &&
        CryptGetHashParam(hash, HP_HASHVAL, digest.data(), &size, 0) && size == digest.size();
    if (hash) {
        CryptDestroyHash(hash);
    }
    if (key) {
        CryptDestroyKey(key);
    }
    CryptReleaseContext(provider, 0);
    if (!ok) {
        return {};
    }
#else
    auto key = importPublicKey(publicKey);
    if (!key) {
        return {};
    }
    std::reverse(decoded.begin(),
                 decoded.end()); // CryptoAPI stores RSA signatures least-significant byte first.
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> verifier(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!verifier || EVP_DigestVerifyInit(verifier.get(), nullptr, EVP_md5(), nullptr, key.get()) != 1 ||
        EVP_DigestVerify(verifier.get(), decoded.data(), decoded.size(), data.data(), data.size()) != 1) {
        return {};
    }
    unsigned size{};
    if (EVP_Digest(data.data(), data.size(), digest.data(), &size, EVP_md5(), nullptr) != 1 ||
        size != digest.size()) {
        return {};
    }
#endif
    return encodeDigest(digest);
}

// S_VerifyStory. Linux 0x081696f0 | Windows 0x004f9360
bool verifyStory(const vfs::AssetStore& assets, Span normalizedImage, StorySignaturePlatform platform) {
    auto manifest = assets.readRaw("addon2/x3files.xml");
    if (!manifest || manifest->empty()) {
        return false;
    }
    View xml(reinterpret_cast<const char*>(manifest->data()), manifest->size());
    xml = xml.substr(0, xml.find('\0'));
    auto data = trimmedSection(xml, "<data>", "</data>");
    auto signature = trimmedSection(xml, "<signature>", "</signature>");
    if (!verifyData(bytes(data), signature, kStoryPublicKey)) {
        return false;
    }
    // ORIGINAL_BUG: [port] Linux omits the addon2 directory in this exact match.
    // The shipped FL manifest uses the Windows spelling.
    constexpr View kLinuxEntry = R"(val="L\x3story.obj" /><sval type="string" val=")";
    constexpr View kWindowsEntry = R"(val="addon2\L\x3story.obj" /><sval type="string" val=")";
    auto prefix = platform == StorySignaturePlatform::Windows ? kWindowsEntry : kLinuxEntry;
    auto pos = data.find(prefix);
    if (pos == View::npos) {
        return false;
    }
    auto tail = data.substr(pos + prefix.size());
    auto end = tail.find("\" />");
    return end != View::npos && verifyData(normalizedImage, tail.substr(0, end), kStoryPublicKey).has_value();
}

// SE_VerifyData and SE_SignGameStats. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> dispatchSignatureCommand(const Program& p, const vfs::AssetStore& assets,
                                                     std::uint16_t command, std::span<const Value> args,
                                                     const StatsSigner& signer) {
    if (command != SE_VerifyData && command != SE_SignGameStats) {
        return {};
    }
    Value result = std::int32_t{0};
    auto text = args.empty() ? std::nullopt : stringValue(p, args[0]);
    if (text && !text->empty()) {
        if (command == SE_VerifyData && args.size() == 3) {
            auto signature = stringValue(p, args[1]);
            auto key = args[2].getIf<ArrayRef>();
            if (signature && !signature->empty() && key && *key && !(*key)->elements.empty()) {
                Bytes blob;
                blob.reserve((*key)->elements.size());
                for (const auto& cell : (*key)->elements) {
                    blob.push_back(static_cast<std::uint8_t>(inlineWord(cell)));
                }
                if (auto digest = verifyData(bytes(*text), *signature, blob)) {
                    result = std::move(*digest);
                }
            }
        } else if (command == SE_SignGameStats && args.size() == 1) {
            if (!p.verified || !verifyStory(assets, p.verificationImage)) {
                result = std::string{};
            } else if (!signer) {
                return {}; // The original signing provider is a host dependency.
            } else if (auto signedStats = signer(*text)) {
                result = std::move(*signedStats);
            }
        }
    }
    return nativeReturn(std::move(result));
}

} // namespace x3fl::story

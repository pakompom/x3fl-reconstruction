#include "samples.hpp"

#include "../game_profile.hpp"
#include "../vfs/asset_store.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <utility>

namespace x3fl::audio {
namespace {

std::uint16_t little16(const std::uint8_t* p) {
    return std::uint16_t(p[0]) | (std::uint16_t(p[1]) << 8);
}

std::uint32_t little32(const std::uint8_t* p) {
    return little16(p) | (std::uint32_t(little16(p + 2)) << 16);
}

// Linux 0x081af8e0 | Windows 0x0057bec0
constexpr types::NameValue kEffectFlagNames[] = {{"SFX_LOOP", EffectFlag::Looping},
                                                 {"SFX_ONE_MEM_BLOCK", EffectFlag::OneMemoryBlock},
                                                 {"SFX_INTERPOLATE", EffectFlag::Interpolate},
                                                 {"SFX_DSIK", EffectFlag::Disk},
                                                 {"SFX_TOBECONTINUED", EffectFlag::Continued},
                                                 {"SFX_3DCONTROL", EffectFlag::Control3D},
                                                 {"SFX_AUTOFREE", EffectFlag::AutoFree},
                                                 {"NULL", 0}};

} // namespace

// Linux 0x080c3220, 0x081820d0, 0x080c33f0 | Windows 0x00511540, 0x005116c0
std::optional<Sample> readWave(std::span<const std::uint8_t> wave, std::uint16_t flags) {
    // ORIGINAL_DEVIATION: Both builds read header fields before checking the input size and
    // trust the data chunk's declared payload length. Reject truncated headers and chunks.
    if (wave.size() <= 72 || std::memcmp(wave.data(), "RIFF", 4) ||
        std::memcmp(wave.data() + 8, "WAVEfmt ", 8) || little32(wave.data() + 20) != 0x00010001 ||
        std::uint64_t(little32(wave.data() + 4)) + 8 > wave.size()) {
        return std::nullopt;
    }

    // ORIGINAL_BUG: Scanning starts at byte 36 regardless of fmt length, omits RIFF word
    // padding, and only looks for a chunk while at least 37 trailing bytes remain.
    std::size_t at = 36;
    while (at < wave.size() - 36) {
        std::uint32_t size = little32(wave.data() + at + 4);
        if (size > wave.size() - at - 8) {
            return std::nullopt;
        }
        if (!std::memcmp(wave.data() + at, "data", 4)) {
            Sample sample;
            sample.pcmRecord = system::RecordCharge<0, 72>(true);
            auto bits = little16(wave.data() + 34);
            if (bits == 8 || bits == 16) {
                if (flags & EffectFlag::Control3D) {
                    sample.pcmFlags |= PcmFlag::Control3D;
                }
                if (bits == 16) {
                    sample.pcmFlags |= PcmFlag::SixteenBit;
                }
            }
            // ORIGINAL_BEHAVIOR: Unsupported sample widths fall through with zeroed PCM flags.
            sample.bytesPerSample = sample.pcmFlags & PcmFlag::SixteenBit ? 2 : 1;
            // ORIGINAL_BEHAVIOR: Both backends use only the low 16 bits of the WAV rate;
            // the 1024 fallback applies to playback timing, not the uploaded PCM format.
            sample.sourceRate = little16(wave.data() + 24);
            sample.sampleRate = sample.sourceRate ? sample.sourceRate : 1024;
            sample.flags = flags | EffectFlag::Disk;
            if (size > 0x80000) {
                // ORIGINAL_BEHAVIOR: The entire sample is copied even after marking it for
                // continuation. The number of bytes remaining to stream is therefore zero.
                sample.pcmFlags |= PcmFlag::Continued;
                sample.flags |= EffectFlag::Continued;
            }
            auto bytes = wave.subspan(at + 8, size);
            sample.pcm.assign(bytes.begin(), bytes.end());
            return sample;
        }
        at += 8 + std::size_t(size);
    }
    return std::nullopt;
}

// Linux 0x0809aa20, 0x080c33f0 | Windows 0x004b6970, 0x005116c0
std::optional<Sample> openSample(const vfs::AssetStore& assets, int id, std::uint16_t flags, int language) {
    char name[64];
    if (id < 0) {
        auto magnitude = std::bit_cast<std::int32_t>(0u - std::uint32_t(id));
        std::snprintf(name, sizeof name, "%sT/%06d", gameProfile().prefix, magnitude);
    } else {
        std::snprintf(name, sizeof name, "S/%03d", id);
    }
    system::RecordCharge<0, 36> buffer(true);
    auto data = assets.readPreferred(name, "wav", language);
    auto result = data ? readWave(*data, flags) : std::nullopt;
    if (result) {
        result->bufferRecord = std::move(buffer);
    }
    return result;
}

// Linux 0x0809b5c0 | Windows 0x004b71f0
bool SoundDefinitions::read(types::EgoReader* in) {
    pools = {};
    if (!in || in->integer() < 1) {
        return false;
    }
    while (!in->failed()) {
        int pool = in->integer() / 100;
        if (in->failed()) {
            break;
        }
        // ORIGINAL_BEHAVIOR: An out-of-range pool consumes just its ID. The next token is
        // interpreted as another pool ID rather than a row count.
        if (pool < 0 || pool >= int(pools.size())) {
            continue;
        }
        int count = in->integer();
        auto& rows = pools[pool];
        Pool{}.swap(rows);
        if (count > 0) {
            try {
                // ORIGINAL_BEHAVIOR: A parse error leaves later sound IDs addressable.
                // Preallocate only the 100 slots reachable by ID in each pool.
                rows.resize(std::min(count, 100));
            } catch (const std::bad_alloc&) {
                return false;
            }
        }
        for (int i = 0; i < count; ++i) {
            auto& definition = std::size_t(i) < rows.size() ? rows[i] : rows.emplace_back();
            definition.priority = static_cast<std::int16_t>(in->integer());
            definition.volume = in->integer();
            definition.flags = in->flags(kEffectFlagNames);
            definition.pitchMin = in->integer();
            definition.pitchMax = in->integer();
            definition.volumeVariation = in->integer();
            definition.minDistance = in->integer();
            if (in->failed()) {
                return false;
            }
        }
    }
    return true;
}

bool SoundDefinitions::load(const vfs::AssetStore& assets, int language) {
    auto bytes = assets.readPreferred(gamePath("types/Sounds"), "pck txt", language);
    if (!bytes) {
        return read(nullptr);
    }
    types::EgoReader in(types::terminateUnpackedText(*bytes));
    return read(&in);
}

// Linux 0x0809c310, 0x0809c380 | Windows 0x004b7ae0, 0x004b7b30
const SoundDefinition* SoundDefinitions::find(int id) const {
    if (id < 0 || id > 1299) {
        return nullptr;
    }
    const auto& pool = pools[id / 100];
    const auto index = static_cast<std::size_t>(id % 100);
    return index < pool.size() ? &pool[index] : nullptr;
}

SoundDefinition* SoundDefinitions::find(int id) {
    return const_cast<SoundDefinition*>(std::as_const(*this).find(id));
}

int SoundDefinitions::volume(int id) const {
    auto* definition = find(id);
    return definition ? definition->volume : 0;
}

std::uint32_t SoundDefinitions::flags(int id) const {
    auto* definition = find(id);
    return definition ? definition->flags : 0;
}

} // namespace x3fl::audio

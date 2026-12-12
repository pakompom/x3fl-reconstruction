#include "sound_system.hpp"

#include "../movie/movie_system.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace x3fl::audio {
using engine3d::add;
using engine3d::sub;
using engine3d::wrap;

// Linux 0x0809a090 | Windows 0x004b61c0
SoundSystem::SoundSystem(const vfs::AssetStore& assets, system::GameRandom& random, const std::int32_t& time,
                         ChannelOutput& output, movie::MovieSystem& movies, IntegerReply reply,
                         SoundSettings settings, Initialization init, MixerVolumes* sharedVolumes)
    : language(settings.language), assets_(assets), random_(random), now_(time), output_(output),
      movies_(movies), reply_(std::move(reply)), settings_(settings),
      volumes_(sharedVolumes ? *sharedVolumes : settings_) {
    settings_.channelCount = std::clamp(settings_.channelCount, 0, 32);
    if (init == Initialization::Immediate && !SFX_Init()) {
        throw std::bad_alloc();
    }
}

// Linux 0x0809a090 | Windows 0x004b61c0
bool SoundSystem::SFX_Init() {
    if (state_) {
        return true;
    }
    try {
        auto state = system::makeRecord<EffectsState, 9, 0x11c>();
        for (auto& slot : state->channels) {
            slot = system::makeRecord<Channel, 9, 20>();
        }
        state_ = std::move(state);
    } catch (const std::bad_alloc&) {
        return false;
    }
    setMasterVolume(volumes_.masterVolume);
    return true;
}

void SoundSystem::notify(ReplyAddress address, int result) {
    if (reply_) {
        reply_(address, result);
    }
}

// Linux 0x0809a6f0, 0x0809a9f0 | Windows inlined in 0x004b6d50
SoundSystem::Cached* SoundSystem::findSample(int id) {
    auto it = std::find_if(samples_.begin(), samples_.end(),
                           [id](const Cached& cachedSample) { return cachedSample.id == id; });
    return it == samples_.end() ? nullptr : &*it;
}

// Linux 0x0809aa20 | Windows 0x004b6970
SoundSystem::Cached* SoundSystem::load(int id, std::uint16_t flags) {
    if (!state_ || (settings_.deviceFlags & DeviceFlag::NoEffects)) {
        return nullptr;
    }
    if (auto* existing = findSample(id)) {
        return existing;
    }
    if (!(settings_.deviceFlags & DeviceFlag::EffectsEnabled)) {
        return nullptr;
    }
    decltype(samples_) pending;
    try {
        auto entry = pending.emplace(pending.begin(), id, nullptr, flags, now_);
        if (auto sample = openSample(assets_, id, flags, settings_.language)) {
            entry->sample = std::make_shared<Sample>(std::move(*sample));
            samples_.splice(samples_.begin(), pending, entry);
            return &*entry;
        }
    } catch (const std::bad_alloc&) {
    }
    return nullptr;
}

// Linux 0x0809ab60 | Windows inlined in 0x004b8810
bool SoundSystem::loadEffectSample(int id) {
    auto* entry = load(id, static_cast<std::uint16_t>(definitions.flags(id)));
    if (!entry) {
        return false;
    }
    entry->sample->volume = static_cast<std::int16_t>(definitions.volume(id));
    return true;
}

bool SoundSystem::loadDefinitionSample(int id, SoundDefinition& definition) {
    auto* cached = load(id, static_cast<std::uint16_t>(definition.flags));
    if (!cached) {
        return false;
    }
    const auto& sample = *cached->sample;
    // ORIGINAL_BUG: The duration assumes 16-bit mono even for an 8-bit sample.
    definition.loadedDurationMs =
        engine3d::truncateToWord(double(sample.pcm.size()) / sample.sampleRate * 500.0);
    return true;
}

// Linux 0x0809b8a0 | Windows eager-load routine has no retained call to SFX_LoadSample
void SoundSystem::preload() {
    // ORIGINAL_BEHAVIOR: [dead] Linux has no callers for this helper. Even
    // samples without AutoFree are loaded on demand.
    for (std::size_t p = 0; p < definitions.pools.size(); ++p) {
        auto& pool = definitions.pools[p];
        for (std::size_t n = 0; n < pool.size(); ++n) {
            if (!(pool[n].flags & EffectFlag::AutoFree)) {
                loadDefinitionSample(int(100 * p + n), pool[n]);
            }
        }
    }
}

// Linux 0x0809b970 | Windows 0x004b74d0 (XS_UnloadSounds)
void SoundSystem::unloadDefinitions() {
    for (std::size_t p = 0; p < definitions.pools.size(); ++p) {
        auto& pool = definitions.pools[p];
        for (std::size_t n = 0; n < pool.size(); ++n) {
            if (!pool[n].loadedDurationMs) {
                continue;
            }
            int id = int(100 * p + n);
            while (stopSample(id)) {
            }
            freeSample(id);
            pool[n].loadedDurationMs.reset();
        }
    }
}

// Linux 0x0809b520, 0x0809bac0, 0x0809bd20 | Windows 0x004b7170, 0x004b7660, 0x004b77d0
SoundDefinition* SoundSystem::loadDefinition(int id) {
    auto* definition = definitions.find(id);
    if (!definition || (definition->flags & EffectFlag::LoadFailed)) {
        return nullptr;
    }
    if (!definition->loadedDurationMs && !loadDefinitionSample(id, *definition)) {
        definition->flags |= EffectFlag::LoadFailed;
        return nullptr;
    }
    return definition;
}

int SoundSystem::duration(int id) {
    auto* definition = loadDefinition(id);
    return definition ? *definition->loadedDurationMs : 0;
}

// Linux 0x0809af50 | Windows 0x004b6cd0
bool SoundSystem::freeSample(int id) {
    return samples_.remove_if([id](const Cached& cachedSample) { return cachedSample.id == id; }) != 0;
}

// Linux 0x0809aef0 | Windows 0x004b6c80
int SoundSystem::findChannel(int id) const {
    if (!state_) {
        return -1;
    }
    for (int i = 0; i < settings_.channelCount; ++i) {
        if (channel(i).sampleId == id && channel(i).priority) {
            return i;
        }
    }
    return -1;
}

bool SoundSystem::playing(int id) const {
    return findChannel(id) >= 0;
}

// Linux 0x0809b010 | Windows 0x004b6d50
int SoundSystem::selectChannel(int id, int priority) const {
    if (!state_) {
        return -1;
    }
    int free = -1;
    int minimum = INT16_MAX;
    for (int i = 0; i < settings_.channelCount; ++i) {
        const auto& channelState = channel(i);
        if (!channelState.priority) {
            if (channelState.sampleId == id) {
                return i;
            }
            if (free == -1) {
                free = i;
            }
        }
        minimum = std::min(minimum, int(channelState.priority));
    }
    if (free >= 0 || priority < minimum) {
        return free;
    }
    int remaining = INT32_MAX;
    int chosen = -1;
    for (int i = 0; i < settings_.channelCount; ++i) {
        const auto& channelState = channel(i);
        int timeLeft = sub(channelState.finishMs, now_);
        if (channelState.priority == minimum && timeLeft < remaining) {
            remaining = timeLeft;
            chosen = i;
        }
    }
    return chosen;
}

// Linux 0x0809a530 | Windows 0x004b65c0
SoundPlayResult SoundSystem::start(ReplyAddress caller, Cached& entry, int bytes, int rate, int index,
                                   int volume, int priority, std::int16_t pan) {
    auto& channelState = channel(index);
    channelState.repeat = bytes < 0;
    int frames = channelState.repeat ? bytes : bytes / entry.sample->bytesPerSample;
    // ORIGINAL_DEVIATION: Both builds divide by zero for a finite sample with zero playback
    // rate. Reject it and reply with failure instead.
    if (!channelState.repeat && !rate) {
        return {-1, 0};
    }
    channelState.finishMs = channelState.repeat ? 0 : add(now_, wrap(std::int64_t(1000) * frames / rate));
    channelState.priority = static_cast<std::int16_t>(priority ? priority : 1);
    channelState.sampleId = entry.id;
    channelState.reply = caller;
    if (reversePanning) {
        pan = static_cast<std::int16_t>(128 - pan);
    }
    if ((settings_.deviceFlags & (DeviceFlag::EffectsEnabled | DeviceFlag::NoEffects)) ==
            DeviceFlag::EffectsEnabled &&
        output_.play(entry.sample, index, frames, rate, volume, pan, volumes_.effectsVolume)) {
        return {index, std::nullopt};
    }
    channelState.priority = 0;
    channelState.reply = {};
    channelState.sampleId = 0;
    return {-1, 0};
}

// Linux 0x0809b010 | Windows 0x004b6d50
SoundPlayResult SoundSystem::playSample(ReplyAddress caller, int id, int bytes, int pitch, int volume,
                                        int priority, std::int16_t pan) {
    if (!state_) {
        return {-1, 0};
    }
    int index = selectChannel(id, priority);
    if (index < 0) {
        if (dummyChannel().priority) {
            dummyChannel().priority = 0;
            notify(dummyChannel().reply, 1);
        }
        dummyChannel() = {caller, add(now_, 500), id, static_cast<std::int16_t>(priority), false};
        return {-1, std::nullopt};
    }

    auto& channelState = channel(index);
    if (channelState.priority > 0) {
        notify(channelState.reply, 1);
        if (auto* previous = findSample(channelState.sampleId)) {
            previous->lastUsedMs = now_;
        }
        if (channelState.sampleId < 0) {
            freeSample(channelState.sampleId);
            channelState.sampleId = 0;
            // ORIGINAL_BUG: The preemption path clears the ID before releasing matching channels.
            releaseChannels(0);
        }
        channelState.reply = {};
    }

    auto* entry = findSample(id);
    if (!entry) {
        loadEffectSample(id);
        entry = findSample(id);
    }
    if (!entry) {
        if ((settings_.deviceFlags & (DeviceFlag::EffectsEnabled | DeviceFlag::NoEffects)) ==
            DeviceFlag::EffectsEnabled) {
            return {-1, 0};
        }
        // ORIGINAL_BUG: The silent fallback keeps a reused channel's old loop bit.
        channelState.finishMs = add(now_, 500);
        channelState.reply = caller;
        channelState.sampleId = id;
        channelState.priority = static_cast<std::int16_t>(priority);
        return {-1, std::nullopt};
    }

    int rate = entry->sample->sampleRate;
    if (pitch) {
        rate = engine3d::truncateToWord(double(rate) * std::exp(double(pitch) * 0.69314718 / 100.0));
    }
    if (!bytes) {
        bytes = static_cast<int>(entry->sample->pcm.size());
    }
    return start(caller, *entry, bytes, rate, index, volume, priority, pan);
}

// Linux 0x0809bac0, 0x0809bd20 | Windows 0x004b7660, 0x004b77d0
int SoundSystem::varyVolume(const SoundDefinition& definition, int volume) {
    if (volume < 0) {
        volume = definition.volume < 0 ? 255 : definition.volume;
    }
    if (definition.volumeVariation > 0) {
        int limit = add(wrap(2LL * definition.volumeVariation), 1);
        int roll = static_cast<std::int16_t>(random_.X_RandomBounded(static_cast<std::int16_t>(limit)));
        int delta = sub(roll, definition.volumeVariation);
        // ORIGINAL_BEHAVIOR: The upper half of the roll leaves the volume unchanged.
        if (delta < 0) {
            volume = std::max(0, add(volume, wrap(std::int64_t(volume) * delta) / 100));
        }
    }
    return volume;
}

int SoundSystem::varyPitch(const SoundDefinition& definition) {
    if (definition.pitchMin >= definition.pitchMax) {
        return definition.pitchMin;
    }
    auto limit = static_cast<std::int16_t>(add(sub(definition.pitchMax, definition.pitchMin), 1));
    return add(definition.pitchMin, static_cast<std::int16_t>(random_.X_RandomBounded(limit)));
}

// Linux 0x0809ba80, 0x0809bac0 | Windows 0x004b7660
SoundPlayResult SoundSystem::playSound(ReplyAddress caller, int id, int pan, int volume) {
    auto* definition = loadDefinition(id);
    if (!definition) {
        return {0, 0};
    }
    volume = varyVolume(*definition, volume);
    int pitch = varyPitch(*definition);
#ifdef _WIN32
    // ORIGINAL_BEHAVIOR: [port] Windows forces 2D effects to center pan; Linux uses the supplied pan.
    pan = 64;
#endif
    auto play = playSample(caller, id, definition->flags & EffectFlag::Looping ? -1 : 0, pitch, volume,
                           definition->flags & EffectFlag::Control3D ? 255 : definition->priority,
                           static_cast<std::int16_t>(pan == -1 || !pan ? 64 : pan));
    return {1, play.immediateReply};
}

// Linux 0x0809bcf0, 0x0809bd20 | Windows 0x004b77d0; normalize helper 0x004b6130
SoundPlayResult SoundSystem::playSound3D(ReplyAddress caller, int id, const SpatialSource* location) {
    if (!definitions.find(id)) {
        return {0, 0};
    }
    auto* definition = loadDefinition(id);
    if (!definition) {
        return {-1, 0};
    }
    int volume = varyVolume(*definition, -1);
    int pitch = varyPitch(*definition);
    int pan = 64;
    if (location && location->listener) {
        auto distance = location->position - location->listener->position;
        if (distance.x || distance.y || distance.z) {
            pan = 64 + engine3d::dot(engine3d::normalize(distance), location->listener->right) / 2048;
        }
        int longestAxis = std::max({engine3d::wrappingAbs(distance.x), engine3d::wrappingAbs(distance.y),
                                    engine3d::wrappingAbs(distance.z)});
        int near = definition->minDistance ? definition->minDistance : 50000;
        volume = std::min(
            {volume, 255, engine3d::mulDiv(volume, sub(wrap(5LL * near), longestAxis), wrap(4LL * near))});
        // ORIGINAL_BEHAVIOR: A source beyond the audible range returns -1 without notifying the story task.
        if (volume <= 0) {
            return {-1, std::nullopt};
        }
    }
    return playSample(caller, id, definition->flags & EffectFlag::Looping ? -1 : 0, pitch, volume,
                      definition->priority, static_cast<std::int16_t>(pan));
}

// Linux 0x0809a270 | Windows 0x004b63a0
void SoundSystem::releaseChannels(int id) {
    for (int i = 0; i < settings_.channelCount; ++i) {
        auto& channelState = channel(i);
        if (channelState.sampleId != id) {
            continue;
        }
        channelState.priority = 0;
        notify(channelState.reply, 1);
        channelState.reply = {};
        if (!(settings_.deviceFlags & DeviceFlag::NoEffects)) {
            output_.release(i);
        }
        channelState.sampleId = 0;
    }
}

// Linux 0x0809ada0 | Windows 0x004b6b90
bool SoundSystem::stopChannel(int id, int index) {
    if (!state_) {
        return false;
    }
    if (index < 0 || index >= settings_.channelCount) {
        return false;
    }
    auto& channelState = channel(index);
    if (channelState.sampleId != id || !channelState.priority) {
        return false;
    }
    channelState.priority = 0;
    if (!(settings_.deviceFlags & DeviceFlag::NoEffects)) {
        output_.stop(index);
    }
    notify(channelState.reply, 1);
    channelState.reply = {};
    if (auto* cachedSample = findSample(id)) {
        cachedSample->lastUsedMs = now_;
    }
    if (id < 0) {
        freeSample(id);
        releaseChannels(id);
    }
    return true;
}

// Linux 0x0809acb0 | Windows 0x004b6b30
bool SoundSystem::stopSample(int id) {
    return stopChannel(id, findChannel(id));
}

// Linux 0x0809ad40 | Windows equivalent inlined in callers
void SoundSystem::stopAll() {
    if (!state_) {
        return;
    }
    for (int index = 0; index < settings_.channelCount; ++index) {
        stopChannel(channel(index).sampleId, index);
    }
}

// Linux 0x0809a330 | Windows standalone counterpart unconfirmed
void SoundSystem::purgeUnused() {
    samples_.remove_if([&](const Cached& cachedSample) { return !playing(cachedSample.id); });
}

// Linux 0x0809a720 | Windows 0x004b6750
void SoundSystem::update() {
    if (!state_) {
        return;
    }
    for (int i = 0; i < settings_.channelCount; ++i) {
        auto& channelState = channel(i);
        if (!channelState.priority || channelState.repeat ||
            (sub(now_, channelState.finishMs) <= 0 && !output_.idle(i))) {
            continue;
        }
        auto* cachedSample = findSample(channelState.sampleId);
        channelState.priority = 0;
        notify(channelState.reply, 1);
        if (cachedSample) {
            cachedSample->lastUsedMs = now_;
        }
        // Linux 0x0809abe0, 0x080c36d0 | Windows 0x004b6a50
        // ORIGINAL_BEHAVIOR: Wave decoding consumes the whole data chunk. The continuation path
        // always fails, including on samples flagged for streaming.
        if (channelState.sampleId < 0 ||
            (cachedSample && (cachedSample->sample->flags & EffectFlag::Continued))) {
            if (!(settings_.deviceFlags & DeviceFlag::NoEffects)) {
                output_.release(i);
            }
            const int id = channelState.sampleId;
            freeSample(id);
            channelState.sampleId = 0;
            releaseChannels(id);
        }
        channelState.reply = {};
        // ORIGINAL_BUG: The dummy's 500 ms deadline is never polled. It completes when
        // any real channel finishes or a new request displaces it.
        if (dummyChannel().priority) {
            dummyChannel().priority = 0;
            notify(dummyChannel().reply, 1);
        }
    }
    samples_.remove_if([&](const Cached& cachedSample) {
        return (cachedSample.flags & EffectFlag::AutoFree) && !playing(cachedSample.id) &&
               sub(now_, cachedSample.lastUsedMs) > 60000;
    });
}

// Linux 0x0809c570 | Windows 0x004b7d50
save::SoundState SoundSystem::saveState() const {
    save::SoundState state;
    if (!state_) {
        return state;
    }
    for (std::size_t i = 0; i < state.channels.size(); ++i) {
        state.channels[i] = {channel(i).priority, channel(i).reply.engine, channel(i).reply.call};
    }
    state.extra = {dummyChannel().priority, dummyChannel().reply.engine, dummyChannel().reply.call};
    return state;
}

} // namespace x3fl::audio

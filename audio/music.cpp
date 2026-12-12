#include "../movie/movie_system.hpp"
#include "sound_system.hpp"

#include <algorithm>

namespace x3fl::audio {
namespace ModuleFlag {
constexpr std::int16_t Persistent = 1u << 1;
}

bool SoundSystem::hasModule(int id) const {
    return id > 0 && id < int(modules_.size()) && modules_[id].handle;
}

// Linux 0x0809c780 | Windows 0x004b8170
int SoundSystem::loadModule(ReplyAddress caller, std::string_view filename) {
    if (settings_.deviceFlags & DeviceFlag::NoMusic) {
        return 0;
    }
    int id = static_cast<std::int16_t>(caller.call);
    if (caller.engine) {
        for (id = 1; id < int(modules_.size()) && hasModule(id); ++id) {
        }
    }
    if (id <= 0 || id >= int(modules_.size())) {
        return 0;
    }
    auto& module = modules_[id];
    // ORIGINAL_BUG: Both builds copy the name and flags without assigning a playback handle.
    // Loading again can select the very same slot, and PlayMOD still sees an empty handle.
    module.flags = 1;
    // ORIGINAL_DEVIATION: Retail overwrites a handle-less slot's filename without freeing it.
    // Release the host allocation while retaining the native memory charge.
    module.name.overwrite(filename, true);
    return id;
}

// Linux 0x0809c920 | Windows 0x004b8340
bool SoundSystem::playModule(std::int16_t id) {
    if ((settings_.deviceFlags & DeviceFlag::NoMusic) || !hasModule(id)) {
        return false;
    }
    currentModule_ = id;
    return true;
}

// Linux 0x0809cbf0 | Windows inlined in 0x004b8810
bool SoundSystem::stopModule() {
    if (settings_.deviceFlags & DeviceFlag::NoMusic) {
        return false;
    }
    currentModule_ = 0;
    return true;
}

// Linux 0x0809cc20 | Windows 0x004b8650
bool SoundSystem::freeModule(std::int16_t id) {
    if ((settings_.deviceFlags & DeviceFlag::NoMusic) || !hasModule(id)) {
        return false;
    }
    modules_[id].handle = false;
    modules_[id].name = {};
    return true;
}

// Linux 0x0809c9b0 | Windows 0x004b8410
bool SoundSystem::setModuleAttributes(std::int16_t id, std::int16_t flags) {
    if ((settings_.deviceFlags & DeviceFlag::NoMusic) || !hasModule(id)) {
        return false;
    }
    modules_[id].flags = flags;
    return true;
}

// Linux 0x0809ca40 | Windows 0x004b84d0
std::int16_t SoundSystem::moduleAttributes(std::int16_t id) const {
    return !(settings_.deviceFlags & DeviceFlag::NoMusic) && hasModule(id) ? modules_[id].flags : 0;
}

// Linux 0x0809c3f0 | Windows 0x004b7b80
void SoundSystem::clearLocation(bool includePersistent) {
    if (!state_) {
        return;
    }
    for (int i = 0; i < settings_.channelCount; ++i) {
        auto& channelState = channel(i);
        if (!channelState.priority) {
            continue;
        }
        if (!(settings_.deviceFlags & DeviceFlag::NoEffects)) {
            output_.release(i);
        }
        // ORIGINAL_BEHAVIOR: Clearing a location drops the priority without delivering a story result.
        channelState.priority = 0;
    }
    samples_.clear();
    if (includePersistent || !(modules_[currentModule_].flags & ModuleFlag::Persistent)) {
        currentModule_ = 0;
    }
    for (auto& module : modules_) {
        if (module.handle && (includePersistent || !(module.flags & ModuleFlag::Persistent))) {
            module = {};
        }
    }
}

// Linux 0x0809cac0 | Windows 0x004b8590
bool SoundSystem::setMusicVolume(std::int16_t volume) {
    if (settings_.deviceFlags & DeviceFlag::NoMusic) {
        return false;
    }
    volumes_.musicVolume = volume;
    movies_.setMusicVolume(volume, (settings_.deviceFlags & DeviceFlag::MovieMusic) != 0);
    return true;
}

// Linux 0x0809cb10, 0x0809cb40 | Windows inlined in 0x004b8810
void SoundSystem::setVoiceVolume(std::int16_t volume) {
    volumes_.voiceVolume = volume;
    movies_.setVoiceVolume(volume);
}

// Linux 0x0809cb50 | Windows inlined in 0x004b8810
bool SoundSystem::setEffectsVolume(std::int16_t volume) {
    // ORIGINAL_BUG: Disabling music also blocks changes to the effects and master volumes.
    if (settings_.deviceFlags & DeviceFlag::NoMusic) {
        return false;
    }
    volumes_.effectsVolume = volume;
    return true;
}

// Linux 0x0809cb80 | Windows 0x004b85c0
bool SoundSystem::setMasterVolume(std::int16_t volume) {
    if (settings_.deviceFlags & DeviceFlag::NoMusic) {
        return false;
    }
    volumes_.masterVolume = volume;
    if (settings_.deviceFlags & DeviceFlag::EffectsEnabled) {
        output_.setMasterVolume(volume);
    }
    setMusicVolume(volumes_.musicVolume);
    return true;
}

// Linux 0x0809ce70 | Windows 0x004b8810
void SoundSystem::setMusicType(int type) {
    settings_.deviceFlags &= ~(DeviceFlag::ModuleMusic | DeviceFlag::CdMusic | DeviceFlag::MovieMusic);
    if (type == 1) {
        settings_.deviceFlags |= DeviceFlag::ModuleMusic;
    }
    if (type == 2) {
        settings_.deviceFlags |= DeviceFlag::CdMusic;
    }
    if (type == 3) {
        settings_.deviceFlags |= DeviceFlag::MovieMusic;
    }
}

// Linux 0x0809cdb0, 0x0809cd50, 0x0809cd80 | Windows 0x004b8750
std::int16_t SoundSystem::privateInfo(std::uint16_t id) const {
    switch (id) {
    case 1201:
        return 0; // No platform sound-memory report in either FL build.
    case 1204:
        return 10;
    case 1205:
        return static_cast<std::int16_t>(std::count_if(modules_.begin() + 1, modules_.end(),
                                                       [](const Module& module) { return module.handle; }));
    case 1206:
        return static_cast<std::int16_t>(samples_.size());
    default:
        return 0;
    }
}

// Linux 0x0809ccc0 | Windows 0x004b86e0
void SoundSystem::cdFinished() {
    if (cdReply_) {
        notify(cdReply_, 1);
        cdReply_ = {};
    }
}

} // namespace x3fl::audio

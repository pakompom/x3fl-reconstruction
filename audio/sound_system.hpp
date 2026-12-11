#pragma once

#include "../engine3d/fixed_math.hpp"
#include "../save/sections.hpp"
#include "../system/game_string.hpp"
#include "../system/random.hpp"
#include "media_reply.hpp"
#include "mixer_volumes.hpp"
#include "samples.hpp"
#include "sound_flags.hpp"

#include <list>
#include <memory>

namespace x3fl::movie {
class MovieSystem;
}

namespace x3fl::audio {

struct SoundSettings : MixerVolumes {
    SoundSettings(std::uint32_t flags = 0, int master = 0, int effects = 0, int music = 0, int voice = 0,
                  std::int16_t language = 0, int channels = 32)
        : MixerVolumes{master, effects, music, voice}, deviceFlags(flags), language(language),
          channelCount(channels) {}

    std::uint32_t deviceFlags{};
    std::int16_t language{};
    int channelCount = 32;
};

class ChannelOutput {
public:
    virtual ~ChannelOutput() = default;
    virtual bool play(const std::shared_ptr<Sample>& sample, int channel, int frames, int rate, int volume,
                      std::int16_t pan, int effectsVolume) = 0;
    virtual void stop(int channel) = 0;
    virtual void release(int channel) = 0;
    virtual bool idle(int channel) = 0;
    virtual void setMasterVolume(std::int16_t volume) = 0;
    virtual void setRoom(int environment, int room) = 0;
};

struct SpatialSource {
    engine3d::Vec3 position;

    struct Listener {
        engine3d::Vec3 position;
        engine3d::Vec3 right;
    };

    // The first listener camera in the scene, excluding the source itself.
    std::optional<Listener> listener;
};

struct SoundPlayResult {
    int nativeValue;
    // A successful play normally suspends the caller until SFX_Vbi. The separate dummy
    // channel and inaudible 3D path can also leave the call pending with a -1 return.
    std::optional<int> immediateReply;
};

class SoundSystem {
public:
    enum class Initialization { Immediate, Deferred };
    SoundSystem(const vfs::AssetStore& assets, system::GameRandom& random, const std::int32_t& realTimeMs,
                ChannelOutput& output, movie::MovieSystem& movies, IntegerReply reply, SoundSettings settings,
                Initialization = Initialization::Immediate, MixerVolumes* sharedVolumes = nullptr);
    bool SFX_Init();
    SoundSystem(const SoundSystem&) = delete;
    SoundSystem& operator=(const SoundSystem&) = delete;

    SoundDefinitions definitions;
    void preload();
    void unloadDefinitions();
    bool loadEffectSample(int id);

    bool loadSample(int id, std::uint16_t flags) {
        return load(id, flags) != nullptr;
    }

    bool freeSample(int id);
    int duration(int id);
    bool playing(int id) const;
    int findChannel(int id) const;

    SoundPlayResult playSample(ReplyAddress caller, int id, int bytes, int pitch, int volume, int priority,
                               std::int16_t pan);
    SoundPlayResult playSound(ReplyAddress caller, int id, int pan = -1, int volume = -1);
    SoundPlayResult playSound3D(ReplyAddress caller, int id, const SpatialSource* source);
    bool stopSample(int id);
    bool stopChannel(int id, int channel);
    void stopAll();
    void clearLocation(bool includePersistent);
    void purgeUnused();
    void update();
    save::SoundState saveState() const;

    bool setMasterVolume(std::int16_t volume);
    bool setEffectsVolume(std::int16_t volume);
    bool setMusicVolume(std::int16_t volume);
    void setVoiceVolume(std::int16_t volume);

    void setDeviceFlags(std::uint32_t flags) {
        settings_.deviceFlags = flags;
    }

    const MixerVolumes& volumes() const {
        return volumes_;
    }

    std::uint32_t deviceFlags() const {
        return settings_.deviceFlags;
    }

    SoundSettings settings() const {
        auto current = settings_;
        static_cast<MixerVolumes&>(current) = volumes_;
        return current;
    }

    void setRoom(int environment, int room) {
        output_.setRoom(environment, room);
    }

    void setMusicType(int type);
    int loadModule(ReplyAddress caller, std::string_view filename);
    bool playModule(std::int16_t id);
    bool stopModule();
    bool freeModule(std::int16_t id);
    bool setModuleAttributes(std::int16_t id, std::int16_t flags);
    std::int16_t moduleAttributes(std::int16_t id) const;
    std::int16_t privateInfo(std::uint16_t id) const;
    void cdFinished();
    std::int16_t language{};
    std::int16_t reversePanning{};
    std::uint32_t scriptFlags{};

private:
    struct Cached {
        int id;
        std::shared_ptr<Sample> sample;
        std::uint16_t flags;
        std::int32_t lastUsedMs;
    };

    struct Channel {
        ReplyAddress reply{};
        int finishMs{};
        int sampleId{};
        std::int16_t priority{};
        bool repeat{};
    };

    struct Module {
        system::GameString<9> name;
        bool handle{};
        std::int16_t flags{};
    };

    const vfs::AssetStore& assets_;
    system::GameRandom& random_;
    const std::int32_t& now_;
    ChannelOutput& output_;
    movie::MovieSystem& movies_;
    IntegerReply reply_;
    SoundSettings settings_;
    MixerVolumes& volumes_;
    std::list<Cached, system::RecordAllocator<Cached, 9, 32>> samples_;

    struct EffectsState {
        std::array<system::RecordPtr<Channel, 9, 20>, 33> channels;
    };

    system::RecordPtr<EffectsState, 9, 0x11c> state_;

    Channel& channel(std::size_t i) {
        return *state_->channels[i];
    }

    const Channel& channel(std::size_t i) const {
        return *state_->channels[i];
    }

    Channel& dummyChannel() {
        return channel(32);
    }

    const Channel& dummyChannel() const {
        return channel(32);
    }

    std::array<Module, 11> modules_{};
    std::int16_t currentModule_{};
    ReplyAddress cdReply_{};

    Cached* findSample(int id);
    Cached* load(int id, std::uint16_t flags);
    SoundDefinition* loadDefinition(int id);
    bool loadDefinitionSample(int id, SoundDefinition& definition);
    void notify(ReplyAddress address, int result);
    int selectChannel(int id, int priority) const;
    SoundPlayResult start(ReplyAddress caller, Cached& sample, int bytes, int rate, int channel, int volume,
                          int priority, std::int16_t pan);
    void releaseChannels(int sampleId);
    int varyVolume(const SoundDefinition& definition, int volume);
    int varyPitch(const SoundDefinition& definition);
    bool hasModule(int id) const;
};

} // namespace x3fl::audio

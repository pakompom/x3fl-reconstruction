#pragma once

#include "../effects/particles.hpp"
#include "../game/data.hpp"
#include "../save/gzip.hpp"
#include "recorder.hpp"

namespace x3fl::recording {
using engine3d::Basis;
using engine3d::JobScene;
using engine3d::Quaternion;
using engine3d::SceneInstance;
using engine3d::Vec3;
using engine3d::Word;

namespace RecordFlag {
inline constexpr unsigned Created = 1u << 28;
inline constexpr unsigned Erased = 1u << 29;
inline constexpr unsigned CreateLight = 1u << 30;
} // namespace RecordFlag

namespace SceneField {
inline constexpr unsigned Flags = 1u << 0;
inline constexpr unsigned SystemScale = 1u << 1;
inline constexpr unsigned Name = 1u << 2;
} // namespace SceneField

struct SceneState {
    Word runtimeId{};
    Word flags{};
    Word systemScale{};
    std::string name;

    template <class F> static void fields(F visit) {
        visit(SceneField::Flags, &SceneState::flags);
        visit(SceneField::SystemScale, &SceneState::systemScale);
        visit(SceneField::Name, &SceneState::name);
    }
};

namespace InstanceField {
inline constexpr unsigned Field08 = 1u << 0;
inline constexpr unsigned Parent = 1u << 1;
inline constexpr unsigned Scene = 1u << 2;
inline constexpr unsigned Position = 1u << 3;
inline constexpr unsigned Rotation = 1u << 4;
inline constexpr unsigned Size = 1u << 5;
inline constexpr unsigned Velocity = 1u << 6;
inline constexpr unsigned SoundPriority = 1u << 7;
inline constexpr unsigned SoundVolume = 1u << 8;
inline constexpr unsigned Flags = 1u << 9;
inline constexpr unsigned Body = 1u << 10;
inline constexpr unsigned Sound = 1u << 11;
inline constexpr unsigned BodyPart = 1u << 12;
inline constexpr unsigned LightColor = 1u << 13;
inline constexpr unsigned LightAttenuation = 1u << 14;
inline constexpr unsigned OverrideEffect = 1u << 15;
inline constexpr unsigned LightRange = 1u << 16;
inline constexpr unsigned Name = 1u << 17;
inline constexpr unsigned Scale = 1u << 18;
inline constexpr unsigned Flare = 1u << 19;
inline constexpr unsigned Flags2 = 1u << 20;
} // namespace InstanceField

struct InstanceState {
    Word runtimeId{};
    Word parent{};
    Word scene{};
    Vec3 position{};
    Vec3 velocity{};
    Vec3 scale{};
    Vec3 lightColor{};
    Vec3 lightAttenuation{};
    Basis rotation{};
    Word soundPriority{};
    Word soundVolume{};
    Word flags{};
    Word flags2{};
    Word body{};
    Word size{};
    Word sound{};
    Word bodyPart{};
    Word overrideEffect{};
    Word lightRange{};
    std::array<Word, 2> flare{};
    std::optional<std::string> name;

    template <class F> static void fields(F visit) {
        visit(InstanceField::Parent, &InstanceState::parent);
        visit(InstanceField::Scene, &InstanceState::scene);
        visit(InstanceField::Position, &InstanceState::position);
        visit(InstanceField::Rotation, &InstanceState::rotation);
        visit(InstanceField::Velocity, &InstanceState::velocity);
        visit(InstanceField::SoundPriority, &InstanceState::soundPriority);
        visit(InstanceField::SoundVolume, &InstanceState::soundVolume);
        visit(InstanceField::Flags, &InstanceState::flags);
        visit(InstanceField::Flags2, &InstanceState::flags2);
        visit(InstanceField::Body, &InstanceState::body);
        visit(InstanceField::Size, &InstanceState::size);
        visit(InstanceField::Scale, &InstanceState::scale);
        visit(InstanceField::Sound, &InstanceState::sound);
        visit(InstanceField::BodyPart, &InstanceState::bodyPart);
        visit(InstanceField::LightColor, &InstanceState::lightColor);
        visit(InstanceField::LightAttenuation, &InstanceState::lightAttenuation);
        visit(InstanceField::OverrideEffect, &InstanceState::overrideEffect);
        visit(InstanceField::LightRange, &InstanceState::lightRange);
        visit(InstanceField::Flare, &InstanceState::flare);
        visit(InstanceField::Name, &InstanceState::name);
    }
};

namespace CameraField {
inline constexpr unsigned Scene = 1u << 0;
inline constexpr unsigned Position = 1u << 1;
inline constexpr unsigned Rotation = 1u << 2;
inline constexpr unsigned Priority = 1u << 3;
inline constexpr unsigned Flags = 1u << 4;
inline constexpr unsigned Roll = 1u << 5;
inline constexpr unsigned Viewport = 1u << 6;
inline constexpr unsigned Focus = 1u << 7;
inline constexpr unsigned Background = 1u << 8;
inline constexpr unsigned Name = 1u << 9;
inline constexpr unsigned DustScale = 1u << 10;
inline constexpr unsigned DustRotation = 1u << 11;
inline constexpr unsigned Aspect = 1u << 12;
} // namespace CameraField

struct CameraState {
    Word runtimeId{};
    Word scene{};
    Word priority{};
    Word flags{};
    Word roll{};
    Word focus{};
    Vec3 position{};
    Vec3 background{};
    Vec3 dustScale{};
    Basis rotation{};
    Basis dustRotation{};
    std::array<Word, 4> viewport{};
    std::array<Word, 2> aspect{};
    std::optional<std::string> name;

    template <class F> static void fields(F visit) {
        visit(CameraField::Scene, &CameraState::scene);
        visit(CameraField::Position, &CameraState::position);
        visit(CameraField::Rotation, &CameraState::rotation);
        visit(CameraField::Priority, &CameraState::priority);
        visit(CameraField::Flags, &CameraState::flags);
        visit(CameraField::Roll, &CameraState::roll);
        visit(CameraField::Viewport, &CameraState::viewport);
        visit(CameraField::Focus, &CameraState::focus);
        visit(CameraField::Background, &CameraState::background);
        visit(CameraField::DustScale, &CameraState::dustScale);
        visit(CameraField::DustRotation, &CameraState::dustRotation);
        visit(CameraField::Aspect, &CameraState::aspect);
        visit(CameraField::Name, &CameraState::name);
    }
};

namespace GeneratorField {
inline constexpr unsigned Local = 1u << 0;
inline constexpr unsigned LocalRotation = 1u << 1;
inline constexpr unsigned RelativeSpeed = 1u << 2;
inline constexpr unsigned LastUpdate = 1u << 3;
inline constexpr unsigned Position = 1u << 4;
inline constexpr unsigned Velocity = 1u << 5;
inline constexpr unsigned Orientation = 1u << 6;
inline constexpr unsigned Scene = 1u << 7;
inline constexpr unsigned EmitterTimes = 1u << 8;
inline constexpr unsigned Type = 1u << 9;
} // namespace GeneratorField

struct GeneratorState {
    Word type{};
    Word relativeSpeed{};
    Word lastUpdate{};
    Word scene{};
    Vec3 local{};
    Vec3 position{};
    Vec3 velocity{};
    Basis localRotation{};
    Quaternion orientation{};
    std::vector<Word> emitterTimes;

    template <class F> static void fields(F visit) {
        visit(GeneratorField::Type, &GeneratorState::type);
        visit(GeneratorField::Local, &GeneratorState::local);
        visit(GeneratorField::LocalRotation, &GeneratorState::localRotation);
        visit(GeneratorField::RelativeSpeed, &GeneratorState::relativeSpeed);
        visit(GeneratorField::LastUpdate, &GeneratorState::lastUpdate);
        visit(GeneratorField::Position, &GeneratorState::position);
        visit(GeneratorField::Velocity, &GeneratorState::velocity);
        visit(GeneratorField::Orientation, &GeneratorState::orientation);
        visit(GeneratorField::Scene, &GeneratorState::scene);
        visit(GeneratorField::EmitterTimes, &GeneratorState::emitterTimes);
    }
};

struct Recorder::State {
    GameData& data;
    effects::Particles& particles;
    std::filesystem::path directory;
    std::unique_ptr<save::Gzip> file;
    std::optional<save::Reader> in;
    std::optional<save::Writer> out;
    Word gameTime{};
    Word realTime{};
    Word nextFrame{};
    Word timeOffset{};
    Word priority{};
    Word bodyCount{};
    Word cutCount{};
    std::array<Word, 4> viewport{};
    system::HashTable<SceneState> scenes;
    system::HashTable<InstanceState> instances;
    system::HashTable<CameraState> cameras;
    system::HashTable<GeneratorState> generators;

    void close();
    void B3D_RecordInst(SceneInstance&);
    void B3D_RecordCamera(SceneInstance&);
    void captureGenerator(const effects::Particles::System&);
    void replayScene(Word id, unsigned mask);
    void replayInstance(Word id, unsigned mask);
    void replayCamera(Word id, unsigned mask);
    void replayGenerator(Word id, unsigned mask);
    bool replayTexture(std::string_view tag, video::TextureCanvas* canvas);
};

} // namespace x3fl::recording

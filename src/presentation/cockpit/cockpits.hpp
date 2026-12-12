#pragma once

#include "cockpit_state.hpp"
#include "save/scene_state.hpp"
#include "story/native/native_result.hpp"

namespace x3fl::client {
class Game;
}

namespace x3fl::sector {
struct SectorObject;
}

namespace x3fl::presentation {

class Cockpits {
public:
    explicit Cockpits(client::Game&);
    ~Cockpits();
    Cockpits(const Cockpits&) = delete;
    Cockpits& operator=(const Cockpits&) = delete;
    InstrumentManager manager;
    void initialize();
    void shutdown();
    void update();
    void returnInteger(int value);
    void returnValue(const story::Value& value);
    void removedObject(const sector::SectorObject&);
    story::NativeResult dispatch(std::uint16_t command, std::span<story::Value>);
    int openFont(std::string_view name, int width, int height, unsigned flags, bool preload);
    void constructForLoad(Cockpit&);
    void resetTargetOverlay(Cockpit&);
    std::optional<save::TextureFrameRange> textureFrames(int definition) const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace x3fl::presentation

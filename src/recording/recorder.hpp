#pragma once

#include "story/native/native_result.hpp"

#include <filesystem>
#include <initializer_list>

namespace x3fl {
class GameData;
}

namespace x3fl::effects {
class Particles;
}

namespace x3fl::video {
class TextureCanvas;
}

namespace x3fl::recording {

class Recorder {
public:
    Recorder(GameData& data, effects::Particles& particles, std::filesystem::path userDirectory);
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    void setClock(int gameTime, int realTime);
    bool B3D_InitRecording(std::string_view name);
    bool B3D_ReplayRecording(std::string_view name, int priority, int xmin, int xmax, int ymin, int ymax);
    void B3D_ExitRecording();
    void B3D_ExitReplay();
    bool isRecording() const;
    bool isReplaying() const;
    void B3D_RecordFrame();
    void B3D_ReplayFrame();
    std::optional<story::NativeResult> dispatch(const story::Program&, std::uint16_t command,
                                                std::span<const story::Value> arguments);

    video::TextureCanvas* canvas{};
    void textureCommand(std::string_view tag, std::initializer_list<int> words, std::string_view text = {});
    static int textureColor(std::uint32_t rgb);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace x3fl::recording

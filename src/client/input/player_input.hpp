#pragma once

#include "control_matrix.hpp"
#include "sector/flight/flight.hpp"

namespace x3fl::presentation {
struct Cockpit;
}

namespace x3fl::client {
class Game;

class PlayerInput {
public:
    void CL_ProcessPlayerInput(Game&, presentation::Cockpit*, sector::SectorObject*, bool processControls);
    bool synthesized{};

private:
    std::array<std::uint8_t, 1024> actionCount_{};
    std::array<int, 512> pressedAt_{};
    int triggerLatch_{};

    struct MouseSamples {
        int delta{};
        int time{};
        int previous{};
    };

    std::array<MouseSamples, 5> mouseHistory_{};
    struct Frame;
    void translateDevices(Game&, bool turret);
    void CL_SynthesizeKeyPress(Game&, int raw, int shift);
    void flight(Game&, presentation::Cockpit*, sector::SectorObject&, bool processControls);
};

} // namespace x3fl::client

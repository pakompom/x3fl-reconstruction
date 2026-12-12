#include "client/game.hpp"

namespace x3::client {

using video::GameKey;
using video::KeyModifier;

// S_FormatKeyCombination. Linux 0x0819bae0 | Windows 0x004ed740
std::optional<std::string> Game::formatKey(std::uint16_t combination, int uppercase) const {
    const int key = combination & video::kKeyCodeMask;
    auto shiftName = std::string(texts.get(1903, 150200));
    if (key >= GameKey::MouseLeft && key <= GameKey::PovDownRight) {
        int entry = 0;
        int number = 0;
        if (key <= GameKey::MouseMiddle) {
            entry = 20000 + key - GameKey::MouseLeft;
        } else if (key <= GameKey::MouseButton8) {
            entry = 20010;
            number = key - GameKey::MouseLeft + 1;
        } else if (key == GameKey::WheelUp || key == GameKey::WheelDown) {
            entry = 20003 + key - GameKey::WheelUp;
        } else if (key >= GameKey::PovUp && (video.input.flags & system::InputFlag::PovPresent)) {
            entry = 20020 + key - GameKey::PovUp;
        } else if (key >= GameKey::JoystickButton1) {
            entry = 20011;
            number = key - GameKey::JoystickButton1 + 1;
        }
        if (!entry) {
            return {};
        }
        std::string name(texts.get(1903, entry));
        if (number) {
            name += std::to_string(number);
        }
        if ((combination & KeyModifier::ShiftKey) && !shiftName.empty()) {
            name = shiftName + "+" + name;
        }
        if (combination & (KeyModifier::ShortPress | KeyModifier::LongPress)) {
            // ORIGINAL_BEHAVIOR: If both duration bits are set, the short-press name wins.
            name = std::string(texts.get(1903, combination & KeyModifier::ShortPress ? 20030 : 20031)) + " " +
                   name;
        }
        return name;
    }
    std::string name = video.keyName(key);
    if (name.empty()) {
        return {};
    }
    if (!(combination & KeyModifier::ShiftKey) && !uppercase && name.size() == 1 && name[0] >= 'A' &&
        name[0] <= 'Z') {
        name[0] += 'a' - 'A';
    } else if ((combination & KeyModifier::ShiftKey) && !shiftName.empty()) {
        name = shiftName + "+" + name;
    }
    return name;
}
} // namespace x3::client

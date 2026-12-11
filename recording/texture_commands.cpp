#include "../video/texture_canvas.hpp"
#include "frame_state.hpp"

#include <algorithm>

namespace x3fl::recording {

// B3D_RecordRTRF/RTSP/RTLI/RTCI/RTCF. Linux 0x0806c7e0, 0x0806cab0, 0x0806cb70, 0x0806cc40, 0x0806cd10
// Windows 0x0048ee80, 0x0048f000, 0x0048f090, 0x0048f130, 0x0048f1e0
int Recorder::textureColor(std::uint32_t rgb) {
    return int((rgb >> 3 & 0x1f) | (rgb >> 6 & 0x3e0) | (rgb >> 9 & 0x7c00));
}

// B3D_RecordRTTX/RTTB/RTBM/RTBA/RTRS. Linux 0x0806c8b0, 0x0806c9b0, 0x0806cde0, 0x0806cee0, 0x0806cfc0
// Windows 0x0048ef20, RTTB is read-only, 0x0048f290, 0x0048f350, 0x0048f410
void Recorder::textureCommand(std::string_view tag, std::initializer_list<int> words, std::string_view text) {
    if (!isRecording()) {
        return;
    }
    auto& out = *state_->out;
    out.cookie(tag);
    for (int word : words) {
        out.u16(static_cast<std::uint16_t>(word));
    }
    if (tag == "RTTX" || tag == "RTTB") {
        text = text.substr(0, text.find('\0'));
        // ORIGINAL_BUG: The length truncates to 16 bits, but the writer emits the entire string.
        out.u16(static_cast<std::uint16_t>(text.size()));
        out.cookie(text);
    }
}

// Texture chunk dispatch in B3D_ReplayFrame. Linux 0x0806d790 | Windows 0x0048fa90
bool Recorder::State::replayTexture(std::string_view tag, video::TextureCanvas* canvas) {
    static constexpr std::pair<std::string_view, int> kSizes[] = {
        {"RTRF", 6}, {"RTTX", 8}, {"RTTB", 8}, {"RTSP", 4}, {"RTLI", 6}, {"RTCI", 6},
        {"RTCF", 6}, {"RTBB", 8}, {"RTBM", 9}, {"RTBA", 9}, {"RTRS", 10}};
    auto op = std::ranges::find(kSizes, tag, &std::pair<std::string_view, int>::first);
    if (op == std::end(kSizes)) {
        return false;
    }
    std::array<int, 10> w{};
    for (int i = 0; i < op->second; ++i) {
        w[i] = static_cast<std::int16_t>(in->u16());
    }
    auto color = [](std::uint16_t p) -> std::uint32_t {
        return ((std::uint32_t(p) << 3) & 0xf8) | ((std::uint32_t(p) << 6) & 0xf800) |
               ((std::uint32_t(p) << 9) & 0xf80000);
    };
    if (tag == "RTTX" || tag == "RTTB") {
        auto bytes = in->bytes(static_cast<std::uint16_t>(w[7]));
        if (!canvas || !in->good()) {
            return true;
        }
        std::string_view text =
            bytes.empty() ? std::string_view{}
                          : std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        text = text.substr(0, text.find('\0'));
        if (tag == "RTTX") {
            canvas->B3D_TexDrawText(w[0], text, w[1], w[2], w[3], w[4], color(w[5]), w[6]);
        } else {
            canvas->B3D_TexTextBlock(w[0], text, w[1], w[2], w[3], w[4], color(w[5]), w[6]);
        }
    } else if (canvas && in->good()) {
        if (tag == "RTSP") {
            canvas->pixel(w[0], w[1], w[2], color(w[3]));
        } else if (tag == "RTRF") {
            canvas->fill(w[0], w[1], w[2], w[3], w[4], color(w[5]));
        } else if (tag == "RTLI") {
            canvas->B3D_TexLine(w[0], w[1], w[2], w[3], w[4], color(w[5]));
        } else if (tag == "RTCI" || tag == "RTCF") {
            canvas->B3D_TexCircle(w[0], w[1], w[2], w[3], w[4] * 4, color(w[5]), tag == "RTCF");
        } else if (tag == "RTRS") {
            canvas->B3D_TexRectStretch(w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9]);
        }
        // ORIGINAL_BEHAVIOR: Alpha blits pass their packed 15-bit color straight back to the drawing routine.
        else {
            canvas->B3D_TexBltBlock(w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], tag == "RTBB" ? -1 : w[8],
                                    1, tag == "RTBA");
        }
    }
    return true;
}

} // namespace x3fl::recording

#include "win_head_tracking.hpp"

#include "../engine3d/fixed_math.hpp"

#include <bit>
#include <cstring>

namespace x3fl::video {
namespace {

// FreeTrack_GetClientPath / TrackIR_GetClientDirectory. Windows 0x00500910, 0x00500660
HMODULE loadClient(const char* keyName, const char* filename) {
    HKEY key{};
    if (RegOpenKeyExA(HKEY_CURRENT_USER, keyName, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return nullptr;
    }
    DWORD size{};
    std::string path;
    if (RegQueryValueExA(key, "Path", nullptr, nullptr, nullptr, &size) == ERROR_SUCCESS && size) {
        path.resize(size);
        if (RegQueryValueExA(key, "Path", nullptr, nullptr, reinterpret_cast<BYTE*>(path.data()), &size) !=
            ERROR_SUCCESS) {
            path.clear();
        } else {
            path.resize(std::char_traits<char>::length(path.c_str()));
        }
    }
    RegCloseKey(key);
    if (path.empty()) {
        return nullptr;
    }
    return LoadLibraryA((std::filesystem::path(path) / filename).string().c_str());
}

template <class Signature> Signature entry(HMODULE library, const char* name) {
    return reinterpret_cast<Signature>(GetProcAddress(library, name));
}

struct FreeTrackData {
    std::uint32_t frame{};
    int cameraWidth{};
    int cameraHeight{};
    std::array<float, 3> rotation{};
    std::array<float, 3> translation{};
    std::array<float, 3> rawRotation{};
    std::array<float, 3> rawTranslation{};
    std::array<float, 8> points{};
};

static_assert(sizeof(FreeTrackData) == 92);

struct TrackIRData {
    std::uint16_t status;
    std::uint16_t frame;
    std::uint32_t checksum;
    float roll;
    float pitch;
    float yaw;
    float x;
    float y;
    float z;
    std::array<float, 9> raw;
};

static_assert(sizeof(TrackIRData) == 68);

// TrackIR_ComputePacketChecksum. Windows 0x004d99b0
std::uint32_t poseChecksum(const std::array<std::uint8_t, 68>& packet) {
    auto signedShift = [](std::uint32_t n, unsigned shift) {
        return std::uint32_t(std::bit_cast<std::int32_t>(n) >> shift);
    };
    auto half = [&](unsigned i) {
        auto word = std::uint16_t(packet[i] | (unsigned(packet[i + 1]) << 8));
        return std::uint32_t(std::int32_t(std::bit_cast<std::int16_t>(word)));
    };
    std::uint32_t sum = packet.size();
    for (unsigned i = 0; i < packet.size(); i += 4) {
        sum += half(i);
        sum ^= ((sum << 5) ^ half(i + 2)) << 11;
        sum += signedShift(sum, 11);
    }
    sum ^= sum << 3;
    sum += signedShift(sum, 5);
    sum ^= sum << 4;
    sum += signedShift(sum, 17);
    sum ^= sum << 25;
    return sum + signedShift(sum, 6);
}

// TrackIR_DecodePosePacket. Windows 0x004d9a20
std::optional<TrackIRData> decodePose(std::array<std::uint8_t, 68>& packet) {
    constexpr std::array<std::uint32_t, 2> kProfileWords{2114984560u, std::uint32_t(-1887099677)};
    constexpr auto kProfile = std::bit_cast<std::array<std::uint8_t, 8>>(kProfileWords);
    std::uint8_t previous = 0x88;
    for (unsigned n = 0; n < packet.size(); ++n) {
        auto i = packet.size() - 1 - n;
        packet[i] ^= previous ^ kProfile[n % kProfile.size()];
        previous = std::uint8_t(previous + i + packet[i]);
    }
    auto data = std::bit_cast<TrackIRData>(packet);
    std::fill_n(packet.begin() + 4, 4, 0);
    if (data.checksum != poseChecksum(packet)) {
        return {};
    }
    data.raw.fill(0);
    return data;
}

} // namespace

WinHeadTracking::~WinHeadTracking() {
    if (client_) {
        FreeLibrary(client_);
    }
}

// FreeTrack_Init. Windows 0x005009f0
bool WinHeadTracking::initFreeTrack() {
    auto module = loadClient("Software\\FreeTrack\\FreeTrackClient",
                             sizeof(void*) == 8 ? "FreeTrackClient64.dll" : "FreeTrackClient.dll");
    if (!module) {
        return false;
    }
    auto read = entry<ReadData>(module, "FTGetData");
    auto version = entry<const char*(WINAPI*)()>(module, "FTGetDllVersion");
    auto provider = entry<const char*(WINAPI*)()>(module, "FTProvider");
    if (!read || !version || !provider) {
        FreeLibrary(module);
        return false;
    }
    version();
    provider();
    client_ = module;
    freeTrack_ = read;
    return true;
}

// TrackIR_LoadClient and TrackIR_Init. Windows 0x004d9780, 0x00500740
bool WinHeadTracking::initTrackIR(HWND window) {
    auto module = loadClient("Software\\NaturalPoint\\NATURALPOINT\\NPClient Location",
                             sizeof(void*) == 8 ? "NPClient64.dll" : "NPClient.dll");
    if (!module) {
        return false;
    }
    char signature[2][200]{};
    constexpr std::string_view kLibrarySignature =
        "precise head tracking\n put your head into the game\n now go look around\n\n Copyright EyeControl Technologies";
    constexpr std::string_view kApplicationSignature =
        "hardware camera\n software processing data\n track user movement\n\n Copyright EyeControl Technologies";
    auto signatures = entry<int(WINAPI*)(void*)>(module, "NP_GetSignature");
    auto registerWindow = entry<int(WINAPI*)(HWND)>(module, "NP_RegisterWindowHandle");
    auto queryVersion = entry<int(WINAPI*)(std::uint16_t*)>(module, "NP_QueryVersion");
    std::uint16_t version{};
    if (!signatures || signatures(signature) ||
        std::string_view(signature[0], strnlen(signature[0], 200)) != kLibrarySignature ||
        std::string_view(signature[1], strnlen(signature[1], 200)) != kApplicationSignature ||
        !registerWindow || registerWindow(window) || !queryVersion || queryVersion(&version)) {
        FreeLibrary(module);
        return false;
    }
    using Select = int(WINAPI*)(std::uint16_t);
    if (auto f = entry<Select>(module, "NP_RequestData")) {
        f(119);
    }
    if (auto f = entry<Select>(module, "NP_RegisterProgramProfileID")) {
        f(5502);
    }
    using Command = int(WINAPI*)();
    if (auto f = entry<Command>(module, "NP_StopCursor")) {
        f();
    }
    if (auto f = entry<Command>(module, "NP_StartDataTransmission")) {
        f();
    }
    client_ = module;
    trackIR_ = entry<ReadData>(module, "NP_GetData");
    return true;
}

// Win_InitHeadTracking. Windows 0x00500b00. The SDL build has no hardware pose provider.
bool WinHeadTracking::initialize(HWND window) {
    if (client_) {
        return true;
    }
    return initFreeTrack() || initTrackIR(window);
}

// Win_ReadHeadTrackingPose / TrackIR_ReadPose. Windows 0x00500b30, 0x005007f0
std::optional<HeadPose> WinHeadTracking::read() {
    HeadPose pose;
    if (trackIR_) {
        std::array<std::uint8_t, 68> packet{};
        if (trackIR_(packet.data())) {
            return {};
        }
        auto data = decodePose(packet);
        if (!data || data->status) {
            return {};
        }
        if (data->frame == lastSignature_) {
            if (repeatedFrames_ <= 30) {
                ++repeatedFrames_;
            }
            return {};
        }
        repeatedFrames_ = 0;
        lastSignature_ = data->frame;
        auto angle = [](float v) { return engine3d::truncateToWord((v * 0.000061038882f) * 32768.f); };
        pose.rotation = {angle(data->yaw), angle(-data->pitch), angle(data->roll)};
        pose.translation = {engine3d::truncateToWord(data->x), engine3d::truncateToWord(data->y),
                            engine3d::truncateToWord(data->z)};
    } else if (freeTrack_) {
        FreeTrackData data{};
        if (!std::uint8_t(freeTrack_(&data))) {
            return {};
        }
        for (unsigned i = 0; i < 3; ++i) {
            pose.rotation[i] = engine3d::truncateToWord((data.rotation[i] * 2.f) * 10430.378f);
            pose.translation[i] = engine3d::truncateToWord(data.translation[i]);
        }
    } else {
        return {};
    }
    return pose;
}

} // namespace x3fl::video

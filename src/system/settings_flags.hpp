#pragma once

#include <cstdint>

namespace x3fl::system {

namespace VideoFlag {
inline constexpr std::uint32_t DoubleBuffer = 1u << 5;
inline constexpr std::uint32_t ClearCameraBuffersOnFlip = 1u << 6;
inline constexpr std::uint32_t HighColor = 1u << 11;
inline constexpr std::uint32_t TrueColor = 1u << 12;
inline constexpr std::uint32_t DisableVideoSurfaces = 1u << 13;
inline constexpr std::uint32_t AlternateBuffer = 1u << 20;
inline constexpr std::uint32_t ExtraSurfaces = 1u << 25;
inline constexpr std::uint32_t RampMode = 1u << 26;
inline constexpr std::uint32_t Windowed = 1u << 27;
inline constexpr std::uint32_t BorderlessWindow = 1u << 29;
} // namespace VideoFlag

// Set by the launcher, startup options and the Story profiling commands.
namespace ProfilingFlag {
inline constexpr std::uint32_t ShowFrameRate = 1u << 0;
inline constexpr std::uint32_t LoadedSettings = 1u << 2;
inline constexpr std::uint32_t IgnoreSavedSettings = 1u << 3;
inline constexpr std::uint32_t Benchmark = 1u << 4;
inline constexpr std::uint32_t SkipSettingsSave = 1u << 6;
inline constexpr std::uint32_t SkipBufferFlip = 1u << 7;
inline constexpr std::uint32_t ShowDiagnosticMessages = 1u << 8;
inline constexpr std::uint32_t Profi = 1u << 9;
inline constexpr std::uint32_t GenerateTextureResources = 1u << 10;
inline constexpr std::uint32_t ConvertBodies = 1u << 11;
inline constexpr std::uint32_t DumpUsedBodies = 1u << 12;
inline constexpr std::uint32_t BenchmarkSceneActive = 1u << 13;
inline constexpr std::uint32_t ExcludeFromMinimumFps = 1u << 14;
} // namespace ProfilingFlag

namespace RenderFlag {
inline constexpr std::uint32_t Antialiasing = 1u << 0;
inline constexpr std::uint32_t StencilBuffer = 1u << 9;
inline constexpr std::uint32_t DepthBuffer = 1u << 10;
inline constexpr std::uint32_t AutomaticQualityControl = 1u << 23;
inline constexpr std::uint32_t DisableTextureAlpha = 1u << 24;
inline constexpr std::uint32_t Mipmapping = 1u << 25;
inline constexpr std::uint32_t ParticleEffects = 1u << 30;
} // namespace RenderFlag

namespace RenderFlag2 {
inline constexpr std::uint32_t DisableFontOutline = 1u << 0;
inline constexpr std::uint32_t BulletParticleEffects = 1u << 1;
inline constexpr std::uint32_t ManagedBuffers = 1u << 3;
inline constexpr std::uint32_t GlowFilter = 1u << 7;
inline constexpr std::uint32_t DisableEnvironmentMapping = 1u << 8;
inline constexpr std::uint32_t AnisotropicFiltering = 1u << 9;
inline constexpr std::uint32_t LowQualityBumpMaps = 1u << 10;
inline constexpr std::uint32_t DisableShipColorVariations = 1u << 11;
inline constexpr std::uint32_t DisableDynamicLights = 1u << 12;
inline constexpr std::uint32_t DisableVertexSizeOptimizations = 1u << 13;
inline constexpr std::uint32_t DisableManualCodecControl = 1u << 14;
inline constexpr std::uint32_t HideGamepadLayout = 1u << 15;
} // namespace RenderFlag2

namespace InputFlag {
inline constexpr std::uint32_t PrimaryStick = 1u << 1;
inline constexpr std::uint32_t SecondaryStick = 1u << 3;
inline constexpr std::uint32_t InvertStickYaw = 1u << 5;
inline constexpr std::uint32_t SwapMouseRudderAndSteering = 1u << 6;
inline constexpr std::uint32_t InvertStickPitch = 1u << 7;
inline constexpr std::uint32_t PrimaryAnalog = 1u << 8;
inline constexpr std::uint32_t PrimaryDigital = 1u << 9;
inline constexpr std::uint32_t SecondaryAnalog = 1u << 10;
inline constexpr std::uint32_t ReadLatestKey = 1u << 12;
inline constexpr std::uint32_t RunInBackground = 1u << 14;
inline constexpr std::uint32_t PovPresent = 1u << 15;
inline constexpr std::uint32_t PovEnabled = 1u << 16;
inline constexpr std::uint32_t ThrottlePresent = 1u << 17;
inline constexpr std::uint32_t ThrottleActive = 1u << 18;
inline constexpr std::uint32_t RudderPresent = 1u << 19;
inline constexpr std::uint32_t RudderEnabled = 1u << 20;
inline constexpr std::uint32_t RequestForceFeedback = 1u << 21;
inline constexpr std::uint32_t InvertMouseTilt = 1u << 23;
inline constexpr std::uint32_t UseAsGamepad = 1u << 25;
inline constexpr std::uint32_t UseThrottleSlider = 1u << 27;
inline constexpr std::uint32_t UsePovHat = 1u << 28;
inline constexpr std::uint32_t UseThrottle = 1u << 29;
inline constexpr std::uint32_t UseRudder = 1u << 30;
inline constexpr std::uint32_t PolledDevice = 1u << 31;
inline constexpr std::uint32_t AnalogPrimaryStick = PrimaryStick | PrimaryAnalog;
inline constexpr std::uint32_t DigitalPrimaryStick = PrimaryStick | PrimaryDigital;
inline constexpr std::uint32_t AnalogSecondaryStick = SecondaryStick | SecondaryAnalog;
inline constexpr std::uint32_t ActivePov = PovPresent | PovEnabled;
inline constexpr std::uint32_t ActiveRudder = RudderPresent | RudderEnabled;
inline constexpr std::uint32_t ActiveThrottle = ThrottlePresent | ThrottleActive;
} // namespace InputFlag

} // namespace x3fl::system

#pragma once

#include <cstdint>

namespace x3::engine3d {

namespace InstanceFlag {
inline constexpr std::uint32_t Camera = 1u << 0;
inline constexpr std::uint32_t Visible = 1u << 1;
inline constexpr std::uint32_t Light = 1u << 2;
inline constexpr std::uint32_t FixedBodyPart = 1u << 3;
inline constexpr std::uint32_t SpotLight = 1u << 4;
inline constexpr std::uint32_t FaceCamera = 1u << 5;
inline constexpr std::uint32_t RelativeToParentSize = 1u << 6;
inline constexpr std::uint32_t CullWhenCameraInside = 1u << 7;
inline constexpr std::uint32_t FaceCameraAroundUpAxis = 1u << 9;
inline constexpr std::uint32_t IgnoreProjectedSize = 1u << 10;
inline constexpr std::uint32_t RollTowardCamera = 1u << 11;
inline constexpr std::uint32_t DeviceEnabled = 1u << 12;
inline constexpr std::uint32_t TextureAnimationFinished = 1u << 13;
inline constexpr std::uint32_t UseCameraRotation = 1u << 14;
inline constexpr std::uint32_t HideLastLod = 1u << 15;
inline constexpr std::uint32_t IgnoreScaleForChildOffsets = 1u << 16;
inline constexpr std::uint32_t CastShadows = 1u << 17;
inline constexpr std::uint32_t RequireParentFullDetail = 1u << 18;
inline constexpr std::uint32_t BumpMappedLight = 1u << 19;
inline constexpr std::uint32_t Invisible = 1u << 20;
inline constexpr std::uint32_t PointLight = 1u << 22;
inline constexpr std::uint32_t DirectionalLight = 1u << 23;
inline constexpr std::uint32_t CollisionBox = 1u << 24;
inline constexpr std::uint32_t IgnoreFog = 1u << 25;
inline constexpr std::uint32_t StarfieldStreak = 1u << 26;
inline constexpr std::uint32_t DisableMeshCollision = 1u << 27;
inline constexpr std::uint32_t UseCameraRoll = 1u << 28;
inline constexpr std::uint32_t LensflareSource = 1u << 29;
inline constexpr std::uint32_t DistanceLod = 1u << 31;
} // namespace InstanceFlag

namespace InstanceFlag2 {
inline constexpr std::uint32_t FarFromCamera = 1u << 1;
inline constexpr std::uint32_t QueueMeshParts = 1u << 4;
inline constexpr std::uint32_t HasBones = 1u << 5;
inline constexpr std::uint32_t ScreenSpace = 1u << 9;
inline constexpr std::uint32_t AnchorLeft = 1u << 12;
inline constexpr std::uint32_t AnchorRight = 1u << 13;
inline constexpr std::uint32_t AnchorTop = 1u << 14;
inline constexpr std::uint32_t AnchorBottom = 1u << 15;
inline constexpr std::uint32_t UnrotatedScreenQuad = 1u << 16;
inline constexpr std::uint32_t FogPass = 1u << 17;
inline constexpr std::uint32_t FadedStarfield = 1u << 18;
inline constexpr std::uint32_t DisableBumpMapping = 1u << 20;
inline constexpr std::uint32_t DisableDepthTest = 1u << 21;
inline constexpr std::uint32_t CameraRelativePosition = 1u << 22;
inline constexpr std::uint32_t UseSceneBuffer = 1u << 23;
inline constexpr std::uint32_t HasTextureTransform = 1u << 24;
inline constexpr std::uint32_t IgnoreColorModifier = 1u << 26;
inline constexpr std::uint32_t ForceAlphaBlend = 1u << 27;
inline constexpr std::uint32_t UseAtlasRect = 1u << 28;
inline constexpr std::uint32_t Bullet = 1u << 29;
} // namespace InstanceFlag2

namespace JobFlag {
inline constexpr std::uint32_t Active = 1u << 0;
inline constexpr std::uint32_t QuaternionOrientation = 1u << 4;
inline constexpr std::uint32_t ReplyPending = 1u << 6;
inline constexpr std::uint32_t Stopped = 1u << 9;
inline constexpr std::uint32_t Loop = 1u << 11;
inline constexpr std::uint32_t CameraLink = 1u << 12;
inline constexpr std::uint32_t IgnoreLastKey = 1u << 13;
inline constexpr std::uint32_t Rebased = 1u << 14;
inline constexpr std::uint32_t Reverse = 1u << 15;

constexpr bool running(std::uint32_t flags) {
    return (flags & (Active | Stopped)) == Active;
}
} // namespace JobFlag

namespace CameraFlag {
inline constexpr std::uint32_t Active = 1u << 0;
inline constexpr std::uint32_t DepthBuffer = 1u << 2;
inline constexpr std::uint32_t Listener = 1u << 3;
inline constexpr std::uint32_t ClearColor = 1u << 4;
inline constexpr std::uint32_t ClearDepth = 1u << 5;
inline constexpr std::uint32_t SortNearFirst = 1u << 7;
inline constexpr std::uint32_t Lensflares = 1u << 8;
inline constexpr std::uint32_t AnimateStarfieldStreaks = 1u << 9;
inline constexpr std::uint32_t CullContainingBody = 1u << 10;
inline constexpr std::uint32_t ClearStencil = 1u << 11;
inline constexpr std::uint32_t SkipLensflareOcclusion = 1u << 12;
inline constexpr std::uint32_t DrawParticles = 1u << 14;
inline constexpr std::uint32_t WrapStarfield = 1u << 15;
inline constexpr std::uint32_t Fog = 1u << 16;
inline constexpr std::uint32_t DrawFogPass = 1u << 18;
inline constexpr std::uint32_t RenderEnvironmentMap = 1u << 19;
inline constexpr std::uint32_t MaskGlow = 1u << 21;
inline constexpr std::uint32_t FocusNearPlane = 1u << 23;
inline constexpr std::uint32_t LowDetail = 1u << 24;
} // namespace CameraFlag

namespace SceneFlag {
inline constexpr std::uint32_t Active = 1u << 0;
inline constexpr std::uint32_t HasParticles = 1u << 1;
inline constexpr std::uint32_t RenderEnvironmentMap = 1u << 2;
inline constexpr std::uint32_t OmitFromSave = 1u << 3;
} // namespace SceneFlag

namespace SceneGraphFlag {
inline constexpr std::uint32_t Recording = 1u << 0;
inline constexpr std::uint32_t Replay = 1u << 1;
inline constexpr std::uint32_t UpdateEnvironmentMap = 1u << 6;
inline constexpr std::uint32_t EnvironmentMapReady = 1u << 7;
} // namespace SceneGraphFlag

} // namespace x3::engine3d

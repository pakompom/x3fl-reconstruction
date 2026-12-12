#include "effects/vertices.hpp"
#include "engine3d/projection.hpp"
#include "engine3d/scene/scene_jobs.hpp"
#include "game.hpp"
#include "story/native/native_commands.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::client {
namespace {
using namespace engine3d;
using story::Value;

Value array(std::initializer_list<int> values) {
    auto out = story::makeArray();
    for (int value : values) {
        out->elements.push_back(value);
    }
    return out;
}

Value vectorResult(Vec3 vector) {
    return array({vector.x, vector.y, vector.z});
}

Euler angles(Vec3 vector) {
    return {vector.x, vector.y, vector.z};
}

template <class T> int objectId(const T* value) {
    return value ? value->id : 0;
}

float cameraScale(int percent) {
#ifdef _WIN32
    return percent * 0.01f;
#else
    return percent / 100.f;
#endif
}

void applyLightType(SceneInstance& light, const LightType& type) {
    if (type.type == 1) {
        light.flags |= InstanceFlag::DirectionalLight;
    }
    if (type.type == 2) {
        light.flags |= InstanceFlag::PointLight;
    }
    if (type.type == 3) {
        light.flags |= InstanceFlag::SpotLight;
    }
    if (type.shadowRange > 0) {
        light.flags |= InstanceFlag::CastShadows;
        light.shadowRange = type.shadowRange;
    }
    if (type.bumpMaps > 0) {
        light.flags |= InstanceFlag::BumpMappedLight;
    }
}
}

// B3D_SysCall. Linux 0x080923e0 | Windows 0x004b0100
std::optional<story::NativeResult> Game::B3D_SysCall(std::uint16_t command, std::span<const Value> args) {
    using namespace engine3d;
    using enum story::SceneCommand;
    using story::nativeReturn;
    auto argInt = [&](unsigned index) { return story::nativeIntegerOrStringOffset(args, index); };
    auto argString = [&](unsigned index) {
        return index < args.size() ? story::stringValue(*program_, args[index]).value_or("")
                                   : std::string_view{};
    };
    auto argVector = [&](unsigned first) {
        return Vec3{argInt(first), argInt(first + 1), argInt(first + 2)};
    };
    auto argArrayVector = [&](unsigned index) {
        if (index >= args.size()) {
            return Vec3{};
        }
        auto component = [&](int axis) {
            return story::nativeInteger(story::readIndex(*program_, args[index], axis));
        };
        return Vec3{component(0), component(1), component(2)};
    };

    auto& graph = data.graph;
    auto findScene = [&] { return graph.findScene(argInt(0)); };
    auto applyViewport = [&](SceneInstance& targetCamera) {
        graph.setViewportRect(targetCamera, argInt(1), argInt(2), argInt(3), argInt(4));
    };

    const int interfaceScale = std::max(1, settings.interfaceScale);
    // Global and scene commands don't require an instance ID.
    switch (command) {
    case B3D_InstAlloc:
        return nativeReturn(objectId(graph.createInstance()));
    case B3D_LightAlloc:
        return nativeReturn(objectId(graph.createLight()));
    case B3D_CameraAlloc:
        return nativeReturn(objectId(graph.createCamera()));
    case B3D_SceneAlloc:
        return nativeReturn(objectId(graph.createScene()));

    case B3D_SetEngineFlags:
        return nativeReturn(int(graph.flags |= argInt(0)));
    case B3D_ClearEngineFlags:
        return nativeReturn(int(graph.flags &= ~unsigned(argInt(0))));
    case B3D_GetEngineFlags:
    case B3D_GetFlags:
        return nativeReturn(int(graph.flags));
    case B3D_SetFlags:
        return nativeReturn(int(graph.flags = argInt(0)));

    case B3D_GetTextureID:
        return nativeReturn(data.rendering.B3D_GetTextureID(argString(0), argInt(1) != 0));

    case B3D_PreCacheTexture: {
        int texture = data.rendering.B3D_GetTextureID(argString(0));
        if (texture && raster.TC_GetOriginalTexture(texture)) {
            data.rendering.textures[texture].flags |= TextureEntry::Persistent;
            return nativeReturn(1);
        }
        return nativeReturn();
    }

    case B3D_FreeAllBodies:
        graph.setDeviceObjectsEnabled(false);
        this->B3D_FreeAllBodies(true);
        graph.setDeviceObjectsEnabled(true);
        return nativeReturn();

    case B3D_CameraCalcOrientation: {
        auto origin = argArrayVector(0);
        auto target = argArrayVector(1);
        Basis basis;
        fromEuler(basis, angles(argArrayVector(2)));
        auto orientation = directionAngles(transformByRows(
            {sub(target.x, origin.x), sub(target.y, origin.y), sub(target.z, origin.z)}, basis));
        return nativeReturn(array({orientation.alpha, orientation.beta}));
    }

    case B3D_FindBody:
        return nativeReturn(int(data.bodies.find(argInt(0)) != nullptr));

    case B3D_TexRectFill:
        raster.fill(argInt(0), argInt(1), argInt(2), argInt(3), argInt(4), argInt(5));
        return nativeReturn();
    case B3D_TexTextBlock:
        return nativeReturn(raster.B3D_TexTextBlock(argInt(0), argString(1), argInt(2), argInt(3), argInt(4),
                                                    argInt(5), argInt(6), argInt(7)));
    case B3D_TexNearestPen:
        return nativeReturn(argInt(1));
    case B3D_TexTextWidth:
        return nativeReturn(fonts.X_GetTextWidth(argInt(1), argString(0), argInt(2)) / interfaceScale);
    case B3D_TexTextHeight:
        return nativeReturn(fonts.X_GetStyledLineHeight(argInt(0), argInt(1)) / interfaceScale);

    case B3D_TexTextBlockHeight: {
        auto bitmap = raster.TC_GetTextureEBM(argInt(0), true);
        if (bitmap) {
            return nativeReturn(
                fonts
                    .X_WrapTextLines(argInt(2), argString(1), 100,
                                     argInt(3) <= 0 ? bitmap->width + interfaceScale * argInt(3) : argInt(3),
                                     std::int16_t(argInt(4)))
                    .height /
                interfaceScale);
        }
        return nativeReturn();
    }

    case B3D_TexSetTextBGColor:
        return nativeReturn(int(fonts.setOutlineColor(argInt(0), argInt(1))));

    case B3D_TexGetTextArray: {
        auto lines = raster.B3D_TexGetTextArray(argInt(0), argString(1), argInt(2), argInt(3), argInt(4));
        if (lines.lines.empty()) {
            return nativeReturn();
        }
        auto out = story::makeArray();
        for (auto text : lines.lines) {
            out->elements.push_back(std::string(text));
        }
        return nativeReturn(out);
    }

    case B3D_TexGetWidth:
        return nativeReturn(raster.B3D_TexGetWidth(argInt(0)));
    case B3D_TexGetHeight:
        return nativeReturn(raster.B3D_TexGetHeight(argInt(0)));
    case B3D_TexLine:
        raster.B3D_TexLine(argInt(0), argInt(1), argInt(2), argInt(3), argInt(4), argInt(5));
        return nativeReturn();
    case B3D_TexBltBlock:
    case B3D_TexBltBlockAlpha:
        raster.B3D_TexBltBlock(argInt(0), argInt(1), argInt(2), argInt(3), argInt(4), argInt(5), argInt(6),
                               argInt(7), args.size() > 8 ? argInt(8) : -1, 1,
                               command == B3D_TexBltBlockAlpha);
        return nativeReturn();
    case B3D_TexBltTiles:
    case B3D_TexBltTilesAlpha:
        raster.B3D_TexBltTiles(argInt(0), argInt(1), argInt(2), argInt(3), argInt(4), argInt(5), argInt(6),
                               argInt(7), argInt(8), argInt(9), args.size() > 10 ? argInt(10) : -1,
                               command == B3D_TexBltTilesAlpha);
        return nativeReturn();
    case B3D_TexBltImage:
        raster.B3D_TexBltImage(argInt(0), argString(1), argInt(2), argInt(3), argInt(4), argInt(5), argInt(6),
                               argInt(7), video.depth());
        return nativeReturn();
    case B3D_OpenFont:
        return nativeReturn(fonts.B3D_OpenFont(argString(0), argInt(1), argInt(2), argInt(3), argInt(4)));
    case B3D_DisableAllObjects3D:
    case B3D_EnableAllObjects3D:
        graph.setDeviceObjectsEnabled(command == B3D_EnableAllObjects3D);
        return nativeReturn();

    case B3D_ScreenGetWidth:
        return nativeReturn(video.width());
    case B3D_ScreenGetHeight:
        return nativeReturn(video.height());
    case B3D_ScreenGetAspectX:
        return nativeReturn(video.scaleX);
    case B3D_ScreenGetAspectY:
        return nativeReturn(video.scaleY);
    case B3D_ScreenGetBorderX:
        return nativeReturn(video.borderX);
    case B3D_ScreenGetBorderY:
        return nativeReturn(video.borderY);
    case B3D_SetFadeValue:
        graph.fadeValue = argInt(0);
        return nativeReturn();
    case B3D_TexCircle:
    case B3D_TexCircleFill:
        raster.B3D_TexCircle(argInt(0), argInt(1), argInt(2), argInt(3), argInt(4), argInt(5),
                             command == B3D_TexCircleFill);
        return nativeReturn();
    case B3D_SetShadowAlpha:
        graph.shadowAlpha = argInt(0);
        return nativeReturn();
    case B3D_GetGammaValue:
        return nativeReturn(graph.gammaValue);
    case B3D_ReloadStaticData:
        return nativeReturn(); // Both retail dispatchers return integer zero.
    case B3D_SetGammaValue:
        graph.gammaValue = argInt(0);
        if (slots.setDeviceGamma) {
            slots.setDeviceGamma(argInt(0));
        }
        return nativeReturn();

    case B3D_GetBodyID:
        return nativeReturn(data.models.bodyId(argString(0)));
    case B3D_GetCutID:
        return nativeReturn(data.models.cutId(argString(0)));
    case B3D_GetBodyFilename:
        return nativeReturn(data.models.bodyFilename(argInt(0), false));
    case B3D_GetCutFilename:
        return nativeReturn(data.models.cutFilename(argInt(0), false));
    case B3D_GetIconData:
        if (unsigned(argInt(0)) < data.rendering.icons.size()) {
            auto& atlas = data.rendering.icons[argInt(0)];
            auto icon = std::ranges::find(atlas.icons, argInt(1), &AtlasIcon::id);
            if (icon != atlas.icons.end()) {
                return nativeReturn(array({atlas.texture, icon->x, icon->y, icon->width, icon->height}));
            }
        }
        return nativeReturn();
    case B3D_TexTextBlockCentered:
        return nativeReturn(raster.B3D_TexTextBlockCentered(argInt(0), argString(1), argInt(2), argInt(3),
                                                            argInt(4), argInt(5), argInt(6), argInt(7),
                                                            argInt(8)));

    case B3D_SetScreenOverlay:
        graph.screenOverlay = argString(0);
        graph.screenOverlayTiled = argInt(1);
        return nativeReturn();
    case B3D_ClearScreenOverlay:
        graph.screenOverlay.clear();
        graph.screenOverlayTiled = 0;
        return nativeReturn();

    case B3D_SceneClear:
        if (auto* scene = findScene()) {
            while (!scene->instances.empty()) {
                graph.detach(*scene->instances.front());
            }
            while (!scene->cameras.empty()) {
                graph.detach(*scene->cameras.front());
            }
        }
        return nativeReturn();
    case B3D_SceneFree:
        if (auto* scene = findScene()) {
            graph.destroy(*scene);
        }
        return nativeReturn();
    case B3D_SceneEnable:
    case B3D_SceneDisable:
        if (auto* scene = findScene();
            scene && (command == B3D_SceneEnable || (scene->flags & SceneFlag::Active))) {
            graph.setActive(*scene, command == B3D_SceneEnable);
        }
        return nativeReturn();
    case B3D_SceneGetCamera:
        // ORIGINAL_DEVIATION: The retail empty-list sentinel aliases a pointer. Return
        // the null ID so a script never mistakes an empty scene for a live camera.
        if (auto* scene = findScene(); scene && !scene->cameras.empty()) {
            return nativeReturn(scene->cameras.front()->id);
        }
        return nativeReturn();
    case B3D_InstFindByBodyID:
    case B3D_InstFind:
    case B3D_CameraFind:
        if (auto* scene = findScene()) {
            const bool byBody = command == B3D_InstFindByBodyID;
            const int previous = argInt(byBody ? 2 : 1);
            auto* cursor = previous ? graph.find(previous) : nullptr;
            if (previous && !cursor && !byBody) {
                return nativeReturn();
            }
            // ORIGINAL_BEHAVIOR: Follow the cursor's own sibling link. Only a body
            // search restarts at the scene head when its cursor is gone or has moved.
            std::span<SceneInstance* const> list =
                command == B3D_CameraFind ? scene->cameras : scene->instances;
            if (cursor && (!byBody || cursor->scene == scene)) {
                list = graph.following(*cursor);
            }
            for (auto* candidate : list) {
                if (!byBody || candidate->bodyId == argInt(1)) {
                    return nativeReturn(candidate->id);
                }
            }
        }
        return nativeReturn();
    case B3D_SceneSetViewPort:
        if (auto* scene = findScene(); scene && !scene->cameras.empty()) {
            applyViewport(*scene->cameras.front());
        }
        return nativeReturn();
    case B3D_SceneSetFlags:
        if (auto* scene = findScene()) {
            scene->flags = argInt(1);
        }
        return nativeReturn();
    case B3D_SceneGetFlags:
        if (auto* scene = findScene()) {
            return nativeReturn(int(scene->flags));
        }
        return nativeReturn();
    case B3D_SceneSetSystemScale:
        if (auto* scene = findScene(); scene && args.size() > 1) {
            auto scale = args[1].getIf<double>();
            scene->systemScale = scale ? float(*scale) : float(argInt(1)) / 65536.f;
        }
        return nativeReturn();
    case B3D_SceneSetName:
        if (auto* scene = findScene()) {
            scene->name = argString(1);
        }
        return nativeReturn();

    default:
        break;
    }

    // The recorder and J3D commands are handled separately by Game::dispatch.
    if (command > B3D_ClearScreenOverlay || (command >= B3D_MemStatistics && command <= B3D_ExitReplay) ||
        command == B3D_DumpUsedBodies) {
        return {};
    }
    auto* node = graph.find(argInt(0));
    if (!node) {
        return nativeReturn(command == B3D_InstDistanceToNearestVertex ? -1 : 0);
    }
    const bool isCamera = node->flags & InstanceFlag::Camera;
    auto updateDeviceLight = [&] {
        if (node->deviceLight && graph.jobs.updateDeviceLight) {
            graph.jobs.updateDeviceLight(*node);
        }
    };
    switch (command) {
    case B3D_InstFree:
    case B3D_LightFree:
        graph.destroy(*node);
        return nativeReturn();
    case B3D_InstSetBody:
        return nativeReturn(int(graph.setBody(*node, argInt(1))));

    case B3D_InstAddToScene:
    case B3D_LightAddToScene:
    case B3D_CameraAddToScene:
        if (auto* destination = graph.findScene(argInt(1));
            destination && (command != B3D_CameraAddToScene || isCamera)) {
            graph.attach(*node, *destination);
        }
        return nativeReturn();
    case B3D_InstDeleteFromScene:
    case B3D_LightDeleteFromScene:
    case B3D_CameraDeleteFromScene:
        if (node->scene && node->scene->id == argInt(1) &&
            (command != B3D_CameraDeleteFromScene || isCamera)) {
            graph.detach(*node);
        }
        return nativeReturn();
    case B3D_InstAddToInst:
        if (auto* parent = graph.find(argInt(1))) {
            graph.attach(*node, *parent);
        }
        return nativeReturn();

    case B3D_InstSetPos:
    case B3D_LightSetPos:
        node->position = argVector(1);
        if (command == B3D_LightSetPos) {
            updateDeviceLight();
        }
        return nativeReturn();
    case B3D_InstSetRot:
        fromEuler(node->rotation, angles(argVector(1)));
        return nativeReturn();
    case B3D_InstCopyRot:
        if (auto* other = graph.find(argInt(1))) {
            node->rotation = other->rotation;
        }
        return nativeReturn();

    case B3D_LightSetColor: {
        auto color = argVector(1);
        // ORIGINAL_BEHAVIOR: One component above 255 selects the high byte of all three components.
        if (std::max({color.x, color.y, color.z}) > 255) {
            color = {std::uint8_t(color.x >> 8), std::uint8_t(color.y >> 8), std::uint8_t(color.z >> 8)};
        }
        graph.jobs.setLightColor(*node, color);
        return nativeReturn();
    }

    case B3D_LightSetRange:
        node->lightRange = argInt(1);
        updateDeviceLight();
        return nativeReturn();
    case B3D_LightSetParameters:
        if (unsigned(argInt(1)) < 1000) {
            applyLightType(*node, data.rendering.lights[argInt(1)]);
            updateDeviceLight();
        }
        return nativeReturn();
    case B3D_LightSetAttenuation:
        node->lightAttenuation = argVector(1);
        updateDeviceLight();
        return nativeReturn();

    case B3D_InstSetSize:
        graph.setSize(*node, argInt(1));
        return nativeReturn();
    case B3D_InstSetScale:
        graph.setScale(*node, argVector(1));
        return nativeReturn();

    case B3D_InstSetOverrideEffect: {
        const int effect = argInt(1);
        int overrideEffect = 0;
        if (effect >= 1 && effect <= 4) {
            overrideEffect = effect - 5;
        } else if (effect == 8) {
            overrideEffect = -6;
        }
        visitInstanceTree(*node, [&](auto& instance) {
            instance.overrideEffect = overrideEffect;
            instance.alphaOverride = 0;
        });
        return nativeReturn(1);
    }

    case B3D_InstSetOverrideEffectPar:
        return nativeReturn(1);
    case B3D_InstSetAlphaOverride:
        node->alphaOverride = argInt(1);
        return nativeReturn(node->alphaOverride);
    case B3D_InstSetAlphaOverrideRecursive:
        visitInstanceTree(*node, [&](auto& instance) { instance.alphaOverride = argInt(1); });
        return nativeReturn();
    case B3D_InstGetAlphaOverride:
        return nativeReturn(node->alphaOverride);
    case B3D_InstSetQualityModifierRecursive:
        visitInstanceTree(*node, [&](auto& instance) { instance.qualityModifier = argInt(1); });
        return nativeReturn();
    case B3D_InstGetQualityModifier:
        return nativeReturn(node->qualityModifier);
    case B3D_InstSetInvis:
        setInvisible(*node, argInt(1) != 0);
        return nativeReturn();

    case B3D_InstSetSizeUsed: {
        auto* body = data.bodies.load(node->bodyId);
        if (body && argInt(1) >= int(body->meshes.size())) {
            return nativeReturn();
        }
        if (argInt(1) >= 0) {
            node->flags |= InstanceFlag::FixedBodyPart;
            node->bodyPartIndex = argInt(1);
        }
        return nativeReturn(1);
    }

    case B3D_InstGetFlags:
        return nativeReturn(int(node->flags));
    case B3D_InstGetFlags2:
        return nativeReturn(int(node->flags2));
    case B3D_InstSetFlags:
        node->flags = argInt(1);
        return nativeReturn();
    case B3D_InstSetFlags2:
        node->flags2 = argInt(1);
        return nativeReturn();
    case B3D_InstSetAnimTextureIndex:
        data.animations.setIndex(node->textures, argInt(1), argInt(2));
        // ORIGINAL_BEHAVIOR: The second SB_ReturnInteger overwrites the selected texture ID.
        return nativeReturn();

    case B3D_InstSetAnimTextureCoords: {
        engine3d::Basis uv;
        setIdentity(uv);
        uv.rows[2][0] = argInt(2);
        uv.rows[2][1] = argInt(3);
        data.animations.setTextureCoords(*node, static_cast<std::int16_t>(argInt(1)), uv, time.gameTimeMs);
        return nativeReturn();
    }

    case B3D_InstSetPass:
        node->renderPass = argInt(1);
        return nativeReturn();

    case B3D_InstSetName:
        // ORIGINAL_BUG: Both builds fetch the string, then clear the instance name.
        node->name.overwrite({});
        return nativeReturn();
    case B3D_InstMakeRapidBox:
        graph.makeCollisionBox(*node, argInt(1));
        return nativeReturn();
    case B3D_InstGetSize:
        return nativeReturn(node->size);
    case B3D_InstGetTotalSize:
        return nativeReturn(graph.totalSize(*node));
    case B3D_InstGetBody:
        return nativeReturn(node->bodyId);
    case B3D_InstGetPos:
        return nativeReturn(vectorResult(node->position));
    case B3D_InstGetAbsPos:
        return nativeReturn(vectorResult(node->worldPosition));

    case B3D_InstGetZDir:
    case B3D_InstGetAbsZDir:
        return nativeReturn(
            vectorResult(forwardAxis(command == B3D_InstGetZDir ? node->rotation : node->worldRotation)));

    case B3D_InstGetChildren:
        if (!node->children.empty()) {
            auto childIds = story::makeArray();
            for (auto child : node->children) {
                childIds->elements.push_back(child->id);
            }
            return nativeReturn(childIds);
        }
        return nativeReturn();

    case B3D_InstDistanceToNearestVertex: {
        auto position = node->worldPosition;
        auto origin = transformByRows(
            {sub(argInt(1), position.x), sub(argInt(2), position.y), sub(argInt(3), position.z)},
            node->worldRotation);
        return nativeReturn(
            effects::B3D_FindDistanceToNearestBodyVertex(data, *node, {0, 1, 0, true, argInt(4)}, origin));
    }

    case B3D_InstGetPathNr:
        return nativeReturn(node->pathIndex);
    case B3D_InstSetIcon:
        if (args.size() == 3) {
            graph.setIcon(*node, argInt(1), argInt(2));
        }
        if (args.size() == 7) {
            graph.setIconSubrect(*node, argInt(1), argInt(2), argInt(3), argInt(4), argInt(5), argInt(6));
        }
        return nativeReturn();
    case B3D_InstSetColorModifier:
        node->colorModifier = {argInt(1), argInt(2), argInt(3), argInt(4)};
        return nativeReturn();
    case B3D_InstGetScale:
        return nativeReturn(vectorResult(node->scale));

    case B3D_InstGetCollCenterX:
    case B3D_InstGetCollCenterY:
    case B3D_InstGetCollCenterZ:
        return nativeReturn(command == B3D_InstGetCollCenterX   ? node->collisionCenter.x
                            : command == B3D_InstGetCollCenterY ? node->collisionCenter.y
                                                                : node->collisionCenter.z);

    default:
        break;
    }

    if (!isCamera) {
        return nativeReturn();
    }
    auto* camera = node;
    switch (command) {
    case B3D_CameraFree:
        graph.destroy(*camera);
        return nativeReturn();

    case B3D_CameraSetViewPort:
        applyViewport(*camera);
        return nativeReturn();

    case B3D_CameraGetViewPort: {
        auto& bounds = camera->viewport;
        return nativeReturn(array({bounds[2], bounds[3], bounds[0], bounds[1]}));
    }

    case B3D_CameraGetFlags:
        return nativeReturn(int(camera->cameraFlags));
    case B3D_CameraSetFlags:
        camera->cameraFlags = argInt(1);
        return nativeReturn();
    case B3D_CameraSetPri:
        camera->priority = argInt(1);
        return nativeReturn();
    case B3D_CameraSetFocus:
        camera->focus = argInt(1);
        return nativeReturn();
    case B3D_CameraGetFocus:
        return nativeReturn(camera->focus);
    case B3D_CameraSetBackgroundColor:
        camera->backgroundColor = argVector(1);
        return nativeReturn();

    case B3D_CameraSetAspectRatio:
        camera->aspectX = kFixedOne;
        camera->aspectY = argInt(1);
        return nativeReturn();
    case B3D_CameraSetAspect:
        camera->aspectX = argInt(1);
        camera->aspectY = argInt(2);
        return nativeReturn();

    case B3D_CameraSetFog:
        if (argInt(1)) {
            const unsigned red = argInt(2);
            const unsigned green = argInt(3);
            const unsigned blue = argInt(4);
            const int color = static_cast<int>((red << 16) + (green << 8) + blue);
            updateCameraFogParameters(*camera, color, argInt(5), argInt(6));
        } else {
            updateCameraFogParameters(*camera, -1, 0, 0);
        }
        return nativeReturn();
    case B3D_CameraSetCausticAnim:
        if (argInt(1)) {
            camera->causticAnimation = {};
            camera->causticId =
                data.animations.initialize(camera->causticAnimation, argInt(1), time.gameTimeMs) ? argInt(1)
                                                                                                 : 0;
        }
        return nativeReturn();
    case B3D_CameraSetFadeValue:
        camera->fadeValue = argInt(1);
        return nativeReturn();
    case B3D_CameraSetEnvironmentSource:
        if (auto other = graph.find(argInt(1)); other && (other->flags & InstanceFlag::Camera)) {
            camera->setEnvironmentSource(other);
        }
        return nativeReturn();

    case B3D_CameraCalcFOV: {
        constexpr double kFovUnitsPerRadian = 3183.098861837907;
        constexpr double kMaxFieldOfView = 2500.;
        const float extent = float(argInt(1)) / kFixedOne;
        const float distance = float(argInt(2)) / kFixedOne;
        const float scale = cameraScale(argInt(3));
        const float radians = std::atan(extent / (distance * scale));
        double fov = double(radians) * kFovUnitsPerRadian;
#ifdef _WIN32
        fov = float(fov);
#endif
        return nativeReturn(int(std::min(kMaxFieldOfView, fov)));
    }

    case B3D_CameraCalcDist: {
        constexpr double kRadiansPerFovUnit = 0.0003141592653589793;
        const float extent = float(argInt(1)) / kFixedOne;
        const float tangent = std::tan(float(double(argInt(2)) * kRadiansPerFovUnit));
        const float scale = cameraScale(argInt(3));
        const float distance = extent / (tangent * scale) * kFixedOne;
        return nativeReturn(truncateToWord(distance));
    }

    case B3D_CameraSetOrientation: {
        Basis first;
        Basis second;
        fromEuler(first, angles(argArrayVector(1)));
        fromEuler(second, angles(argArrayVector(2)));
        multiply(first, second, camera->rotation);
        return nativeReturn();
    }

    case B3D_CameraShake:
        // ORIGINAL_BEHAVIOR: Each offset is amplitude minus a bounded draw. At
        // amplitude 1 each angle can stay put or rise by one, but never decrease.
        if (argInt(1) > 0) {
            auto orientation = toEuler(camera->rotation);
            orientation.alpha =
                add(orientation.alpha, sub(argInt(1), data.random.X_LongRandom(add(argInt(1), argInt(1)))));
            orientation.beta =
                add(orientation.beta, sub(argInt(1), data.random.X_LongRandom(add(argInt(1), argInt(1)))));
            fromEuler(camera->rotation, orientation);
        }
        return nativeReturn();
    default:
        return {};
    }
}

} // namespace x3fl::client

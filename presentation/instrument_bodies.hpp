#pragma once

#include "../engine3d/fixed_math.hpp"
#include "cockpit_state.hpp"
#include "icon_types.hpp"

namespace x3fl::engine3d {
class SceneGraph;
class TableScenes;
struct JobScene;
}

namespace x3fl::presentation {

struct TextureSize {
    Word width{};
    Word height{};
};

// The cockpit owns instrument bodies. Lower-level scene calls address the same
// B3D instances and scenes that are referenced by the B3D and INS save sections.
class InstrumentScene {
public:
    InstrumentScene(engine3d::SceneGraph& graph, engine3d::TableScenes& cuts) : graph_(graph), cuts_(cuts) {}

    InstanceRef allocateInstance(bool light);
    void freeInstance(InstanceRef);
    void clearName(InstanceRef);
    void setBody(InstanceRef, Word bodyId);
    void addToScene(InstanceRef, SceneRef);
    void removeFromScene(InstanceRef, SceneRef);
    SceneRef sceneOf(InstanceRef) const;
    void setSize(InstanceRef, Word size);
    engine3d::Vec3 position(InstanceRef) const;
    Word size(InstanceRef) const;
    void setPosition(InstanceRef, Vec3 position);
    void setRotation(InstanceRef, Vec3 euler);
    void setAlpha(InstanceRef, Word alpha);
    void addFlags2(InstanceRef, std::uint32_t bits);
    void setIcon(InstanceRef, Word atlas, Word icon);
    void setIconSubrect(InstanceRef, Word atlas, Word icon, Word x, Word y, Word uScale, Word vScale);
    void makeCollisionBox(InstanceRef, Word mesh);
    bool loadCut(Word cut);
    void startPath(InstanceRef, Word cut, Word path);
    void stopPath(InstanceRef);
    std::uint32_t jobFlags(InstanceRef) const;
    engine3d::JobScene* findScene(SceneRef) const;

private:
    engine3d::SceneGraph& graph_;
    engine3d::TableScenes& cuts_;
};

class HudTextures {
public:
    virtual ~HudTextures() = default;
    virtual std::optional<TextureSize> openBitmap(Word texture) = 0;
    virtual void fill(Word texture, Word x, Word y, Word width, Word height, std::uint32_t rgb) = 0;
    virtual void textBlock(Word texture, std::string_view, Word font, Word x, Word y, Word width,
                           std::uint32_t rgb, Word flags) = 0;
    virtual void pixel(Word texture, Word x, Word y, std::uint32_t rgb) = 0;
};

class InstrumentBodies {
public:
    explicit InstrumentBodies(InstrumentScene& scene) : scene_(scene) {}

    void init(InstrumentBody&, Word bodyId, std::optional<Word> parameter = {});
    InstanceRef ensure(InstrumentBody&);
    void destroy(InstrumentBody&);
    void show(InstrumentBody&, Word bodyId, Word size, SceneRef scene);

    void showDefault(InstrumentBody& b, SceneRef scene) {
        show(b, b.bodyId, -1, scene);
    }

    void hide(InstrumentBody&);
    void showIcon(InstrumentBody&, Word body, Word atlas, Word icon, SceneRef);
    void showIconSubrect(InstrumentBody&, Word body, Word atlas, Word icon, Word x, Word y, Word uScale,
                         Word vScale, SceneRef);
    void showPositionedIcon(InstrumentBody&, Word body, Word atlas, Word icon, SceneRef, Vec3 position,
                            std::uint32_t flags);
    void startPath(InstrumentBody&, Word cut, Word path);
    void stopPath(InstrumentBody&);
    bool finished(const InstrumentBody&) const;

    InstrumentScene& scene() {
        return scene_;
    }

    std::function<void(Word)> destroyOwnedCockpit;

private:
    InstrumentScene& scene_;
};

class HudInstruments {
public:
    HudInstruments(InstrumentBodies& bodies, HudTextures& textures, InstrumentManager& instruments)
        : bodies_(bodies), textures_(textures), manager_(instruments) {}

    void init(Cockpit&, Word gameTime);
    void freeCutsceneBodies(Cockpit&);
    void destroyEmbeddedBodies(Cockpit&, const std::function<void()>& destroyOverlayScene = {});
    void setMenu(Cockpit&, bool show, Word now);
    void toggleMenu(Cockpit&, Word now);
    void updateMenu(Cockpit&, Word now);
    void displayMessage(Cockpit&, std::optional<std::string_view> text, Word now, Word duration = 20000);
    void updateMessage(Cockpit&, Word now);
    void setNavMap(Cockpit&, bool enabled, Word now);
    void toggleNavMap(Cockpit&, Word now);
    void updateNavMap(Cockpit&, Word now, const std::function<void(Word, ObjectRef)>& draw);
    void setCameraMessage(Cockpit&, std::optional<std::string_view> text);
    void updateCameraMessage(Cockpit&);
    void setGrid(Cockpit&, bool enabled);
    void setDistanceLines(Cockpit&, bool enabled);
    void setTargetBodies(Cockpit&, bool enabled, const std::function<void()>& clearOverlayScene);

private:
    using Panel = std::array<InstrumentBody, 3>;
    void drawMessage(std::optional<std::string_view> text);
    void beginPanel(Panel&, SceneRef);
    void runPanelPaths(Panel&, Word cut, bool stopFirst);
    bool panelFinished(Panel&);
    InstrumentBodies& bodies_;
    HudTextures& textures_;
    InstrumentManager& manager_;
};

void drawRadarLine(HudTextures&, Word texture, Word width, Word height, Word radius, std::uint32_t rgb);
std::pair<Word, Word> statusBarAtlasCoordinates(Word current, Word maximum, Word width, Word row);
} // namespace x3fl::presentation

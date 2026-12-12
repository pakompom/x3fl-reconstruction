#pragma once

#include "../engine3d/texture_animations.hpp"
#include "../movie/movie_system.hpp"
#include "../presentation/instrument_bodies.hpp"
#include "fonts.hpp"

#include <algorithm>
#include <map>

namespace x3fl::recording {
class Recorder;
}

namespace x3fl::video {

class TextureCanvas final : public presentation::HudTextures {
public:
    using Word = std::int32_t;

    TextureCanvas(engine3d::RenderDefinitions& definitions, engine3d::TextureAnimations& animations,
                  TextureLoader& textures, Fonts& fonts, const system::SystemState& settings)
        : definitions_(definitions), animations_(animations), textures_(textures), fonts_(fonts),
          settings_(settings) {}

    recording::Recorder* recording{};
    BitmapRef TC_GetTextureEBM(int id, bool skipUpload);
    BitmapRef TC_GetOriginalTexture(int id);
    void TC_UploadQueuedTextures();
    std::optional<movie::VideoSurface*> cachedMovieSurface(std::int16_t texture);
    unsigned revision(int id) const;
    std::optional<movie::VideoSurface*> movieSurface(std::int16_t texture);
    std::optional<presentation::TextureSize> openBitmap(Word id) override;
    void fill(Word id, Word x, Word y, Word width, Word height, std::uint32_t color) override;
    void pixel(Word id, Word x, Word y, std::uint32_t color) override;
    void textBlock(Word id, std::string_view text, Word font, Word x, Word y, Word right, std::uint32_t color,
                   Word flags) override;
    int B3D_TexTextBlock(Word id, std::string_view text, Word font, Word x, Word y, Word right,
                         std::uint32_t color, Word flags);
    int B3D_TexDrawText(Word id, std::string_view text, Word font, Word x, Word y, Word right,
                        std::uint32_t color, Word flags);
    void B3D_TexLine(Word id, Word x1, Word y1, Word x2, Word y2, std::uint32_t color);
    void B3D_TexCircle(Word id, Word x, Word y, Word radius, Word aspect, std::uint32_t color,
                       bool filled = false);
    void B3D_TexBltBlock(int src, int dst, int sx, int sy, int dx, int dy, int width, int height,
                         int colorKey = -1, int clip = 1, bool alpha = false);
    void B3D_TexBltImage(int dst, std::string_view name, int sx, int sy, int dx, int dy, int width,
                         int height, int screenDepth);
    void B3D_TexRectStretch(int src, int dst, std::int16_t sx, std::int16_t sy, std::int16_t sr,
                            std::int16_t sb, std::int16_t dx, std::int16_t dy, std::int16_t dr,
                            std::int16_t db);
    void B3D_TexBltTiles(int src, int dst, int sx, int sy, int tw, int th, int dx, int dy, int width,
                         int height, int colorKey = -1, bool alpha = false);
    int B3D_TexGetWidth(Word id);
    int B3D_TexGetHeight(Word id);
    Fonts::Lines B3D_TexGetTextArray(Word id, std::string_view text, int font, int width, unsigned flags);
    int B3D_TexTextBlockCentered(Word id, std::string_view text, int font, int x, int y, int width,
                                 int height, std::uint32_t color, unsigned flags);
    std::function<void(bool resetRenderState)> clearDeviceBindings;
    std::function<void(Word id)> releaseDeviceTexture;
    std::function<void(Word, const BitmapRef&, unsigned)> uploadMovieFrame;
    void TC_ReleaseCachedTextures();
    void TC_MemoryFlush(bool includePersistent);

    void clear() {
        pendingUploads_.clear();
        slots_.clear();
    }

private:
    struct Cached {
        BitmapRef bitmap;
        movie::VideoSurface surface;
        unsigned revision{};
        bool uploadQueued{};
    };

    std::vector<Word> collectionPath_;

    template <class Draw> void drawTiles(Word id, Draw draw) {
        const auto* def = animations_.find(-id);
        // ORIGINAL_DEVIATION: Bound recursive collection drawing and skip cycles.
        // Another tile on a separate branch can still draw into the same collection.
        if (!def || collectionPath_.size() >= 64 ||
            std::ranges::find(collectionPath_, id) != collectionPath_.end()) {
            return;
        }
        collectionPath_.push_back(id);

        struct Pop {
            std::vector<Word>& path;

            ~Pop() {
                path.pop_back();
            }
        } pop{collectionPath_};

        for (const auto& tile : def->tiles) {
            draw(tile);
        }
    }

    std::vector<Word> pendingUploads_;
    void queueUpload(int id);
    movie::VideoSurface* getMovieSurface(Word id, Cached& slot);
    std::map<Word, Cached> slots_;
    std::optional<std::string> imageName_;
    BitmapRef blitImage_;
    engine3d::RenderDefinitions& definitions_;
    engine3d::TextureAnimations& animations_;
    TextureLoader& textures_;
    Fonts& fonts_;
    const system::SystemState& settings_;
    BitmapRef TC_LoadOriginalTexture(Word id);
    int scale(Word id) const;
    ImageLevel* writable(Word id);
};

} // namespace x3fl::video

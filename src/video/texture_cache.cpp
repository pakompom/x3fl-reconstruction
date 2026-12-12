#include "engine3d/render/render_material.hpp"
#include "texture_canvas.hpp"

namespace x3fl::video {

// TC_LoadOriginalTexture and TC_ReloadTexture. Linux 0x080cd040, 0x080ce800 | Windows 0x00512650, 0x00513730
BitmapRef TextureCanvas::TC_LoadOriginalTexture(int id) {
    if (unsigned(id) >= definitions_.textures.size()) {
        return {};
    }
    auto& slot = slots_[id];
    if (!slot.bitmap) {
        slot.bitmap = engine3d::loadMaterialTexture(textures_, definitions_, id, settings_.interfaceScale,
                                                    settings_.renderFlags);
    }
    return slot.bitmap;
}

// TC_GetOriginalTexture and TC_GetOriginalTextureByID. Linux 0x080ce8c0, 0x080ce920 | Windows 0x00513790
BitmapRef TextureCanvas::TC_GetOriginalTexture(int id) {
    const auto index = static_cast<std::int16_t>(id);
    if (unsigned(index) >= definitions_.textures.size()) {
        return {};
    }
    auto found = slots_.find(index);
    if (found != slots_.end() && found->second.bitmap) {
        return found->second.bitmap;
    }
    if (unsigned(index) < definitions_.materials.size() && !definitions_.materials[index].texture) {
        return {};
    }
    return TC_LoadOriginalTexture(index);
}

// TC_QueueTextureUpload and TC_UploadQueuedTextures. Linux 0x080ce2f0, 0x080ce340
// Windows directly unlocks the Direct3D surface during B3D_RenderScenes 0x0048bbf0.
void TextureCanvas::queueUpload(int id) {
    auto& slot = slots_[id];
    if (slot.uploadQueued) {
        return;
    }
    pendingUploads_.push_back(id);
    slot.uploadQueued = true;
}

void TextureCanvas::TC_UploadQueuedTextures() {
    while (!pendingUploads_.empty()) {
        auto& slot = slots_[pendingUploads_.back()];
        pendingUploads_.pop_back();
        slot.uploadQueued = false;
        if (slot.bitmap) {
            ++slot.revision;
        }
    }
}

// Linux 0x080ce500 | Windows 0x00513640
BitmapRef TextureCanvas::TC_GetTextureEBM(int id, bool skipUpload) {
    const auto index = static_cast<std::int16_t>(id);
    if (unsigned(index) >= definitions_.textures.size() ||
        (unsigned(index) < definitions_.materials.size() && !definitions_.materials[index].texture)) {
        return {};
    }
    auto bitmap = TC_LoadOriginalTexture(index);
    if (bitmap && !skipUpload) {
        queueUpload(index);
    }
    return bitmap;
}

// Linux 0x080ce6a0 | Windows 0x005136b0
void TextureCanvas::TC_MemoryFlush(bool includePersistent) {
    if (clearDeviceBindings) {
        clearDeviceBindings(true);
    }
#ifdef _WIN32
    // ORIGINAL_BEHAVIOR: [port] Linux can flush unreferenced persistent surfaces on request. Windows always keeps them.
    includePersistent = false;
#endif
    for (auto& [id, slot] : slots_) {
        if (!slot.bitmap || unsigned(id) >= definitions_.textures.size()) {
            continue;
        }
        const auto& entry = definitions_.textures[id];
        if (entry.references || (!includePersistent && (entry.flags & engine3d::TextureEntry::Persistent))) {
            continue;
        }
        if (releaseDeviceTexture) {
            releaseDeviceTexture(id);
        }
        slot.surface = {};
        slot.bitmap.reset();
        ++slot.revision;
    }
}

// TC_ReleaseCachedTextures and B3D_FreeMaterialsAndTextures. Linux 0x080cdb60, 0x08087540 | Windows 0x00513180, 0x004a6f50
void TextureCanvas::TC_ReleaseCachedTextures() {
    if (clearDeviceBindings) {
        clearDeviceBindings(false);
    }
    pendingUploads_.clear();
    for (auto& [id, slot] : slots_) {
        if (slot.bitmap && releaseDeviceTexture) {
            releaseDeviceTexture(id);
        }
        slot.bitmap.reset();
        slot.surface = {};
        slot.uploadQueued = false;
        ++slot.revision;
    }
    for (auto& entry : definitions_.textures) {
        entry.references = 0;
    }
    imageName_.reset();
    blitImage_.reset();
}

unsigned TextureCanvas::revision(int id) const {
    auto found = slots_.find(id);
    return found == slots_.end() ? 0 : found->second.revision;
}

ImageLevel* TextureCanvas::writable(int id) {
    auto bitmap = TC_GetTextureEBM(id, false);
    return bitmap ? bitmap->lockPixels() : nullptr;
}

movie::VideoSurface* TextureCanvas::getMovieSurface(Word id, Cached& slot) {
    if (!slot.bitmap) {
        return nullptr;
    }
    auto* image = uploadMovieFrame ? slot.bitmap->lockPixelsForUpload() : slot.bitmap->lockPixels();
    if (!image) {
        return nullptr;
    }
    movie::PixelFormat format;
    switch (image->format) {
    case Format::Rgba:
        format = movie::PixelFormat::Rgba32;
        break;
    case Format::Bgra:
        format = movie::PixelFormat::Bgra32;
        break;
    case Format::Rgb:
        format = movie::PixelFormat::Rgb24;
        break;
    case Format::Bgr:
        format = movie::PixelFormat::Bgr24;
        break;
    default:
        return nullptr;
    }
    slot.surface = {image->width,
                    image->height,
                    image->pitch ? image->pitch : image->width * (slot.bitmap->depth / 8),
                    format,
                    image->pixels,
                    [this, id] {
                        auto& cache = slots_.at(id);
                        ++cache.revision;
                        if (uploadMovieFrame) {
                            uploadMovieFrame(id, cache.bitmap, cache.revision);
                        }
                    }};
    return &slot.surface;
}

// TC_AssignCachedBitmap. Linux 0x080ce2b0 | Windows MOV_UpdateMovies 0x004b4820
std::optional<movie::VideoSurface*> TextureCanvas::cachedMovieSurface(std::int16_t id) {
    if (unsigned(id) >= definitions_.textures.size()) {
        return {};
    }
    auto it = slots_.find(id);
    return it == slots_.end() ? nullptr : getMovieSurface(id, it->second);
}

std::optional<movie::VideoSurface*> TextureCanvas::movieSurface(std::int16_t id) {
    if (unsigned(id) >= definitions_.textures.size()) {
        return {};
    }
    if (!TC_GetTextureEBM(id, true)) {
        return nullptr;
    }
    return getMovieSurface(id, slots_[id]);
}

} // namespace x3fl::video

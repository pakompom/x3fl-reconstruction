#include "d3d_renderer.hpp"

#include "engine3d/render/scene_buffers.hpp"
#include "system/game_string.hpp"
#include "system/hash_table.hpp"
#include "system/native_memory.hpp"
#include "system/settings.hpp"
#include "system/settings_flags.hpp"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "d3d_state_manager.hpp"
#include "video/win32/win_video_mode.hpp"

#include <windows.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <d3d9.h>
#include <limits>
#include <map>
#include <utility>

namespace x3fl::engine3d {

namespace RenderFlag2 = system::RenderFlag2;

namespace {
template <class T> class Com {
public:
    Com() = default;

    ~Com() {
        reset();
    }

    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;

    Com(Com&& o) noexcept : ptr_(std::exchange(o.ptr_, nullptr)) {}

    Com& operator=(Com&& o) noexcept {
        if (this != &o) {
            reset(std::exchange(o.ptr_, nullptr));
        }
        return *this;
    }

    T* get() const {
        return ptr_;
    }

    T* operator->() const {
        return ptr_;
    }

    explicit operator bool() const {
        return ptr_ != nullptr;
    }

    T** put() {
        reset();
        return &ptr_;
    }

    void reset(T* p = nullptr) {
        if (ptr_) {
            ptr_->Release();
        }
        ptr_ = p;
    }

private:
    T* ptr_{};
};

// The shipped June 2008 D3DX runtime exports these interfaces. Current Windows SDKs omit their headers.
using Handle = const char*;
enum class FxMethod {
    release = 2,
    ParameterByName = 9,
    ParameterElement = 11,
    Technique = 12,
    TechniqueByName = 13,
    Pass = 14,
    AnnotationByName = 19,
    SetValue = 20,
    SetBool = 22,
    GetBool = 23,
    SetInt = 26,
    GetInt = 27,
    SetFloat = 30,
    SetFloatArray = 32,
    SetVector = 34,
    SetMatrix = 38,
    SetString = 50,
    GetString = 51,
    SetTexture = 52,
    SetTechnique = 58,
    CurrentTechnique = 59,
    NextValidTechnique = 61,
    IsParameterUsed = 62,
    Begin = 63,
    BeginPass = 64,
    EndPass = 66,
    End = 67,
    LostDevice = 69,
    ResetDevice = 70,
    SetStateManager = 71,
    BeginBlock = 73,
    EndBlock = 74,
    ApplyBlock = 75,
    DeleteBlock = 76
};
enum class MeshMethod {
    release = 2,
    Faces = 4,
    Vertices = 5,
    Stride = 8,
    Clone = 12,
    GetVertices = 13,
    GetIndices = 14,
    LockVertices = 15,
    UnlockVertices = 16,
    LockIndices = 17,
    UnlockIndices = 18,
    PointRepsToAdjacency = 20,
    GenerateAdjacency = 22,
    OptimizeInPlace = 27
};

template <typename Method> struct D3DXInterface {
    void(STDMETHODCALLTYPE** methods)();

    template <class R = HRESULT, class... A> R call(Method method, A... args) {
        using Fn = R(STDMETHODCALLTYPE*)(D3DXInterface*, A...);
        return reinterpret_cast<Fn>(methods[unsigned(method)])(this, args...);
    }

    void Release() {
        call<ULONG>(Method::release);
    }
};

using Effect9 = D3DXInterface<FxMethod>;
using Mesh9 = D3DXInterface<MeshMethod>;
using CreateMesh = HRESULT(WINAPI*)(DWORD, DWORD, DWORD, const D3DVERTEXELEMENT9*, IDirect3DDevice9*,
                                    Mesh9**);
using CleanMesh = HRESULT(WINAPI*)(DWORD, Mesh9*, const DWORD*, Mesh9**, DWORD*, void**);
using CreateEffect = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT, const void*, void*, DWORD, void*,
                                      Effect9**, void**);
using ShaderProfile = const char*(WINAPI*)(IDirect3DDevice9*);
using CheckTexture = HRESULT(WINAPI*)(IDirect3DDevice9*, UINT*, UINT*, UINT*, DWORD, D3DFORMAT*, D3DPOOL);
using CheckCube = HRESULT(WINAPI*)(IDirect3DDevice9*, UINT*, UINT*, DWORD, D3DFORMAT*, D3DPOOL);
template <class T> using LoadLookup = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT, T**);

struct Effect {
    Com<Effect9> object;
    std::unordered_map<std::string, Handle> parameters;
    Handle recordingTechnique{};

    struct BoundTexture {
        IDirect3DBaseTexture9* surface{};
        Word id{-1};
    };

    std::map<Handle, BoundTexture> bindings;
    const std::function<void(Word, int)>* references{};

    void changeReference(Word id, int delta) const {
        if (id >= 0 && references && *references) {
            (*references)(id, delta);
        }
    }

    Handle parameter(const char* name) {
        auto [it, added] = parameters.try_emplace(name, nullptr);
        if (added) {
            it->second = object->call<Handle>(FxMethod::ParameterByName, Handle{}, name);
        }
        if (it->second && recordingTechnique &&
            !object->call<BOOL>(FxMethod::IsParameterUsed, it->second, recordingTechnique)) {
            return nullptr;
        }
        return it->second;
    }

    void integer(const char* name, int value) {
        if (auto p = parameter(name)) {
            object->call(FxMethod::SetInt, p, value);
        }
    }

    int integerValue(const char* name) {
        int value = 0;
        if (auto p = parameter(name)) {
            object->call(FxMethod::GetInt, p, &value);
        }
        return value;
    }

    void boolean(const char* name, bool value) {
        if (auto p = parameter(name)) {
            object->call(FxMethod::SetBool, p, BOOL(value));
        }
    }

    bool flag(const char* name) {
        BOOL value = FALSE;
        if (auto p = parameter(name)) {
            object->call(FxMethod::GetBool, p, &value);
        }
        return value != FALSE;
    }

    void scalar(const char* name, float value) {
        if (auto p = parameter(name)) {
            object->call(FxMethod::SetFloat, p, value);
        }
    }

    void vector(const char* name, const std::array<float, 4>& v) {
        if (auto p = parameter(name)) {
            object->call(FxMethod::SetVector, p, v.data());
        }
    }

    void matrix(const char* name, const FloatMatrix& m) {
        if (auto p = parameter(name)) {
            object->call(FxMethod::SetMatrix, p, m.data());
        }
    }

    // D3D_BindEffectTexture. Linux 0x0816d0a0 binds by unit | Windows 0x004da9e0
    bool texture(const char* name, IDirect3DBaseTexture9* surface, Word id = -1) {
        auto p = parameter(name);
        if (!p) {
            return false;
        }
        auto found = bindings.find(p);
        // ORIGINAL_BEHAVIOR: A matching device pointer leaves the original logical texture reference in place.
        if (found != bindings.end() && found->second.surface == surface) {
            return true;
        }
        if (FAILED(object->call(FxMethod::SetTexture, p, surface))) {
            return false;
        }
        if (found != bindings.end()) {
            changeReference(found->second.id, -1);
        }
        bindings[p] = {surface, id};
        changeReference(id, 1);
        return true;
    }

    // D3D_UnbindBitmapFromEffects. Linux frees the GL texture name | Windows 0x004dac00
    void unbind(IDirect3DBaseTexture9* surface) {
        if (!surface) {
            return;
        }
        for (auto& [p, t] : bindings) {
            if (t.surface == surface) {
                object->call(FxMethod::SetTexture, p, nullptr);
                changeReference(t.id, -1);
                t = {};
            }
        }
    }

    // D3D_ClearEffectTextureBindings / D3D_RemoveEffectTextureBindings. Windows 0x004dab10, 0x004dad00
    void clearBindings() {
        for (const auto& [p, t] : bindings) {
            object->call(FxMethod::SetTexture, p, nullptr);
            changeReference(t.id, -1);
        }
        bindings.clear();
    }

    bool select(const char* technique) {
        Handle h = object->call<Handle>(FxMethod::TechniqueByName, technique);
        if (!h && FAILED(object->call(FxMethod::NextValidTechnique, Handle{}, &h))) {
            return false;
        }
        return h && SUCCEEDED(object->call(FxMethod::SetTechnique, h));
    }

    template <class Draw> void drawPasses(UINT count, Draw draw) {
        for (UINT i = 0; i < count; ++i) {
            if (SUCCEEDED(object->call(FxMethod::BeginPass, i))) {
                draw();
                object->call(FxMethod::EndPass);
            }
        }
        object->call(FxMethod::End);
    }

    template <class Draw> void passes(Draw draw) {
        UINT count = 0;
        if (SUCCEEDED(object->call(FxMethod::Begin, &count, DWORD(1)))) {
            drawPasses(count, draw);
        }
    }
};

// S3D_FreeEffectRecord. Linux 0x0816eae0 | Windows 0x004db7b0
struct DeviceEffect {
    std::array<Effect, 2> slots;
    system::GameString<0> name;

    ~DeviceEffect() {
        for (auto& slot : slots) {
            slot.clearBindings();
        }
    }
};

struct ShaderEffect {
    Word id{};
    system::GameString<0> name;
    system::RecordPtr<DeviceEffect, 0, 16> device;

    explicit ShaderEffect(std::string_view effectName) : name(effectName) {}
};

class ShaderEffects {
    system::HashTable<system::RecordPtr<ShaderEffect, 3, 12>> records_;

public:
    // B3DB_FindShaderEffectByName / B3DB_AllocShaderEffect. Linux 0x080832e0, 0x080831d0 | Windows 0x004a3010, 0x004a2ea0
    ShaderEffect& get(std::string_view name) {
        for (Word key = records_.nextKey(); key; key = records_.nextKey(key)) {
            auto& record = **records_.find(key);
            auto stored = record.name.view();
            if (stored.size() == name.size() && !_strnicmp(stored.data(), name.data(), name.size())) {
                return record;
            }
        }
        auto record = system::makeRecord<ShaderEffect, 3, 12>(name);
        auto* added = record.get();
        added->id = records_.allocateKey(std::move(record));
        return *added;
    }

    // B3DB_FreeShaderEffect. Linux 0x08083220 | Windows 0x004a2f80
    void free(ShaderEffect& effect) {
        records_.remove(effect.id);
    }

    template <class Visit> void visit(Visit fn) {
        for (Word key = records_.nextKey(); key; key = records_.nextKey(key)) {
            auto& record = **records_.find(key);
            if (record.device) {
                for (auto& slot : record.device->slots) {
                    if (slot.object) {
                        fn(slot);
                    }
                }
            }
        }
    }

    void clear() {
        while (auto first = records_.nextKey()) {
            records_.remove(first);
        }
    }
};

constexpr const char* kTextureNames[]{"t_DiffuseTexture",  "t_BumpTexture",    "t_SpecularTexture",
                                      "t_LightMapTexture", "t_CubeMapTexture", "t_DetailTexture",
                                      "t_OcclusionTexture"};

struct LookupTextures {
    Com<IDirect3DCubeTexture9> normalization;
    Com<IDirect3DTexture9> power;
    Com<IDirect3DTexture9> deriveZ;
    std::array<Com<IDirect3DTexture9>, 10> raceLighting;

    // Linux uses arithmetic in the compiled GLSL variants. Windows 0x004f3521, in S_Create3DDevice.
    void load(HMODULE library, IDirect3DDevice9* device, const vfs::AssetStore& assets,
              std::string_view profile) {
        if (profile == "1_1" || profile == "2_b" || profile == "3_0") {
            return;
        }
        auto check = reinterpret_cast<CheckTexture>(GetProcAddress(library, "D3DXCheckTextureRequirements"));
        auto checkCube =
            reinterpret_cast<CheckCube>(GetProcAddress(library, "D3DXCheckCubeTextureRequirements"));
        auto create = reinterpret_cast<LoadLookup<IDirect3DTexture9>>(
            GetProcAddress(library, "D3DXCreateTextureFromFileInMemory"));
        auto createCube = reinterpret_cast<LoadLookup<IDirect3DCubeTexture9>>(
            GetProcAddress(library, "D3DXCreateCubeTextureFromFileInMemory"));
        if (!check || !checkCube || !create || !createCube) {
            return;
        }
        auto load = [&](const std::string& name, auto createTexture, auto& result) {
            auto file = assets.readPreferred("dds/" + name, "pck dds");
            if (file && file->size() <= UINT_MAX) {
                createTexture(device, file->data(), UINT(file->size()), result.put());
            }
        };
        UINT width = 256;
        UINT height = 256;
        UINT cubeSize = 256;
        UINT levels = 1;
        D3DFORMAT format = D3DFMT_G16R16;
        check(device, &width, &height, &levels, 0, &format, D3DPOOL_MANAGED);
        constexpr const char* kRaces[]{"argon", "khaak",   "split",  "teladi",   "xenon",
                                       "boron", "paranid", "terran", "asteroid", "default"};
        std::string suffix = profile == "1_4" ? "_lighting_blinn_" : "_lighting_";
        suffix += format == D3DFMT_G16R16 ? "G16R16" : "XRGB8";
        for (std::size_t i = 0; i < raceLighting.size(); ++i) {
            load(kRaces[i] + suffix, create, raceLighting[i]);
        }

        format = D3DFMT_L16;
        check(device, &width, &height, &levels, 0, &format, D3DPOOL_MANAGED);
        const std::string precision = format == D3DFMT_L16 ? "L16" : "L8";
        load("pow_" + precision, create, power);
        if (profile != "1_4") {
            load("derive_z_" + precision, create, deriveZ);
        }

        format = D3DFMT_A2B10G10R10;
        checkCube(device, &cubeSize, &levels, 0, &format, D3DPOOL_MANAGED);
        const char* cube = "normalize_8bit";
        if (format == D3DFMT_A2B10G10R10) {
            cube = "normalize_10bit_ABGR";
        } else if (format == D3DFMT_A2R10G10B10) {
            cube = "normalize_10bit_ARGB";
        } else if (format == D3DFMT_A16B16G16R16) {
            cube = "normalize_16bit_ABGR";
        }
        load(cube, createCube, normalization);
    }

    // Linux GLSL fragment lighting | Windows 0x004e1470, S3D_RenderMaterialPasses.
    void bind(Effect& fx) const {
        if (normalization) {
            fx.texture("t_NormalizeTex0", normalization.get());
        }
        if (power) {
            fx.texture("t_POW_Tex", power.get());
        }
        if (deriveZ) {
            fx.texture("t_Derive_ZTex", deriveZ.get());
        }
        constexpr const char* kParameters[]{
            "t_argon_LightingTex",    "t_khaak_LightingTex", "t_split_LightingTex",   "t_teladi_LightingTex",
            "t_xenon_LightingTex",    "t_boron_LightingTex", "t_paranid_LightingTex", "t_terran_LightingTex",
            "t_asteroid_LightingTex", "t_Race_Lighting"};
        // ORIGINAL_BEHAVIOR: Effects exposing several race samplers get only the first one declared in this order.
        for (std::size_t i = 0; i < raceLighting.size(); ++i) {
            if (!raceLighting[i] || !fx.parameter(kParameters[i])) {
                continue;
            }
            fx.texture(kParameters[i], raceLighting[i].get());
            break;
        }
    }
};

struct Texture {
    Com<IDirect3DBaseTexture9> object;
    std::string name;
    Word flags{};
    Word scale{};
    unsigned renderFlags{};
    std::uint64_t revision{};
    std::weak_ptr<video::Bitmap> source;
    bool fromOverride{};
    bool lookedUp{};
    bool cube{};
    bool defaultPool{};
};

struct DeleteParameterBlock {
    Effect9* effect{};

    void operator()(Handle block) const {
        effect->call(FxMethod::DeleteBlock, block);
    }
};

using ParameterBlock = std::unique_ptr<const char, DeleteParameterBlock>;

struct GroupBuffers {
    ParameterBlock material;
    ParameterBlock depthMaterial;
    Com<IDirect3DVertexBuffer9> vertices;
    Com<IDirect3DIndexBuffer9> indices;
    UINT stride{};
    UINT vertexCount{};
    UINT faceCount{};
    bool compact{};
};

using MeshBuffers = std::vector<std::vector<GroupBuffers>>;
using Point = std::array<float, 4>;

D3DVERTEXELEMENT9 element(WORD offset, BYTE type, BYTE usage, BYTE index = 0) {
    return {0, offset, type, D3DDECLMETHOD_DEFAULT, usage, index};
}

// S3D_CreateVertexDeclarations. Linux 0x0816f200 | Windows 0x004eb570
auto meshElements(bool tangents, bool half, bool dec3) {
    const WORD normalOffset = half ? 16 : 28;
    const WORD normalSize = dec3 ? 4 : half ? 8 : 12;
    const BYTE normalType = dec3 ? D3DDECLTYPE_DEC3N : half ? D3DDECLTYPE_FLOAT16_4 : D3DDECLTYPE_FLOAT3;
    std::array<D3DVERTEXELEMENT9, 6> layout{
        element(0, half ? D3DDECLTYPE_FLOAT16_4 : D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_POSITION),
        element(half ? 8 : 12, half ? D3DDECLTYPE_FLOAT16_4 : D3DDECLTYPE_FLOAT4, D3DDECLUSAGE_TEXCOORD),
        element(normalOffset, normalType, D3DDECLUSAGE_NORMAL),
        D3DDECL_END(),
        D3DDECL_END(),
        D3DDECL_END()};
    if (tangents) {
        layout[3] = element(normalOffset + normalSize, normalType, D3DDECLUSAGE_TANGENT);
        layout[4] = element(normalOffset + 2 * normalSize, normalType, D3DDECLUSAGE_BINORMAL);
    }
    return layout;
}

template <typename Operation> HRESULT deviceOperation(Operation operation) {
    auto hr = operation();
    if (FAILED(hr)) {
        if (hr == E_OUTOFMEMORY || hr == D3DERR_OUTOFVIDEOMEMORY) {
            system::relieveMemoryPressure();
        }
        hr = operation();
    }
    return hr;
}

// S_3DCleanAndOptimizeMesh. Linux 0x0816f200 uploads the original face order | Windows 0x004dd130
void optimizeMesh(Com<Mesh9>& mesh, CleanMesh clean) {
    std::vector<DWORD> adjacency(std::size_t(mesh->call<DWORD>(MeshMethod::Faces)) * 3);
    std::vector<DWORD> cleanedAdjacency(adjacency.size());
    if (FAILED(deviceOperation(
            [&] { return mesh->call(MeshMethod::GenerateAdjacency, 1e-6f, adjacency.data()); })) &&
        FAILED(deviceOperation(
            [&] { return mesh->call(MeshMethod::PointRepsToAdjacency, nullptr, adjacency.data()); }))) {
        return;
    }
    Com<Mesh9> cleaned;
    constexpr DWORD kRemoveBackFacesAndBowties = 3;
    constexpr DWORD kVertexCache = 0x04000000;
    if (SUCCEEDED(deviceOperation([&] {
            return clean(kRemoveBackFacesAndBowties, mesh.get(), adjacency.data(), cleaned.put(),
                         cleanedAdjacency.data(), nullptr);
        })) &&
        cleaned) {
        mesh = std::move(cleaned);
        adjacency.swap(cleanedAdjacency);
    }
    deviceOperation([&] {
        return mesh->call(MeshMethod::OptimizeInPlace, kVertexCache, adjacency.data(), nullptr, nullptr,
                          nullptr);
    });
}

// S_3DCreatePart / S_3D_ConvertToSmallMesh. Linux 0x0816f200 | Windows 0x004dbea0, 0x004dd560
GroupBuffers createMeshGroup(IDirect3DDevice9* device, CreateMesh create, CleanMesh clean,
                             const RenderGroup& group, bool half, bool dec3, bool managed, DWORD processing) {
    GroupBuffers gpu;
    auto size = group.indices() / 3;
    if (!size || size > UINT_MAX || !group.vertexCount ||
        std::uint64_t(group.stride()) * group.vertexCount != group.vertexData.size()) {
        return gpu;
    }
    const auto full = meshElements(group.usesTangents, false, false);
    const auto compact = meshElements(group.usesTangents, half, dec3);
    constexpr DWORD kDynamicSystemMemory = 0x990;
    constexpr DWORD kWriteOnly = 0x440;
    constexpr DWORD kManagedBuffers = 0x220;
    constexpr DWORD kUse32BitIndices = 1;
    Com<Mesh9> mesh;
    DWORD flags = kDynamicSystemMemory | processing | (group.largeIndices ? kUse32BitIndices : 0);
    if (FAILED(deviceOperation([&] {
            return create(DWORD(size), group.vertexCount, flags, full.data(), device, mesh.put());
        }))) {
        return gpu;
    }
    auto fill = [&](MeshMethod lock, MeshMethod unlock, const auto& bytes) {
        void* data{};
        if (FAILED(deviceOperation([&] { return mesh->call(lock, DWORD(0), &data); }))) {
            return false;
        }
        std::memcpy(data, bytes.data(), bytes.size());
        return SUCCEEDED(mesh->call(unlock));
    };
    if (!fill(MeshMethod::LockVertices, MeshMethod::UnlockVertices, group.vertexData) ||
        !fill(MeshMethod::LockIndices, MeshMethod::UnlockIndices, group.indexData)) {
        return gpu;
    }
    optimizeMesh(mesh, clean);
    const DWORD compactFlags = kWriteOnly | processing | (managed ? kManagedBuffers : 0) |
                               (mesh->call<DWORD>(MeshMethod::Vertices) > 65535 ? kUse32BitIndices : 0);
    Com<Mesh9> clone;
    if (SUCCEEDED(deviceOperation([&] {
            return mesh->call(MeshMethod::Clone, compactFlags, compact.data(), device, clone.put());
        })) &&
        clone) {
        mesh = std::move(clone);
        gpu.compact = true;
    }
    gpu.stride = mesh->call<DWORD>(MeshMethod::Stride);
    gpu.vertexCount = mesh->call<DWORD>(MeshMethod::Vertices);
    gpu.faceCount = mesh->call<DWORD>(MeshMethod::Faces);
    mesh->call(MeshMethod::GetVertices, gpu.vertices.put());
    mesh->call(MeshMethod::GetIndices, gpu.indices.put());
    return gpu;
}

struct TransferFormat {
    D3DFORMAT format;
    unsigned bytes; // Bytes per pixel or per compressed 4x4 block.
};

TransferFormat transferFormat(video::Format format) {

    switch (format) {
    case video::Format::Rgba:
        return {D3DFMT_A8B8G8R8, 4};
    case video::Format::Bgr:
        return {D3DFMT_R8G8B8, 3};
    case video::Format::Bgra:
        return {D3DFMT_A8R8G8B8, 4};
    case video::Format::Bgrx:
        return {D3DFMT_X8R8G8B8, 4};
    case video::Format::Rgb565:
        return {D3DFMT_R5G6B5, 2};
    case video::Format::Indexed8:
        return {D3DFMT_L8, 1};
    case video::Format::Rg16:
        return {D3DFMT_G16R16, 4};
    case video::Format::L16:
        return {D3DFMT_L16, 2};
    case video::Format::Rgba16:
        return {D3DFMT_A16B16G16R16, 8};
    case video::Format::Dxt1:
        return {D3DFMT_DXT1, 8};
    case video::Format::Dxt3:
        return {D3DFMT_DXT3, 16};
    case video::Format::Dxt5:
        return {D3DFMT_DXT5, 16};
    default:
        return {D3DFMT_UNKNOWN, 0};
    }
}

// S_ReadDDS, S_ReadJPEG, S_ReadTGA, S_UnlockSurface. Linux 0x08169ef0, 0x0816ae80,
// 0x0816b4f0, 0x0819edf0 | Windows 0x004f57e0, 0x004f65b0, 0x004f7b60, 0x004f61b0.
struct TextureTransfers {
    using LoadSurface = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*, const RECT*, const void*,
                                         D3DFORMAT, UINT, const PALETTEENTRY*, const RECT*, DWORD, D3DCOLOR);
    using FilterTexture = HRESULT(WINAPI*)(IDirect3DBaseTexture9*, const PALETTEENTRY*, UINT, DWORD);
    CheckTexture check{};
    CheckCube checkCube{};
    LoadSurface load{};
    FilterTexture filter{};

    bool initialize(HMODULE lib) {
        check = reinterpret_cast<CheckTexture>(GetProcAddress(lib, "D3DXCheckTextureRequirements"));
        checkCube = reinterpret_cast<CheckCube>(GetProcAddress(lib, "D3DXCheckCubeTextureRequirements"));
        load = reinterpret_cast<LoadSurface>(GetProcAddress(lib, "D3DXLoadSurfaceFromMemory"));
        filter = reinterpret_cast<FilterTexture>(GetProcAddress(lib, "D3DXFilterTexture"));
        return check && checkCube && load && filter;
    }

    bool copySurface(IDirect3DSurface9* surface, const video::ImageLevel& image) const {
        const auto source = transferFormat(image.format);
        if (!source.bytes) {
            return copySurface(surface, video::rgbaPixels(image));
        }
        const bool compressed = image.format >= video::Format::Dxt1;
        const auto columns = compressed ? (image.width + 3) / 4 : image.width;
        const auto rows = compressed ? (image.height + 3) / 4 : image.height;
        if (columns <= 0 || rows <= 0) {
            return false;
        }
        UINT rowBytes = UINT(columns) * source.bytes;
        UINT pitch = image.pitch ? UINT(image.pitch) : rowBytes;
        if (pitch < rowBytes || std::uint64_t(rows - 1) * pitch + rowBytes > image.pixels.size()) {
            return false;
        }
        D3DSURFACE_DESC desc{};
        if (FAILED(surface->GetDesc(&desc))) {
            return false;
        }
        const bool sameSize = desc.Width == UINT(image.width) && desc.Height == UINT(image.height);
        D3DLOCKED_RECT locked{};
        if (sameSize && desc.Format == source.format && SUCCEEDED(surface->LockRect(&locked, nullptr, 0))) {
            const bool fits = locked.Pitch >= 0 && UINT(locked.Pitch) >= rowBytes;
            if (fits) {
                for (int y = 0; y < rows; ++y) {
                    std::memcpy(static_cast<BYTE*>(locked.pBits) + std::size_t(y) * locked.Pitch,
                                image.pixels.data() + std::size_t(y) * pitch, rowBytes);
                }
            }
            return SUCCEEDED(surface->UnlockRect()) && fits;
        }
        RECT area{0, 0, image.width, image.height};
        return SUCCEEDED(load(surface, nullptr, nullptr, image.pixels.data(), source.format, pitch, nullptr,
                              &area, sameSize ? 1 : DWORD(-1), 0));
    }

    bool writeLevel(IDirect3DBaseTexture9* texture, const video::Bitmap& bitmap, UINT level) const {
        for (int f = 0; f < (bitmap.cube ? 6 : 1); ++f) {
            if (level >= bitmap.faces[f].size()) {
                return false;
            }
            Com<IDirect3DSurface9> surface;
            auto hr = bitmap.cube
                          ? static_cast<IDirect3DCubeTexture9*>(texture)->GetCubeMapSurface(
                                D3DCUBEMAP_FACES(f), level, surface.put())
                          : static_cast<IDirect3DTexture9*>(texture)->GetSurfaceLevel(level, surface.put());
            if (FAILED(hr) || !copySurface(surface.get(), bitmap.faces[f][level])) {
                return false;
            }
        }
        return true;
    }

    Com<IDirect3DBaseTexture9> upload(IDirect3DDevice9* device, const video::Bitmap& bitmap) const {
        Com<IDirect3DBaseTexture9> result;
        if (auto* original = bitmap.deviceTexture.get()) {
            Com<IDirect3DDevice9> owner;
            if (SUCCEEDED(original->GetDevice(owner.put())) && owner.get() == device) {
                original->AddRef();
                result.reset(original);
                return result;
            }
        }
        if (bitmap.width <= 0 || bitmap.height <= 0 || bitmap.faces[0].empty()) {
            return result;
        }
        UINT width = bitmap.width;
        UINT height = bitmap.height;
        UINT levels = std::clamp(bitmap.requestedLevels, 1, int(std::bit_width(std::max(width, height))));
        D3DPOOL pool = bitmap.usesDefaultPool() ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED;
        auto format = transferFormat(bitmap.storageFormat.value_or(bitmap.faces[0].front().format)).format;
        if (format == D3DFMT_UNKNOWN || format == D3DFMT_A8B8G8R8) {
            format = D3DFMT_A8R8G8B8;
        }
        if (bitmap.opaqueTexture) {
            format = D3DFMT_X8R8G8B8;
        }
        if (bitmap.deviceFormat) {
            format = D3DFORMAT(bitmap.deviceFormat);
        }
        if (bitmap.compressOnUpload) {
            format = D3DFMT_DXT1;
        }
        if (bitmap.cube) {
            IDirect3DCubeTexture9* cube{};
            if (FAILED(checkCube(device, &width, &levels, 0, &format, pool)) || FAILED(deviceOperation([&] {
                    return device->CreateCubeTexture(width, levels, 0, format, pool, &cube, nullptr);
                }))) {
                return {};
            }
            result.reset(cube);
        } else {
            IDirect3DTexture9* texture{};
            if (FAILED(check(device, &width, &height, &levels, 0, &format, pool)) ||
                FAILED(deviceOperation([&] {
                    return device->CreateTexture(width, height, levels, 0, format, pool, &texture, nullptr);
                }))) {
                return {};
            }
            result.reset(texture);
        }
        const UINT supplied = std::min<UINT>(levels, UINT(bitmap.faces[0].size()));
        for (UINT l = 0; l < supplied; ++l) {
            if (!writeLevel(result.get(), bitmap, l)) {
                return {};
            }
        }
        if (supplied < levels &&
            FAILED(filter(result.get(), nullptr, supplied - 1, bitmap.autoMipmaps ? DWORD(-1) : 1))) {
            return {};
        }
        return result;
    }
};

}

struct D3DRenderer::State {
    HMODULE library{};
    IDirect3DDevice9* device{};
    Com<CBaseStateManager> manager;
    TextureTransfers transfers;
    CreateEffect createEffect{};
    InvertDrawMatrix inverse;
    CreateMesh createMesh{};
    CleanMesh cleanMesh{};
    std::string hardwareProfile;
    std::function<void(Word, int)> textureReferences;
    ShaderEffects effects;
    std::map<std::string, LookupTextures> lookups;
    std::map<std::weak_ptr<RenderMesh>, MeshBuffers, std::owner_less<>> meshes;
    std::unordered_map<Word, Texture> textures;

    struct Stream {
        Com<IDirect3DVertexBuffer9> buffer;
        UINT capacity{};
        std::uint64_t updated{};
    };

    std::map<std::weak_ptr<const void>, Stream, std::owner_less<>> streams;
    std::shared_ptr<const void> immediateParticles = std::make_shared<int>();
    std::uint64_t frameNumber{};
    DWORD creationFlags{};
    std::array<Texture, 7> dummy;
    std::array<Com<IDirect3DVertexDeclaration9>, 2> declarations;
    std::array<Com<IDirect3DVertexDeclaration9>, 2> fullDeclarations;
    Com<IDirect3DVertexDeclaration9> particleDecl;
    Com<IDirect3DVertexDeclaration9> bloomDecl;
    Com<IDirect3DVertexDeclaration9> batchDecl;
    Com<IDirect3DCubeTexture9> environment;
    Com<IDirect3DSurface9> cubeDepth;
    Com<IDirect3DSurface9> savedColor;
    Com<IDirect3DSurface9> savedDepth;
    std::array<Com<IDirect3DTexture9>, 3> bloomTextures;
    bool supportsBloom{};
    Word bloomWidth{};
    Word bloomHeight{};
    bool cubeMips{};
    unsigned completedFaces{};
    bool halfVertices{};
    bool packedNormals{};
    DWORD vertexProcessing{};
    DWORD maxAnisotropy{};
    bool frame{};
    bool deviceLost{};
    std::function<void(std::string_view)> report;

    ~State() {
        meshes.clear();
        effects.clear();
        if (frame) {
            device->EndScene();
        }
        if (library) {
            FreeLibrary(library);
        }
    }

    // S_3DUpdateSceneBuffer / S_3DUpdateParticleSystems. Linux 0x081740a0, 0x08172d80 | Windows 0x004e0c40, 0x004df6f0
    Stream* stream(const std::shared_ptr<const void>& key, std::size_t capacity) {
        if (!capacity || capacity > UINT_MAX) {
            return nullptr;
        }
        auto& record = streams[key];
        if (record.capacity < capacity || !record.buffer) {
            DWORD usage = D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC;
            if (creationFlags & D3DCREATE_MIXED_VERTEXPROCESSING) {
                usage |= D3DUSAGE_SOFTWAREPROCESSING;
            }
            if (FAILED(deviceOperation([&] {
                    return device->CreateVertexBuffer(UINT(capacity), usage, 0, D3DPOOL_DEFAULT,
                                                      record.buffer.put(), nullptr);
                }))) {
                return nullptr;
            }
            record.capacity = UINT(capacity);
        }
        return &record;
    }

    bool writeStream(Stream& record, const void* vertices, std::size_t bytes, bool particle) {
        void* mapped = nullptr;
        if (FAILED(record.buffer->Lock(0, particle ? 0 : record.capacity, &mapped, D3DLOCK_DISCARD))) {
            return false;
        }
        if (bytes) {
            std::memcpy(mapped, vertices, bytes);
        }
        return SUCCEEDED(record.buffer->Unlock());
    }

    // Linux GLSL variant selection 0x081775f0 | Windows 0x004f2370, S_Create3DDevice.
    std::string profileFor(Word shaderQuality) const {
        auto profile = hardwareProfile;
        if (shaderQuality == 0) {
            profile = "1_1";
        } else if (shaderQuality == 1 && profile[0] >= '2') {
            profile = "1_4";
        }
        if (profile == "1_2" || profile == "1_3") {
            profile = "1_1";
        }
        return profile;
    }

    // D3D_GetOrLoadEffect / D3D_LoadEffect. Linux uses the GLSL table at 0x082b3700 | Windows 0x004dbb00, 0x004db810
    Effect* effect(const video::TextureLoader& loader, const RenderFrameOptions& o, std::string_view name,
                   bool alternate = false) {
        auto& record = effects.get(name);
        if (!record.device) {
            record.device = system::makeRecord<DeviceEffect, 0, 16>();
        }
        auto& slot = record.device->slots[alternate];
        if (slot.object) {
            return &slot;
        }
        auto profile = profileFor(o.shaderQuality);
        switch (o.renderFlags2 &
                (RenderFlag2::DisableShipColorVariations | RenderFlag2::DisableDynamicLights)) {
        case RenderFlag2::DisableShipColorVariations | RenderFlag2::DisableDynamicLights:
            profile += "/hue_lights_off";
            break;
        case RenderFlag2::DisableShipColorVariations:
            profile += "/hueshift_off";
            break;
        case RenderFlag2::DisableDynamicLights:
            profile += "/v_lights_off";
            break;
        }
        std::string path = "shader/" + profile + "/" + std::string(record.name.view());
        auto bytes = loader.assets().readPreferred(path, "fb");
        if (bytes && bytes->size() <= UINT_MAX) {
            auto hr = deviceOperation([&] {
                return createEffect(device, bytes->data(), UINT(bytes->size()), nullptr, nullptr, 0x20000,
                                    nullptr, slot.object.put(), nullptr);
            });
            if (hr == S_OK && slot.object) {
                record.device->name = record.name;
                slot.references = &textureReferences;
                slot.object->call(FxMethod::SetStateManager, manager.get());
                return &slot;
            }
            if (report) {
                report("Could not create Direct3D effect " + path);
            }
        }
        // ORIGINAL_BEHAVIOR: Failure in the alternate slot frees both effects. A later request
        // creates a fresh table record and reads the asset again.
        // A mesh's D3DX parameter block belongs to its originating effect. Drop these handles
        // while that effect is still alive when a sibling slot fails to load.
        for (auto& current : record.device->slots) {
            if (current.object) {
                for (auto& [key, parts] : meshes) {
                    for (auto& groups : parts) {
                        for (auto& group : groups) {
                            if (group.material.get_deleter().effect == current.object.get()) {
                                group.material.reset();
                            }
                            if (group.depthMaterial.get_deleter().effect == current.object.get()) {
                                group.depthMaterial.reset();
                            }
                        }
                    }
                }
            }
        }
        effects.free(record);
        return nullptr;
    }

    // S3D_CreateVertexDeclarations. Linux 0x0816f200 | Windows 0x004eb570
    // S3D_InitPostProcessFX. Windows 0x004e6860 | Linux 0x08176980
    bool prepareBloomTargets(int width, int height) {
        if (width < 2 || height < 2) {
            return false;
        }
        if (bloomWidth != width || bloomHeight != height) {
            for (int i = 0; i < 3; ++i) {
                if (FAILED(deviceOperation([&] {
                        return device->CreateTexture(i ? width / 2 : width, i ? height / 2 : height, 1,
                                                     D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                                     bloomTextures[i].put(), nullptr);
                    }))) {
                    return false;
                }
            }
            bloomWidth = width;
            bloomHeight = height;
        }
        if (!bloomDecl) {
            const D3DVERTEXELEMENT9 elements[]{
                {0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
                {0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
                D3DDECL_END()};
            if (FAILED(device->CreateVertexDeclaration(elements, bloomDecl.put()))) {
                return false;
            }
        }
        return true;
    }

    bool createDeclarations() {
        D3DCAPS9 caps{};
        if (SUCCEEDED(device->GetDeviceCaps(&caps))) {
            halfVertices = (caps.DeclTypes & D3DDTCAPS_FLOAT16_4) != 0;
            packedNormals = (caps.DeclTypes & D3DDTCAPS_DEC3N) != 0;
            if (caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) {
                maxAnisotropy = caps.MaxAnisotropy;
            }
        }
        D3DDEVICE_CREATION_PARAMETERS creation{};
        if (SUCCEEDED(device->GetCreationParameters(&creation))) {
            creationFlags = creation.BehaviorFlags;
        }
        if (creationFlags & D3DCREATE_SOFTWARE_VERTEXPROCESSING) {
            vertexProcessing = 0x18000;
        }
        for (int tangents : {0, 1}) {
            const auto full = meshElements(tangents, false, false);
            if (FAILED(device->CreateVertexDeclaration(full.data(), fullDeclarations[tangents].put()))) {
                return false;
            }
            const auto compact = meshElements(tangents, halfVertices, packedNormals);
            device->CreateVertexDeclaration(compact.data(), declarations[tangents].put());
        }
        const D3DVERTEXELEMENT9 p[]{element(0, D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_POSITION),
                                    element(12, D3DDECLTYPE_FLOAT2, D3DDECLUSAGE_TEXCOORD),
                                    element(20, D3DDECLTYPE_FLOAT2, D3DDECLUSAGE_TEXCOORD, 1),
                                    element(28, D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR), D3DDECL_END()};
        return SUCCEEDED(device->CreateVertexDeclaration(p, particleDecl.put()));
    }

    std::vector<GroupBuffers>& buffers(const std::shared_ptr<RenderMesh>& mesh, std::size_t part,
                                       bool managed) {
        auto [it, added] = meshes.try_emplace(mesh);
        if (added) {
            for (const auto& p : mesh->parts) {
                auto& groups = it->second.emplace_back();
                for (const auto& group : p.groups) {
                    const bool compact = bool(declarations[group.usesTangents]);
                    groups.push_back(createMeshGroup(device, createMesh, cleanMesh, group,
                                                     compact && halfVertices, compact && packedNormals,
                                                     managed, vertexProcessing));
                }
            }
        }
        return it->second[part];
    }

    IDirect3DBaseTexture9* fallback(video::TextureLoader& loader, std::size_t unit) {
        auto& t = dummy[unit];
        if (!t.object) {
            const video::BitmapRef defaults[]{loader.white,    loader.normal,      loader.white,
                                              loader.black,    loader.environment, loader.black,
                                              loader.occlusion};
            if (defaults[unit] && (unit == 4) == defaults[unit]->cube) {
                t.object = transfers.upload(device, *defaults[unit]);
            }
            if (!t.object) {
                constexpr std::array<std::uint8_t, 4> kColor[]{
                    {255, 255, 255, 255}, {128, 128, 255, 128}, {255, 255, 255, 255}, {0, 0, 0, 0},
                    {0, 0, 0, 255},       {0, 0, 0, 0},         {255, 255, 255, 255}};
                video::Bitmap bitmap;
                bitmap.width = bitmap.height = 1;
                bitmap.cube = unit == 4;
                for (int i = 0; i < (bitmap.cube ? 6 : 1); ++i) {
                    bitmap.faces[i].push_back(
                        {1, 1, video::Format::Rgba, {kColor[unit].begin(), kColor[unit].end()}});
                }
                t.object = transfers.upload(device, bitmap);
            }
        }
        return t.object.get();
    }

    void unbind(IDirect3DBaseTexture9* surface) {
        if (surface) {
            effects.visit([&](Effect& fx) { fx.unbind(surface); });
        }
    }

    void releaseTexture(Word id) {
        auto found = textures.find(id);
        if (found == textures.end()) {
            return;
        }
        unbind(found->second.object.get());
        textures.erase(found);
    }

    void applyTextureImage(Texture& texture, const RenderTexture& source) {
        const bool same = texture.fromOverride && texture.source.lock() == source.bitmap;
        if (same && texture.revision == source.revision) {
            return;
        }
        if (!same || !texture.object || !transfers.writeLevel(texture.object.get(), *source.bitmap, 0)) {
            unbind(texture.object.get());
            texture.object = transfers.upload(device, *source.bitmap);
        }
        texture.defaultPool = source.bitmap->usesDefaultPool();
        texture.cube = source.bitmap->cube;
        texture.revision = source.revision;
        texture.source = source.bitmap;
        texture.fromOverride = true;
    }

    IDirect3DBaseTexture9* texture(video::TextureLoader& loader, const TextureOverride& custom,
                                   const SceneView& view, Word id, std::size_t unit, bool substitute = true) {
        auto missing = [&] { return substitute ? fallback(loader, unit) : nullptr; };
        if (unit == 4 && environment && completedFaces == 6 && view.environmentFace < 0 &&
            view.environmentReady && static_cast<unsigned>(id) < view.definitions.textures.size() &&
            view.definitions.textures[id].name.find("envmap_test") != std::string::npos) {
            return environment.get();
        }
        if (id <= 0) {
            return missing();
        }
        auto over = custom ? custom(id) : RenderTexture{};
        if (over.resolved && !over.bitmap) {
            releaseTexture(id);
            return missing();
        }
        auto& t = textures[id];
        if (over.bitmap) {
            applyTextureImage(t, over);
        } else if (static_cast<unsigned>(id) < view.definitions.textures.size()) {
            const auto& def = view.definitions.textures[id];
            if (!t.lookedUp || t.fromOverride || t.scale != view.options.interfaceScale ||
                t.renderFlags != view.options.renderFlags || t.name != def.name || t.flags != def.flags) {
                auto original = loadMaterialTexture(loader, view.definitions, id, view.options.interfaceScale,
                                                    view.options.renderFlags);
                unbind(t.object.get());
                t.object = original ? transfers.upload(device, *original) : Com<IDirect3DBaseTexture9>{};
                t.defaultPool = original && original->usesDefaultPool();
                t.cube = original && original->cube;
                t.name = def.name;
                t.flags = def.flags;
                t.scale = view.options.interfaceScale;
                t.renderFlags = view.options.renderFlags;
                t.source.reset();
                t.fromOverride = false;
                t.lookedUp = true;
            }
        } else {
            return missing();
        }
        return t.object && (unit == 4) == t.cube ? t.object.get() : missing();
    }

    Word boundTextureId(Word id, IDirect3DBaseTexture9* surface) const {
        auto it = textures.find(id);
        return surface && it != textures.end() && it->second.object.get() == surface ? id : -1;
    }
};

D3DRenderer::D3DRenderer(video::TextureLoader& loader) : textures_(loader) {}

D3DRenderer::~D3DRenderer() = default;

void D3DRenderer::release() {
    state_.reset();
}

// S_Create3DDevice. Linux 0x08199890 | Windows 0x004f2370
bool D3DRenderer::initialize(void* device) {
    release();
    if (!device) {
        return false;
    }
    auto state = std::make_unique<State>();
    state->device = static_cast<IDirect3DDevice9*>(device);
    state->library = LoadLibraryW(L"d3dx9_37.dll");
    if (!state->library) {
        if (report) {
            report("Could not load d3dx9_37.dll");
        }
        return false;
    }
    state->createEffect = reinterpret_cast<CreateEffect>(GetProcAddress(state->library, "D3DXCreateEffect"));
    using Inverse = FloatMatrix*(WINAPI*)(FloatMatrix*, float*, const FloatMatrix*);
    if (auto inverse = reinterpret_cast<Inverse>(GetProcAddress(state->library, "D3DXMatrixInverse"))) {
        state->inverse = [inverse](const FloatMatrix& m, FloatMatrix& out) {
            return inverse(&out, nullptr, &m) != nullptr;
        };
    }
    state->createMesh = reinterpret_cast<CreateMesh>(GetProcAddress(state->library, "D3DXCreateMesh"));
    state->cleanMesh = reinterpret_cast<CleanMesh>(GetProcAddress(state->library, "D3DXCleanMesh"));
    auto getProfile =
        reinterpret_cast<ShaderProfile>(GetProcAddress(state->library, "D3DXGetPixelShaderProfile"));
    const char* profile = getProfile ? getProfile(state->device) : nullptr;
    if (!state->transfers.initialize(state->library) || !state->createEffect || !state->createMesh ||
        !state->cleanMesh || !profile || std::string_view(profile).substr(0, 3) != "ps_") {
        return false;
    }
    state->manager.reset(createEffectStateManager(*state->device));
    if (!state->manager) {
        return false;
    }
    state->hardwareProfile = profile + 3;
    if (state->hardwareProfile.empty() || !state->createDeclarations()) {
        return false;
    }
    state->textureReferences = changeTextureReference;
    state->report = report;
    state_ = std::move(state);
    // S3D_CreateRendererResources. Windows 0x004da260 | Linux 0x0816d1f0
    S3D_ResetAlphaAndCullState();
    D3DCAPS9 caps{};
    lightSlots_ =
        SUCCEEDED(state_->device->GetDeviceCaps(&caps)) ? std::min<DWORD>(8, caps.MaxActiveLights) : 0;
    // ORIGINAL_BUG: Windows disables the ninth slot as well.
    for (DWORD i = 0; i <= 8; ++i) {
        state_->device->LightEnable(i, FALSE);
    }
    return true;
}

// S_Create3DDevice. Windows 0x004f2370 | Linux 0x08199890
void D3DRenderer::applyDeviceSettings(system::SystemState& settings) {
    if (!state_) {
        return;
    }
    video::selectTextureDepths(*state_->device, textures_, settings);
    const auto& hardware = state_->hardwareProfile;
    if (settings.shaderQuality == 0) {
        if (hardware == "1_1" || hardware == "1_3") {
            settings.modelLodScale = 1.4f;
        } else if (hardware == "1_4" || hardware == "2_0") {
            settings.modelLodScale = 1.3f;
        } else if (hardware == "2_a" || hardware == "2_b" || hardware == "3_0") {
            settings.modelLodScale = 1.2f;
        }
    } else {
        settings.modelLodScale = settings.shaderQuality == 1 ? 1.15f : 1.f;
    }
    auto profile = state_->profileFor(settings.shaderQuality);
    const bool high = profile.front() >= '2';
    state_->supportsBloom = profile == "2_0" || profile == "2_a" || profile == "2_b" || profile == "3_0";
    if (!high) {
        settings.renderFlags2 &= ~RenderFlag2::GlowFilter;
    }
    if (high) {
        settings.renderFlags2 &= ~RenderFlag2::LowQualityBumpMaps;
    } else {
        settings.renderFlags2 |= RenderFlag2::LowQualityBumpMaps;
    }
    if (high || profile == "1_4") {
        settings.renderFlags2 &= ~RenderFlag2::DisableEnvironmentMapping;
    } else {
        settings.renderFlags2 |= RenderFlag2::DisableEnvironmentMapping;
    }
    textures_.shaderNormals = high;
    settings.shaderProfile = profile;
    settings.shaderProfile[1] = '.';
    unsigned samples = 2;
    if (settings.anisotropic >= 1 && settings.anisotropic <= 3) {
        samples <<= settings.anisotropic;
    }
    settings.anisotropicName = state_->maxAnisotropy &&
                                       (settings.renderFlags2 & RenderFlag2::AnisotropicFiltering) &&
                                       settings.anisotropic >= 0
                                   ? std::to_string(samples) + "x"
                                   : "NONE";
}

// S3D_CreateRendererResources. Windows 0x004da260 | Linux 0x0816d1f0
bool D3DRenderer::prepareShaderResources(const RenderFrameOptions& options) {
    if (!state_) {
        return false;
    }
    if (state_->supportsBloom && state_->effect(textures_, options, "bloom")) {
        state_->prepareBloomTargets(options.width, options.height);
    }
    return true;
}

// S_3DOnLostDevice and B3DB_NotifyEffectsLostDevice. Linux 0x0817a8f0, 0x08083390 | Windows 0x004e8740, 0x004a3120
void D3DRenderer::onLostDevice(SceneGraph& graph) {
    if (!state_ || state_->deviceLost) {
        return;
    }
    auto& state = *state_;
    if (state.frame) {
        state.device->EndScene();
        state.frame = false;
    }
    state.deviceLost = true;
    state.manager->setStreamSource(0, nullptr, 0, 0);
    state.manager->setIndices(nullptr);
    state.meshes.clear();
    state.streams.clear();
    for (auto* scene : graph.jobs.scenes) {
        scene->buffers.reset();
        scene->particles.reset();
    }
    state.effects.visit([](Effect& fx) {
        fx.clearBindings();
        fx.object->call(FxMethod::LostDevice);
    });
    state.manager->clearStateCache();
    std::erase_if(state.textures, [](const auto& entry) { return entry.second.defaultPool; });
    textures_.releaseDefaultPoolImages();
    state.savedColor.reset();
    state.savedDepth.reset();
    state.environment.reset();
    state.cubeDepth.reset();
    for (auto& target : state.bloomTextures) {
        target.reset();
    }
    state.completedFaces = 0;
    state.bloomHeight = 0;
    state.bloomWidth = 0;
}

// S_Reset3DDevice, S3D_ResetAlphaAndCullState, B3DB_NotifyEffectsResetDevice.
// Linux 0x0817c930, 0x0816cfc0, 0x08083420 | Windows 0x004f3ca0, 0x004da170, 0x004a3240
void D3DRenderer::onResetDevice(SceneGraph& graph) {
    if (!state_ || !state_->deviceLost) {
        return;
    }
    auto& state = *state_;
    clearTextureBindings(true);
    state.effects.visit([](Effect& fx) { fx.object->call(FxMethod::ResetDevice); });
    if (state.supportsBloom) {
        Com<IDirect3DSurface9> backBuffer;
        D3DSURFACE_DESC desc{};
        if (SUCCEEDED(state.device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, backBuffer.put())) &&
            SUCCEEDED(backBuffer->GetDesc(&desc))) {
            state.prepareBloomTargets(desc.Width, desc.Height);
        }
    }
    graph.flags &= ~SceneGraphFlag::EnvironmentMapReady;
    state.deviceLost = false;
}

// TC_MemoryFlush / S3D_ResetAlphaAndCullState. Linux 0x080ce6a0, 0x0816cfc0 | Windows 0x005136b0, 0x004da170
void D3DRenderer::clearTextureBindings(bool resetRenderState) {
    if (!state_) {
        return;
    }
    state_->effects.visit([](Effect& fx) { fx.clearBindings(); });
    if (resetRenderState) {
        S3D_ResetAlphaAndCullState();
    }
}

// Windows 0x004da170 | Linux 0x0816cfc0
void D3DRenderer::S3D_ResetAlphaAndCullState() {
    if (!state_) {
        return;
    }
    auto* d = state_->manager.get();
    d->clearStateCache();
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    d->SetRenderState(D3DRS_ALPHAREF, 90);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_COLORVERTEX, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 7);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
}

void D3DRenderer::releaseTexture(Word id) {
    if (state_) {
        state_->releaseTexture(id);
    }
}

// DirectShow_CopyMovieFrameToSurface. Windows 0x004ff280 | Linux 0x081839d0 submits GL level zero.
void D3DRenderer::uploadMovieFrame(Word id, const RenderTexture& frame) {
    if (!state_ || !frame.bitmap || frame.bitmap->cube) {
        return;
    }
    if (frame.bitmap->deviceSurface && !frame.bitmap->faces[0].empty()) {
        state_->transfers.copySurface(frame.bitmap->deviceSurface.get(), frame.bitmap->faces[0][0]);
    }
    auto& texture = state_->textures[id];
    auto* original = frame.bitmap->deviceTexture.get();
    const bool attached =
        texture.fromOverride && texture.source.lock() == frame.bitmap && texture.object.get() == original;
    if (original && !attached) {
        state_->transfers.writeLevel(original, *frame.bitmap, 0);
    }
    state_->applyTextureImage(texture, frame);
}

void D3DRenderer::beginFrame() {
    if (!state_ || state_->deviceLost) {
        return;
    }
    ++state_->frameNumber;
    std::erase_if(state_->streams, [](const auto& pair) { return pair.first.expired(); });
    std::erase_if(state_->meshes, [](const auto& pair) { return pair.first.expired(); });
    for (auto it = state_->textures.begin(); it != state_->textures.end();) {
        if (it->second.fromOverride && it->second.source.expired()) {
            state_->unbind(it->second.object.get());
            it = state_->textures.erase(it);
        } else {
            ++it;
        }
    }
    state_->frame = SUCCEEDED(state_->device->BeginScene());
}

// S3D_CreateCubeMapTextures, D3D_BeginCubeMapRender. Linux 0x08176560, 0x0817a6a0 | Windows 0x004e6620, 0x004e85d0
bool D3DRenderer::beginEnvironment() {
    if (!state_ || !state_->frame) {
        return false;
    }
    auto& state = *state_;
    auto* d = state.device;
    if (!state.environment) {
        state.cubeMips = SUCCEEDED(
            d->CreateCubeTexture(256, 0, D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP, D3DFMT_X8R8G8B8,
                                 D3DPOOL_DEFAULT, state.environment.put(), nullptr));
        if (!state.cubeMips &&
            FAILED(d->CreateCubeTexture(256, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT,
                                        state.environment.put(), nullptr))) {
            return false;
        }
        if (state.cubeMips) {
            state.environment->SetAutoGenFilterType(D3DTEXF_LINEAR);
        }
    }
    if (FAILED(d->GetRenderTarget(0, state.savedColor.put()))) {
        return false;
    }
    d->GetDepthStencilSurface(state.savedDepth.put());
    if (state.savedDepth && !state.cubeDepth) {
        D3DSURFACE_DESC depth{};
        state.savedDepth->GetDesc(&depth);
        if (FAILED(d->CreateDepthStencilSurface(256, 256, depth.Format, D3DMULTISAMPLE_NONE, 0, TRUE,
                                                state.cubeDepth.put(), nullptr))) {
            state.savedDepth.reset();
            state.savedColor.reset();
            return false;
        }
    }
    d->SetDepthStencilSurface(nullptr);
    state.completedFaces = 0;
    return true;
}

// Linux 0x0817a6e0 | Windows in SC3D_DrawToEnvMap 0x00497ce0
bool D3DRenderer::selectEnvironmentFace(unsigned face) {
    auto& state = *state_;
    auto* d = state.device;
    Com<IDirect3DSurface9> surface;
    if (FAILED(state.environment->GetCubeMapSurface(D3DCUBEMAP_FACES(face), 0, surface.put())) ||
        FAILED(d->SetRenderTarget(0, surface.get()))) {
        return false;
    }
    d->SetDepthStencilSurface(state.cubeDepth.get());
    D3DVIEWPORT9 vp{0, 0, 256, 256, 0, 1};
    d->SetViewport(&vp);
    RECT rect{0, 0, 256, 256};
    d->SetScissorRect(&rect);
    d->Clear(0, nullptr, D3DCLEAR_TARGET | (state.cubeDepth ? D3DCLEAR_ZBUFFER : 0), 0, 1, 0);
    ++state.completedFaces;
    return true;
}

// Linux 0x0817a860 | Windows 0x004e8640
void D3DRenderer::finishEnvironment() {
    auto& state = *state_;
    auto* d = state.device;
    d->SetDepthStencilSurface(nullptr);
    d->SetRenderTarget(0, state.savedColor.get());
    d->SetDepthStencilSurface(state.savedDepth.get());
    state.savedColor.reset();
    state.savedDepth.reset();
    if (state.cubeMips && state.completedFaces == 6) {
        state.environment->GenerateMipSubLevels();
    }
}

// S3D_InitPostProcessFX, S3D_CompositeRenderTargets. Linux 0x08176980, 0x081770d0 | Windows 0x004e6860, 0x004e6cb0
void D3DRenderer::composite(const RenderFrameOptions& options) {
    if (!state_ || !state_->frame || options.width < 2 || options.height < 2) {
        return;
    }
    auto& state = *state_;
    auto* d = state.device;
    auto* fx = state.effect(textures_, options, "bloom");
    if (!fx || !fx->select("DEFAULT")) {
        return;
    }
    if (!state.prepareBloomTargets(options.width, options.height)) {
        return;
    }
    constexpr const char* kName[]{"t_SceneMap", "t_GlowMap1", "t_GlowMap2"};
    std::array<Com<IDirect3DSurface9>, 3> surfaces;
    Com<IDirect3DSurface9> color;
    Com<IDirect3DSurface9> depth;
    if (FAILED(d->GetRenderTarget(0, color.put()))) {
        return;
    }
    d->GetDepthStencilSurface(depth.put());
    for (int i = 0; i < 3; ++i) {
        if (FAILED(state.bloomTextures[i]->GetSurfaceLevel(0, surfaces[i].put()))) {
            return;
        }
        d->ColorFill(surfaces[i].get(), nullptr, 0);
    }
    if (FAILED(d->StretchRect(color.get(), nullptr, surfaces[0].get(), nullptr, D3DTEXF_LINEAR))) {
        return;
    }
    d->SetDepthStencilSurface(nullptr);
    for (int i = 0; i < 3; ++i) {
        fx->texture(kName[i], state.bloomTextures[i].get());
    }
    fx->vector("ViewPortSize", {float(options.width), float(options.height), 0, 0});
    state.manager->setVertexDeclaration(state.bloomDecl.get());
    const Handle technique = fx->object->call<Handle>(FxMethod::CurrentTechnique);
    // ORIGINAL_BEHAVIOR: The four homogeneous quad positions use w=10 and z=10.
    constexpr float kQuad[][6]{
        {-10, 10, 10, 10, 0, 0}, {10, 10, 10, 10, 1, 0}, {-10, -10, 10, 10, 0, 1}, {10, -10, 10, 10, 1, 1}};
    UINT count = 0;
    if (SUCCEEDED(fx->object->call(FxMethod::Begin, &count, DWORD(1)))) {
        for (UINT index = 0; index < count; ++index) {
            if (FAILED(fx->object->call(FxMethod::BeginPass, index))) {
                continue;
            }
            Handle pass = fx->object->call<Handle>(FxMethod::Pass, technique, index);
            Handle annotation =
                pass ? fx->object->call<Handle>(FxMethod::AnnotationByName, pass, "RenderColorTarget0")
                     : nullptr;
            const char* targetName = nullptr;
            IDirect3DSurface9* target = color.get();
            if (annotation && SUCCEEDED(fx->object->call(FxMethod::GetString, annotation, &targetName)) &&
                targetName) {
                for (int i = 0; i < 3; ++i) {
                    if (std::string_view(targetName) == kName[i]) {
                        target = surfaces[i].get();
                    }
                }
            }
            if (SUCCEEDED(d->SetRenderTarget(0, target))) {
                D3DSURFACE_DESC desc{};
                target->GetDesc(&desc);
                D3DVIEWPORT9 vp{0, 0, desc.Width, desc.Height, 0, 1};
                d->SetViewport(&vp);
                d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, kQuad, sizeof(kQuad[0]));
                state.manager->setStreamSource(0, nullptr, 0, 0);
            }
            fx->object->call(FxMethod::EndPass);
        }
        fx->object->call(FxMethod::End);
    }
    for (auto n : kName) {
        fx->texture(n, nullptr);
    }
    d->SetRenderTarget(0, color.get());
    d->SetDepthStencilSurface(depth.get());
}

// S3D_SetViewportAndScissor, S3D_ClearBuffersWithColor. Linux 0x0816efe0, 0x0816ee70 | Windows 0x004dbd60, 0x004dbca0
void D3DRenderer::beginView(const SceneView& view) {
    if (!state_ || !state_->frame) {
        return;
    }
    auto* device = state_->device;
    D3DVIEWPORT9 viewport{DWORD(view.x), DWORD(view.y), DWORD(view.width), DWORD(view.height), 0, 1};
    device->SetViewport(&viewport);
    RECT rect{view.x, view.y, view.x + view.width, view.y + view.height};
    device->SetScissorRect(&rect);
    clearCameraBuffers(view.camera, view.options.renderFlags);
}

// S3D_ClearBuffersWithColor. Linux 0x0816ee70 | Windows 0x004dbca0
void D3DRenderer::clearCameraBuffers(const SceneInstance& camera, std::uint32_t renderFlags) {
    const DWORD mask = cameraClearMask(camera, renderFlags);
    if (!state_ || !mask) {
        return;
    }
    static_assert(unsigned(D3DCLEAR_TARGET) == ClearColor && unsigned(D3DCLEAR_ZBUFFER) == ClearDepth &&
                  unsigned(D3DCLEAR_STENCIL) == ClearStencil);
    const auto color = camera.backgroundColor;
    state_->device->Clear(0, nullptr, mask, D3DCOLOR_ARGB(0, color.x, color.y, color.z), 1, 0);
}

namespace {
// D3D_ApplyMaterialEffectParameter, D3D_SetNamedEffectMatrix and S3D_RenderMaterialPasses.
// Linux 0x08174d90 | Windows 0x004d9c80, 0x004d9ad0, 0x004e1470
void materialConstants(Effect& fx, const ShaderMaterial& shader, const MaterialPass& pass,
                       const RenderDefinitions& defs) {
    auto textureFlag = [&](unsigned unit, Word mask, bool set) {
        Word id = pass.texture[unit];
        if (id > 0 && unsigned(id) < defs.textures.size()) {
            auto flags = defs.textures[id].flags;
            defs.setTextureFlags(id, set ? flags | mask : flags & ~mask);
        }
    };
    for (const auto& p : shader.parameters) {

        const auto id = p.nameId;
        if (p.name.starts_with("I_") || id == ShaderParamId::AmbientLightIntensity ||
            id == ShaderParamId::LightDirection0 || id == ShaderParamId::LightColor0) {
            continue;
        }
        if (p.type == ShaderParamType::Integer &&
            (isMaterialTexture(id) ||
             (id >= ShaderParamId::DiffuseMapChannel && id <= ShaderParamId::DiffuseFilter) ||
             id == ShaderParamId::Technique || id == ShaderParamId::RenderMaterial ||
             (id >= ShaderParamId::Light && id <= ShaderParamId::Specular))) {
            continue;
        }
        if (p.type == ShaderParamType::String &&
            (id == ShaderParamId::AlphaTexture || id == ShaderParamId::EffectFile ||
             id == ShaderParamId::EffectFileN)) {
            continue;
        }
        if (p.type == ShaderParamType::Boolean) {
            if (id >= ShaderParamId::DiffuseCompression && id <= ShaderParamId::LightCompression) {
                textureFlag(static_cast<unsigned>(id) -
                                static_cast<unsigned>(ShaderParamId::DiffuseCompression),
                            0x8000, !p.integer);
                continue;
            }
            if (id == ShaderParamId::AutoFree) {
                for (unsigned unit = 0; unit < 5; ++unit) {
                    textureFlag(unit, MPF_AUTOFREE, p.integer);
                }
                continue;
            }
            if (id == ShaderParamId::Tex2 || id == ShaderParamId::ColorMatrix ||
                id == ShaderParamId::RenderEnabled || id == ShaderParamId::NoFiltering) {
                continue;
            }
        }
        auto h = fx.parameter(p.name.c_str());
        if (!h) {
            continue;
        }
        switch (p.type) {
        case ShaderParamType::Integer: {
            int n = p.nameId == ShaderParamId::CullMode ? (p.integer == 1 ? D3DCULL_NONE : D3DCULL_CCW)
                                                        : p.integer;
            fx.object->call(FxMethod::SetInt, h, n);
            break;
        }
        case ShaderParamType::Boolean:
            fx.object->call(FxMethod::SetBool, h, BOOL(p.integer != 0));
            break;
        case ShaderParamType::Real:
            fx.object->call(FxMethod::SetFloat, h, p.values[0]);
            break;
        case ShaderParamType::Float2:
        case ShaderParamType::Float3:
        case ShaderParamType::Float4: {
            Point vector{};
            std::copy_n(p.values.begin(), int(p.type) - 1, vector.begin());
            fx.object->call(FxMethod::SetVector, h, vector.data());
            break;
        }
        case ShaderParamType::Matrix3:
        case ShaderParamType::Matrix4: {
            // ORIGINAL_BUG: The matrix constructor truncates the file floats to integers.
            // D3D_SetNamedEffectMatrix subsequently interprets each as a 16.16 value.
            FloatMatrix matrix{};
            int side = p.type == ShaderParamType::Matrix3 ? 3 : 4;
            for (int i = 0; i < side; ++i) {
                for (int j = 0; j < side; ++j) {
                    matrix.row[i][j] = p.matrix[4 * i + j] / 65536.f;
                }
            }
            fx.object->call(FxMethod::SetMatrix, h, matrix.data());
            break;
        }
        case ShaderParamType::String:
            fx.object->call(FxMethod::SetString, h, p.text.c_str());
            break;
        }
    }
    if (auto* alpha = shader.parameter(ShaderParamId::AlphaTestEnable);
        alpha && alpha->type == ShaderParamType::Integer && alpha->integer == 1) {
        fx.boolean("g_AlphaBlendEnable", false);
        fx.boolean("g_ZWriteEnable", true);
    }
    if (auto* matrix = shader.parameter(ShaderParamId::ColorMatrix);
        matrix && matrix->type == ShaderParamType::Boolean && !matrix->integer) {
        fx.scalar("g_Brightness", 1);
        fx.scalar("g_Contrast", 1);
        fx.scalar("g_Saturation", 1);
        fx.scalar("g_Hue", 0);
    }
}

// S3D_RenderMaterialPasses. Linux 0x0817ca80 | Windows 0x004e1470
void classicConstants(Effect& fx, const MaterialPass& pass, const DrawPart& draw) {
    const auto* local = pass.original;
    const auto* global = pass.catalogMaterial;
    if (!local && !global) {
        return;
    }
    auto sum = [](const auto& color) { return color[0] + color[1] + color[2]; };
    const auto emissive = local ? local->selfIllumination : global->selfIllumination;
    float diffuseStrength = local ? local->textureValue * .01f : sum(global->diffuse) / 765.f;
    Point emission{};
    if (emissive) {
        for (int i = 0; i < 3; ++i) {
            emission[i] = emissive * (local ? local->diffuse[i] : global->diffuse[i]) / 25500.f;
        }
        emission[3] = 1;
        diffuseStrength = 0;
    } else if (global) {
        for (int i = 0; i < 3; ++i) {
            emission[i] = global->emissive[i] / 255.f;
        }
        emission[3] = 1;
    }
    const auto shininess = local ? local->shininess : global->shininess;
    fx.scalar("g_MatDiffuseStrength", diffuseStrength);
    fx.vector("g_MatEmissiveColor", emission);
    fx.scalar("g_MatSpecularStrength", local ? local->shineStrength * .01f : sum(global->specular) / 255.f);
    fx.scalar("g_MatSpecularPower", shininess ? float(1 + shininess)
                                    : local   ? 1 + sum(local->specular) * .13020833f
                                              : 30.f);
    fx.scalar("g_MatReflectionStrength",
              pass.texture[4] > 0 ? (local ? local->environmentStrength : global->environmentStrength) * .04f
                                  : 0);
    fx.integer("g_Wrap", (draw.mesh.parts[draw.part].flags & MeshPart::WrapTexture) ? 3 : 0);
    auto flags = pass.classicFlags;
    fx.integer("g_CullMode", (flags & MPF_2SIDED) ? D3DCULL_NONE : D3DCULL_CCW);
    fx.integer("g_BlendOp", D3DBLENDOP_ADD);
    fx.boolean("g_ZEnable", true);
    fx.scalar("g_AlphaValue", 1);
    bool test = (flags & (MPF_ALPHATEST | MPF_DESTINATIONBLEND)) == MPF_ALPHATEST;
    bool blend = (flags & kMaterialBlendMask) != 0;
    int source = D3DBLEND_ONE;
    int destination = D3DBLEND_ZERO;
    if (flags & MPF_MULTIPLY) {
        source = D3DBLEND_DESTCOLOR;
        destination = D3DBLEND_ZERO;
    } else if (flags & MPF_MULTIPLY2X) {
        source = D3DBLEND_DESTCOLOR;
        destination = D3DBLEND_SRCCOLOR;
    } else if (flags & MPF_SRCCOLOR) {
        source = D3DBLEND_SRCCOLOR;
        destination = D3DBLEND_INVSRCCOLOR;
    } else if (flags & MPF_ALPHABLEND) {
        source = D3DBLEND_SRCALPHA;
        destination = D3DBLEND_INVSRCALPHA;
    } else if ((flags & (MPF_ALPHATEST | MPF_DESTINATIONBLEND)) == (MPF_ALPHATEST | MPF_DESTINATIONBLEND)) {
        source = D3DBLEND_SRCALPHA;
        destination = D3DBLEND_INVSRCALPHA;
        blend = false;
    } else if (flags & MPF_DESTINATIONBLEND) {
        source = D3DBLEND_ONE;
        destination = D3DBLEND_ONE;
    }
    if (test) {
        source = D3DBLEND_ONE;
        destination = D3DBLEND_ZERO;
        blend = false;
    }
    fx.boolean("g_ALPHATESTENABLE", test);
    fx.boolean("g_ZWriteEnable", test || !(flags & kMaterialBlendMask));
    fx.boolean("g_AlphaBlendEnable", blend);
    fx.integer("g_SrcBlend", source);
    fx.integer("g_DestBlend", destination);
}

// S3D_RenderMaterialPasses. Linux 0x0817ca80 | Windows 0x004e1470
void fillLighting(Effect& fx, const SceneInstance& node, const DrawLighting& lights) {
    std::array<const SceneInstance*, 2> bound{};
    for (int i = 0; i < 2; ++i) {
        const char* direction = i ? "LightDir_Dir1" : "LightDir_Dir0";
        if (lights.primary[i] && fx.parameter(direction)) {
            bound[i] = lights.primary[i];
            fx.vector(direction, lights.sources[i].position);
        }
        fx.vector(i ? "LightDir_Color1" : "LightDir_Color0", lights.sources[i].diffuse);
    }
    const auto list = fx.parameter("g_LightPoint");
    unsigned count = 0;
    for (std::size_t index = 0; index < lights.selected.count; ++index) {
        auto* source = lights.selected.slots[index].node;
        // ORIGINAL_BEHAVIOR: A major light still gets a point-light slot if the effect omits its direction.
        if (!source->deviceLight || source == bound[0] || source == bound[1]) {
            continue;
        }
        const bool directional = (source->flags & InstanceFlag::DirectionalLight) != 0;
        if (!directional && sub(sub(distance(node.worldPosition, source->worldPosition), source->lightRange),
                                node.size) > 0) {
            continue;
        }
        auto& light = *source->deviceLight;
        light.assignedSlot = int(index);
        auto item = list ? fx.object->call<Handle>(FxMethod::ParameterElement, list, count) : nullptr;
        ++count;
        if (!item) {
            continue;
        }
        auto set = [&](const char* member, const Point& v) {
            if (auto h = fx.object->call<Handle>(FxMethod::ParameterByName, item, member)) {
                fx.object->call(FxMethod::SetVector, h, v.data());
            }
        };
        auto& p = light.position;
        auto& c = light.diffuse;
        auto& a = light.attenuation;
        set("pos", {p[0], p[1], p[2], 0});
        set("color", {c[0], c[1], c[2], 0});
        set("atten", directional ? Point{1, 0, 0, 0} : Point{a[0], a[1], a[2], 0});
    }
    fx.integer("g_nNumLightPoint", int(count));
}
}

// S3D_RenderMaterialPasses / S3D_DrawInstanceMeshPart. Linux 0x0817ca80, 0x081775f0 | Windows 0x004e1470, 0x004e7430
void D3DRenderer::draw(const SceneView& view, const DrawPart& draw) {
    if (!state_ || !state_->frame || !draw.mesh.rendering || draw.part >= draw.mesh.rendering->parts.size()) {
        return;
    }
    auto& state = *state_;
    auto* device = state.device;
    auto& mesh = draw.mesh.rendering;
    const auto& groups = mesh->parts[draw.part].groups;
    auto& buffers = state.buffers(mesh, draw.part, view.options.renderFlags2 & RenderFlag2::ManagedBuffers);
    if ((draw.node.flags & (InstanceFlag::Visible | InstanceFlag::Invisible |
                            InstanceFlag::StarfieldStreak)) != InstanceFlag::Visible) {
        return;
    }
    const auto matrices = prepareMeshTransform(view, draw, state.inverse);
    const auto lights = selectLights(draw, view);
    const auto profile = state.profileFor(view.options.shaderQuality);
    const bool needsLookups = profile == "1_4" || profile == "2_0" || profile == "2_a";
    LookupTextures* lookup = nullptr;
    if (needsLookups) {
        auto [it, added] = state.lookups.try_emplace(profile);
        if (added) {
            it->second.load(state.library, device, textures_.assets(), profile);
        }
        lookup = &it->second;
    }
    for (std::size_t i = 0; i < groups.size(); ++i) {
        auto& gpu = buffers[i];
        const auto& group = groups[i];
        if (!gpu.vertices || !gpu.indices) {
            continue;
        }
        const bool bloom = view.options.shaderQuality > 1 && state.hardwareProfile[0] >= '2' &&
                           (view.options.renderFlags2 & RenderFlag2::GlowFilter);
        auto pass = materialPass(draw, group, view, lights, bloom);
        if (pass.result == MaterialResult::EndPart) {
            return;
        }
        if (pass.result == MaterialResult::SkipGroup) {
            continue;
        }
        auto* m = pass.original;
        auto* shader = m && m->shader ? &*m->shader : nullptr;
        std::string name = shader ? shader->effect : view.lensflare ? "effects" : "standard_lighting";
        if (!_stricmp(name.c_str(), "max_standard_lighting")) {
            name = "standard_lighting";
        }
        bool depthOnly = draw.fogPass || (draw.node.flags2 & InstanceFlag2::FogPass);
        if (depthOnly) {
            name = "z_only";
        }
        Effect* fx = nullptr;
        if (!depthOnly && shader) {
            auto* cull = shader->parameter(ShaderParamId::CullMode);
            if (cull && cull->integer == 1) {
                fx = state.effect(textures_, view.options, name + "2s");
            }
        }
        if (!fx) {
            fx = state.effect(textures_, view.options, name,
                              !depthOnly && !shader && (pass.classicFlags & MPF_2SIDED));
        }
        if (!fx) {
            continue;
        }
        const char* technique = "DEFAULT";
        if (depthOnly) {
            bool alpha = (m ? m->flags : pass.classicFlags) & MPF_ALPHATEST;
            if (auto* param = shader ? shader->parameter(ShaderParamId::AlphaTestEnable) : nullptr;
                param && param->type == ShaderParamType::Integer) {
                alpha = param->integer != 0;
            }
            technique = alpha ? "Z_Only_Alpha" : "Z_Only_Fast";
        } else if (!(draw.node.flags2 & InstanceFlag2::DisableBumpMapping)) {
            if (shader && pass.texture[1] > 0) {
                technique = "BUMPMAP";
            } else if (!shader && (pass.texture[1] || pass.texture[3] || pass.texture[4])) {
                technique = "BUMPMAP_LOW";
            }
        }
        if (!fx->select(technique)) {
            continue;
        }
        auto& block = depthOnly ? gpu.depthMaterial : gpu.material;
        if (block && block.get_deleter().effect != fx->object.get()) {
            block.reset();
        }
        if (!block) {
            const bool recording =
                SUCCEEDED(deviceOperation([&] { return fx->object->call(FxMethod::BeginBlock); }));
            fx->recordingTechnique = fx->object->call<Handle>(FxMethod::CurrentTechnique);
            if (depthOnly) {
                if (shader) {
                    if (auto* cull = shader->parameter(ShaderParamId::CullMode);
                        cull && cull->type == ShaderParamType::Integer) {
                        fx->integer("g_CullMode", cull->integer == 1 ? D3DCULL_NONE : D3DCULL_CCW);
                    }
                    if (auto* wrap = shader->parameter(ShaderParamId::Wrap);
                        wrap && wrap->type == ShaderParamType::Integer) {
                        fx->integer("g_Wrap", wrap->integer);
                    }
                } else {
                    fx->integer("g_Wrap", (draw.mesh.parts[draw.part].flags & MeshPart::WrapTexture) ? 3 : 0);
                    fx->integer("g_CullMode", (pass.classicFlags & MPF_2SIDED) ? D3DCULL_NONE : D3DCULL_CCW);
                }
            } else {
                fx->scalar("g_Brightness", 1);
                fx->scalar("g_Contrast", 1);
                fx->scalar("g_Saturation", 1);
                fx->scalar("g_Hue", 0);
                if (shader) {
                    materialConstants(*fx, *shader, pass, view.definitions);
                } else {
                    classicConstants(*fx, pass, draw);
                }
                if (!shader || shader->parameter(ShaderParamId::DiffuseMinFilter)) {
                    if (!shader && (pass.classicFlags & MPF_NOFILTERING)) {
                        fx->integer("t_MinFilterTypeDiffuse", D3DTEXF_POINT);
                    } else if (state.maxAnisotropy &&
                               (view.options.renderFlags2 & RenderFlag2::AnisotropicFiltering) &&
                               view.options.anisotropic >= 0) {
                        const auto mode = view.options.anisotropic;
                        const DWORD level = mode == 1 ? 4 : mode == 2 ? 8 : mode == 3 ? 16 : 2;
                        fx->integer("t_MinFilterTypeDiffuse", D3DTEXF_ANISOTROPIC);
                        fx->integer("t_SamplerMaxAnisotropy", int(std::min(level, state.maxAnisotropy)));
                    } else {
                        fx->integer("t_MinFilterTypeDiffuse", D3DTEXF_LINEAR);
                    }
                }
                if (!shader || shader->parameter(ShaderParamId::DiffuseFilter)) {
                    fx->integer("t_FilterTypeDiffuse", (!shader && (pass.classicFlags & MPF_NOFILTERING))
                                                           ? D3DTEXF_POINT
                                                           : D3DTEXF_LINEAR);
                }
            }
            fx->recordingTechnique = nullptr;
            if (recording) {
                block = ParameterBlock(fx->object->call<Handle>(FxMethod::EndBlock),
                                       DeleteParameterBlock{fx->object.get()});
            }
        }
        auto& compact = state.declarations[group.usesTangents];
        auto* declaration =
            gpu.compact && compact ? compact.get() : state.fullDeclarations[group.usesTangents].get();
        if (FAILED(state.manager->setVertexDeclaration(declaration)) ||
            FAILED(state.manager->setStreamSource(0, gpu.vertices.get(), 0, gpu.stride)) ||
            FAILED(state.manager->setIndices(gpu.indices.get()))) {
            continue;
        }
        UINT passCount = 0;
        if (FAILED(fx->object->call(FxMethod::Begin, &passCount, DWORD(1)))) {
            continue;
        }
        if (block) {
            fx->object->call(FxMethod::ApplyBlock, block.get());
        }
        fx->matrix("g_mWorld", matrices.world);
        fx->matrix("g_mWorldIT", matrices.worldInverseTranspose);
        fx->matrix("g_mWorldViewProjection", matrices.clip);
        fx->matrix("g_mViewInverse", matrices.viewInverse);
        fx->matrix("g_TexMatrix", pass.uv);
        if (!depthOnly) {
            const bool materialBlends = fx->flag("g_AlphaBlendEnable");
            const bool hasBlendMode = !shader && (pass.classicFlags & kMaterialBlendMask);
            if (draw.node.alphaOverride) {
                fx->scalar("g_AlphaValue", draw.node.alphaOverride / 255.f);
                fx->boolean("g_AlphaBlendEnable", true);
                fx->boolean("g_ZWriteEnable", false);
                if (!hasBlendMode && !materialBlends) {
                    fx->integer("g_SrcBlend", D3DBLEND_SRCALPHA);
                    int dst = fx->integerValue("g_DestBlend");
                    if (dst != D3DBLEND_ONE && dst != D3DBLEND_INVSRCALPHA) {
                        fx->integer("g_DestBlend", D3DBLEND_ONE);
                    }
                }
            }
            fillLighting(*fx, draw.node, lights);
            fx->boolean("g_EnableFog", pass.fogged);
            fx->vector("g_FogClip", {pass.fogBias, pass.fogSlope, 0, 0});
            if (pass.fogged) {
                fx->boolean("g_ZWriteEnable", false);
                fx->boolean("g_AlphaBlendEnable", true);
                if (!hasBlendMode && !materialBlends) {
                    fx->integer("g_SrcBlend", D3DBLEND_SRCALPHA);
                    fx->integer("g_DestBlend", D3DBLEND_INVSRCALPHA);
                }
            }
            if ((draw.node.flags2 & InstanceFlag2::DisableDepthTest) ||
                !(view.camera.cameraFlags & 0x800004)) {
                fx->boolean("g_ZEnable", false);
                fx->boolean("g_ZWriteEnable", false);
            }
            if (!(draw.node.flags2 & InstanceFlag2::IgnoreColorModifier)) {
                if (draw.node.colorModifier.y != kFixedOne) {
                    fx->scalar("g_Saturation", std::clamp(draw.node.colorModifier.y / 65536.f, -5.1f, 5.1f));
                }
                if (draw.node.colorModifier.x) {
                    fx->scalar("g_Hue", std::clamp(float(draw.node.colorModifier.x), 0.f, 360.f));
                }
            }
        }
        constexpr Point kQualityColors[]{{.5f, .5f, .5f, 1},       {.690f, .550f, .340f, 1},
                                         {.955f, .637f, .538f, 1}, {.972f, .960f, .915f, 1},
                                         {1, .766f, .336f, 1},     {1, .766f, .496f, 1}};
        unsigned quality = draw.node.qualityModifier;
        fx->vector("g_MatQualityColor", kQualityColors[quality < 6 ? quality : 0]);
        if (draw.node.alphaOverride && (draw.node.flags2 & 0x8000000)) {
            fx->boolean("g_AlphaBlendEnable", true);
            fx->boolean("g_ZWriteEnable", false);
            fx->integer("g_SrcBlend", D3DBLEND_SRCALPHA);
            fx->integer("g_DestBlend", D3DBLEND_INVSRCALPHA);
            fx->scalar("g_AlphaValue", draw.node.alphaOverride / 255.f);
        }
        if (!depthOnly) {
            if (pass.texture[5] > 0) {
                auto value = pass.uniform("p_DetailMapBlendWeight")->value[0];
                fx->scalar("p_DetailMapBlendWeight", value);
            }
            const bool blended = fx->flag("g_AlphaBlendEnable");
            const bool transparent = blended || fx->flag("g_ALPHATESTENABLE");
            const bool maskCamera = view.camera.cameraFlags & 0x200000;
            const bool glow = bloom && !maskCamera && !transparent && pass.texture[3] > 0 &&
                              fx->parameter("t_LightMapTexture");
            fx->scalar("g_EnableGlow", glow ? 1.f : 0.f);
            if (bloom && maskCamera && blended) {
                fx->integer("g_ColorWriteEnable", 15);
                state.manager->SetRenderState(D3DRS_COLORWRITEENABLE, 15);
                fx->boolean("g_SeparateAlphaBlend", true);
                fx->integer("g_SrcBlendAlpha", D3DBLEND_ZERO);
                fx->integer("g_DestBlendAlpha", D3DBLEND_ZERO);
                state.manager->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
                state.manager->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ZERO);
                state.manager->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_ZERO);
            } else if (bloom && !maskCamera) {
                fx->integer("g_ColorWriteEnable", transparent ? 7 : 15);
                if (!transparent && !glow && !draw.node.alphaOverride &&
                    !(pass.classicFlags & kMaterialBlendMask)) {
                    fx->scalar("g_AlphaValue", 0.f);
                }
            } else {
                fx->integer("g_ColorWriteEnable", 7);
                state.manager->SetRenderState(D3DRS_COLORWRITEENABLE, 7);
                if (!bloom) {
                    state.manager->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
                }
            }
        }
        if (lookup && !depthOnly) {
            lookup->bind(*fx);
        }
        for (std::size_t unit = 0; unit < (depthOnly ? 1 : pass.texture.size()); ++unit) {
            if (fx->parameter(kTextureNames[unit])) {
                Word id = pass.texture[unit];
                auto* texture = state.texture(textures_, textureOverride, view, id, unit);
                fx->texture(kTextureNames[unit], texture, state.boundTextureId(id, texture));
            }
        }
        fx->drawPasses(passCount, [&] {
            device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, gpu.vertexCount, 0, gpu.faceCount);
        });
    }
}

// S_3DRenderSceneBuffer. Linux 0x081745b0 | Windows 0x004e1080
void D3DRenderer::drawBatch(const SceneView& view, const BodyBatch& batch, const MaterialBatch& material) {
    if (!state_ || !state_->frame || !material.buffer || material.buffer->vertices.empty()) {
        return;
    }
    auto& state = *state_;
    auto* d = state.device;
    const auto& vertices = material.buffer->vertices;
    const auto bytes = std::max(material.buffer->capacity, vertices.size()) * sizeof(SceneBatchVertex);
    auto* stream = state.stream(material.buffer, bytes);
    if (!stream ||
        !state.writeStream(*stream, vertices.data(), vertices.size() * sizeof(SceneBatchVertex), false)) {
        return;
    }
    if (state.creationFlags & D3DCREATE_MIXED_VERTEXPROCESSING) {
        d->SetSoftwareVertexProcessing(TRUE);
    }
    if (!state.batchDecl) {
        const D3DVERTEXELEMENT9 elements[]{
            {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
            {0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
            {0, 20, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
            D3DDECL_END()};
        if (FAILED(d->CreateVertexDeclaration(elements, state.batchDecl.put()))) {
            return;
        }
    }
    auto* fx = material.effect.empty() ? nullptr : state.effect(textures_, view.options, material.effect);
    if (!fx) {
        fx = state.effect(textures_, view.options, "effects");
    }
    if (!fx || !fx->select(batch.instanceFlags2 & InstanceFlag2::Bullet ? "INSTANCE_BULLETS" : "INSTANCE")) {
        return;
    }
    if (auto* image = state.texture(textures_, textureOverride, view, material.texture, 0, false)) {
        fx->texture("t_DiffuseTexture", image, state.boundTextureId(material.texture, image));
    }
    fx->matrix("g_mViewProjection",
               product(cameraViewMatrix(view.camera, view.scene.systemScale), view.projection));
    UINT count = 0;
    if (FAILED(fx->object->call(FxMethod::Begin, &count, DWORD(1)))) {
        return;
    }
    state.manager->setVertexDeclaration(state.batchDecl.get());
    if (count &&
        SUCCEEDED(state.manager->setStreamSource(0, stream->buffer.get(), 0, sizeof(SceneBatchVertex))) &&
        SUCCEEDED(fx->object->call(FxMethod::BeginPass, UINT(0)))) {
        state.manager->setIndices(nullptr);
        d->DrawPrimitive(D3DPT_TRIANGLELIST, 0, UINT(vertices.size() / 3));
        fx->object->call(FxMethod::EndPass);
    }
    fx->object->call(FxMethod::End);
}

// S_3DUpdateParticleSystems. Linux 0x08172d80 | Windows 0x004df6f0
void D3DRenderer::updateParticles(const JobScene& scene, const effects::ParticleBuffer& particles) {
    if (!state_ || state_->deviceLost || particles.vertices.size() > SceneParticles::kCapacity) {
        return;
    }
    auto& state = *state_;
    auto key = scene.particles && &scene.particles->geometry == &particles
                   ? std::shared_ptr<const void>(scene.particles)
                   : state.immediateParticles;
    auto* stream = state.stream(key, SceneParticles::kCapacity * sizeof(effects::ParticleVertex));
    if (stream && state.writeStream(*stream, particles.vertices.data(),
                                    particles.vertices.size() * sizeof(effects::ParticleVertex), true)) {
        stream->updated = state.frameNumber;
    }
}

// S_3DRenderParticleSystems. Linux 0x08173ac0 | Windows 0x004e0490
void D3DRenderer::drawParticles(const SceneView& view, const effects::ParticleBuffer& particles) {
    if (!state_ || !state_->frame || particles.vertices.empty() || particles.batches.empty()) {
        return;
    }
    auto& state = *state_;
    auto* device = state.device;
    if (particles.vertices.size() > SceneParticles::kCapacity) {
        return;
    }
    auto key = view.scene.particles && &view.scene.particles->geometry == &particles
                   ? std::shared_ptr<const void>(view.scene.particles)
                   : state.immediateParticles;
    auto* stream = state.stream(key, SceneParticles::kCapacity * sizeof(effects::ParticleVertex));
    if (!stream) {
        return;
    }
    if (key == state.immediateParticles || stream->updated != state.frameNumber) {
        updateParticles(view.scene, particles);
    }
    if (stream->updated != state.frameNumber) {
        return;
    }
    if (state.creationFlags & D3DCREATE_MIXED_VERTEXPROCESSING) {
        device->SetSoftwareVertexProcessing(TRUE);
    }
    auto* fx = state.effect(textures_, view.options, "particles");
    if (!fx) {
        return;
    }
    // ORIGINAL_BUG: Windows queries BASE_NoLight without setting it; the effect's first technique remains active.
    fx->matrix("g_mView", view.view);
    fx->matrix("g_mProj", view.projection);
    state.manager->setVertexDeclaration(state.particleDecl.get());
    for (const auto& batch : particles.batches) {
        if (static_cast<unsigned>(batch.materialId) >= view.definitions.materials.size() ||
            batch.firstParticle > particles.vertices.size() / 6 ||
            batch.particleCount > particles.vertices.size() / 6 - batch.firstParticle) {
            continue;
        }
        const auto& mat = view.definitions.materials[batch.materialId];
        fx->boolean("g_ZEnable", true);
        fx->boolean("g_ZWriteEnable", false);
        fx->scalar("g_TextureAlpha",
                   (mat.flags & (MPF_TEXTUREALPHA | MPF_ALPHABLEND)) == (MPF_TEXTUREALPHA | MPF_ALPHABLEND)
                       ? 1.f
                       : 0.f);
        auto blend = [&](int src, int dst) {
            fx->boolean("g_AlphaBlendEnable", true);
            fx->integer("g_SrcBlend", src);
            fx->integer("g_DestBlend", dst);
        };
        if (mat.flags & MPF_MULTIPLY) {
            blend(D3DBLEND_DESTCOLOR, D3DBLEND_ZERO);
        } else if (mat.flags & MPF_MULTIPLY2X) {
            blend(D3DBLEND_DESTCOLOR, D3DBLEND_SRCCOLOR);
        } else if (mat.flags & MPF_SRCCOLOR) {
            blend(D3DBLEND_SRCCOLOR, D3DBLEND_INVSRCCOLOR);
        } else if (mat.flags & MPF_DESTINATIONBLEND) {
            blend(D3DBLEND_SRCALPHA, D3DBLEND_ONE);
        } else if (mat.flags & MPF_ALPHABLEND) {
            blend(D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA);
        }
        if (mat.texture >= 0) {
            auto* texture = state.texture(textures_, textureOverride, view, mat.texture, 0);
            fx->texture("t_DiffuseTexture", texture, state.boundTextureId(mat.texture, texture));
        }
        UINT count = 0;
        if (FAILED(fx->object->call(FxMethod::Begin, &count, DWORD(1)))) {
            continue;
        }
        if (count && SUCCEEDED(fx->object->call(FxMethod::BeginPass, UINT(0)))) {
            if (SUCCEEDED(state.manager->setStreamSource(0, stream->buffer.get(), 0,
                                                         sizeof(effects::ParticleVertex)))) {
                device->DrawPrimitive(D3DPT_TRIANGLELIST, UINT(batch.firstParticle * 6),
                                      UINT(batch.particleCount * 2));
            }
            fx->object->call(FxMethod::EndPass);
        }
        fx->object->call(FxMethod::End);
    }
    if (state.creationFlags & D3DCREATE_MIXED_VERTEXPROCESSING) {
        device->SetSoftwareVertexProcessing(FALSE);
    }
}

namespace {
void fixedScreenPass(CBaseStateManager* d, bool texture) {
    d->setVertexDeclaration(nullptr);
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, texture ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, texture ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
}
}

// S3D_DrawFullscreenColorOverlay. Linux 0x081793f0 | Windows 0x004e7850
void D3DRenderer::drawFade(const SceneView& view, std::uint32_t color) {
    if (!state_ || !state_->frame || !(color >> 24)) {
        return;
    }
    auto* d = state_->device;
    auto* states = state_->manager.get();
    fixedScreenPass(states, false);
    states->SetRenderState(D3DRS_COLORWRITEENABLE, 15);
    states->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    struct Vertex {
        float x;
        float y;
        float z;
        float w;
        DWORD diffuse;
    };

    float l = float(view.x);
    float t = float(view.y);
    float r = l + view.width;
    float b = t + view.height;
    const Vertex v[]{{l, b, 0, 1, color}, {l, t, 0, 1, color}, {r, b, 0, 1, color}, {r, t, 0, 1, color}};
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex));
    states->setStreamSource(0, nullptr, 0, 0);
}

// RenderScreenOverlay. Linux 0x08179b90 | Windows 0x004e7cc0
void D3DRenderer::drawOverlay(const SceneView& view, Word diffuse, Word alpha, bool tiled) {
    if (!state_ || !state_->frame) {
        return;
    }
    auto& state = *state_;
    auto* d = state.device;
    auto* color = state.texture(textures_, textureOverride, view, diffuse, 0);
    auto* mask = state.texture(textures_, textureOverride, view, alpha, 0);
    if (!color || color->GetType() != D3DRTYPE_TEXTURE || !mask) {
        return;
    }
    D3DSURFACE_DESC desc{};
    if (FAILED(static_cast<IDirect3DTexture9*>(color)->GetLevelDesc(0, &desc))) {
        return;
    }
    float w = float(view.options.width);
    float h = float(view.options.height);
    float u = tiled ? w / desc.Width : 1;
    float v = tiled ? h / desc.Height : 1;

    struct Vertex {
        float x;
        float y;
        float z;
        float w;
        float u;
        float v;
    };

    const Vertex vertices[]{{0, h, 0, 1, 0, v}, {0, 0, 0, 1, 0, 0}, {w, h, 0, 1, u, v}, {w, 0, 0, 1, u, 0}};
    D3DVIEWPORT9 viewport{0, 0, DWORD(w), DWORD(h), 0, 1};
    d->SetViewport(&viewport);
    auto* states = state.manager.get();
    fixedScreenPass(states, true);
    states->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    states->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    states->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    if (tiled) {
        states->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
        states->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    }
    states->SetTexture(0, mask);
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex));
    states->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    states->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    states->SetTexture(0, color);
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex));
    states->SetTexture(0, nullptr);
    states->setStreamSource(0, nullptr, 0, 0);
}

void D3DRenderer::endFrame() {
    if (state_ && state_->frame) {
        state_->device->EndScene();
        state_->frame = false;
    }
}
} // namespace x3fl::engine3d

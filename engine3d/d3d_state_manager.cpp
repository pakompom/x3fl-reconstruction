#include "d3d_state_manager.hpp"

#include "../system/native_memory.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <new>
#include <utility>

namespace x3fl::engine3d {

// Windows 0x004d67b0 | Linux initializes its GL dispatch at 0x08199890.
CBaseStateManager::CBaseStateManager(IDirect3DDevice9& device) : device_(device) {
    device_.AddRef();
}

// Windows 0x004d5ac0
CBaseStateManager::~CBaseStateManager() {
    device_.Release();
}

// Windows 0x004d5b20
HRESULT STDMETHODCALLTYPE CBaseStateManager::QueryInterface(REFIID iid, void** out) {
    static constexpr GUID kEffectStateManager{
        0x79aab587, 0x6dbc, 0x4fa7, {0x82, 0xde, 0x37, 0xfa, 0x17, 0x81, 0xc5, 0xce}};
    if (!out) {
        return E_POINTER;
    }
    if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, kEffectStateManager)) {
        *out = this;
        AddRef();
        return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
}

// Windows 0x004d5b90
ULONG STDMETHODCALLTYPE CBaseStateManager::AddRef() {
    return InterlockedIncrement(&references_);
}

// Windows 0x004d5bb0
ULONG STDMETHODCALLTYPE CBaseStateManager::Release() {
    const auto remaining = InterlockedDecrement(&references_);
    if (!remaining) {
        delete this;
    }
    return remaining;
}

// Windows 0x004d5b00
void CBaseStateManager::clearStateCache() {
    for (DWORD stage = 0; stage < 10; ++stage) {
        device_.SetTexture(stage, nullptr);
    }
}

// Windows 0x004181c0 (empty implementation in both state-manager classes)
void STDMETHODCALLTYPE CBaseStateManager::endPass() {}

// Windows 0x004d5d20
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetTransform(D3DTRANSFORMSTATETYPE state,
                                                          const D3DMATRIX* matrix) {
    return device_.SetTransform(state, matrix);
}

// Windows 0x004d5d40
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetMaterial(const D3DMATERIAL9* material) {
    return device_.SetMaterial(material);
}

// Windows 0x004d5d60
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetLight(DWORD slot, const D3DLIGHT9* light) {
    return device_.SetLight(slot, light);
}

// Windows 0x004d5d80
HRESULT STDMETHODCALLTYPE CBaseStateManager::LightEnable(DWORD slot, BOOL enable) {
    return device_.LightEnable(slot, enable);
}

// Windows 0x004d5be0
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetRenderState(D3DRENDERSTATETYPE state, DWORD value) {
    return device_.SetRenderState(state, value);
}

// Windows 0x004d5c40
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetTexture(DWORD stage, IDirect3DBaseTexture9* texture) {
    return device_.SetTexture(stage, texture);
}

// Windows 0x004d5c20
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE state,
                                                                  DWORD value) {
    return device_.SetTextureStageState(stage, state, value);
}

// Windows 0x004d5c00
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE state,
                                                             DWORD value) {
    return device_.SetSamplerState(sampler, state, value);
}

// Windows 0x004d5da0
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetNPatchMode(float segments) {
    return device_.SetNPatchMode(segments);
}

// Windows 0x004d5ca0
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetFVF(DWORD format) {
    return device_.SetFVF(format);
}

// Windows 0x004d5c60
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetVertexShader(IDirect3DVertexShader9* shader) {
    return device_.SetVertexShader(shader);
}

// Windows 0x004d5dc0
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetVertexShaderConstantF(UINT first, const float* data,
                                                                      UINT count) {
    return device_.SetVertexShaderConstantF(first, data, count);
}

// Windows 0x004d5de0
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetVertexShaderConstantI(UINT first, const int* data,
                                                                      UINT count) {
    return device_.SetVertexShaderConstantI(first, data, count);
}

// Windows 0x004d5e00
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetVertexShaderConstantB(UINT first, const BOOL* data,
                                                                      UINT count) {
    return device_.SetVertexShaderConstantB(first, data, count);
}

// Windows 0x004d5c80
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetPixelShader(IDirect3DPixelShader9* shader) {
    return device_.SetPixelShader(shader);
}

// Windows 0x004d5e20
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetPixelShaderConstantF(UINT first, const float* data,
                                                                     UINT count) {
    return device_.SetPixelShaderConstantF(first, data, count);
}

// Windows 0x004d5e40
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetPixelShaderConstantI(UINT first, const int* data,
                                                                     UINT count) {
    return device_.SetPixelShaderConstantI(first, data, count);
}

// Windows 0x004d5e60
HRESULT STDMETHODCALLTYPE CBaseStateManager::SetPixelShaderConstantB(UINT first, const BOOL* data,
                                                                     UINT count) {
    return device_.SetPixelShaderConstantB(first, data, count);
}

// Windows 0x004d5cc0
HRESULT CBaseStateManager::setVertexDeclaration(IDirect3DVertexDeclaration9* declaration) {
    return device_.SetVertexDeclaration(declaration);
}

// Windows 0x004d5ce0
HRESULT CBaseStateManager::setStreamSource(UINT stream, IDirect3DVertexBuffer9* buffer, UINT offset,
                                           UINT stride) {
    return device_.SetStreamSource(stream, buffer, offset, stride);
}

// Windows 0x004d5d00
HRESULT CBaseStateManager::setIndices(IDirect3DIndexBuffer9* indices) {
    return device_.SetIndices(indices);
}

namespace {
using StateMap = std::map<DWORD, DWORD>;

// Windows 0x004d6a00
bool updateCachedState(StateMap& states, DWORD state, DWORD value) {
    auto [entry, inserted] = states.try_emplace(state, value);
    // ORIGINAL_BUG: State values are cached even if the subsequent driver call fails.
    return inserted || std::exchange(entry->second, value) != value;
}

struct StreamSource {
    UINT stream{};
    IDirect3DVertexBuffer9* buffer{};
    UINT offset{};
    UINT stride{};
    bool operator==(const StreamSource&) const = default;
};

// Windows 0x004d5ee0 | Linux uses the state of the current GL program.
class CPureDeviceStateManager final : public CBaseStateManager {
    StateMap render_;
    std::array<StateMap, 10> sampler_;
    std::array<StateMap, 10> stage_;
    std::array<IDirect3DBaseTexture9*, 10> textures_{};
    IDirect3DVertexDeclaration9* declaration_{};
    IDirect3DIndexBuffer9* indices_{};
    IDirect3DVertexShader9* vertexShader_{};
    IDirect3DPixelShader9* pixelShader_{};
    StreamSource stream_{};
    std::array<BOOL, 16> vertexBools_{};
    using RegisterFile = std::array<float, 4 * 256>;
    RegisterFile pixelConstants_{};
    RegisterFile vertexConstants_{};

    template <class T, class Set> HRESULT bind(T& cached, T next, Set set) {
        if (next == cached) {
            return S_OK;
        }
        const auto hr = set();
        if (SUCCEEDED(hr)) {
            cached = next;
        }
        return hr;
    }

    // D3D_Float4RegistersDiffer / D3D_CopyFloat4Registers. Windows 0x004d5a40, 0x004d5a10
    template <class Set>
    HRESULT writeFloats(RegisterFile& registers, UINT first, const float* data, UINT count, Set set) {
        if (!data || first >= 256 || count > 256 - first) {
            return set();
        }
        auto start = registers.begin() + first * 4;
        const auto size = count * 4;
        // ORIGINAL_DEVIATION: The comparison and cache copy advance the caller's pointer by first floats.
        // At nonzero registers this reads beyond the supplied span. Always submit its actual payload there.
        if (!first && std::equal(data, data + size, start)) {
            return S_OK;
        }
        const auto hr = set();
        if (SUCCEEDED(hr)) {
            std::copy_n(data, size, start);
        }
        return hr;
    }

public:
    using CBaseStateManager::CBaseStateManager;

    // Windows 0x004d5fe0
    void clearStateCache() override {
        render_.clear();
        for (auto& s : sampler_) {
            s.clear();
        }
        for (auto& s : stage_) {
            s.clear();
        }
        textures_.fill(nullptr);
        CBaseStateManager::clearStateCache();
        declaration_ = nullptr;
        indices_ = nullptr;
        vertexShader_ = nullptr;
        pixelShader_ = nullptr;
        stream_ = {};
        vertexBools_.fill(FALSE);
        pixelConstants_.fill(0);
        vertexConstants_.fill(0);
    }

    // Windows 0x004d61f0
    HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE state, DWORD value) override {
        return updateCachedState(render_, state, value) ? device_.SetRenderState(state, value) : S_OK;
    }

    // Windows 0x004d6220
    HRESULT STDMETHODCALLTYPE SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE state,
                                              DWORD value) override {
        if (sampler < sampler_.size() && !updateCachedState(sampler_[sampler], state, value)) {
            return S_OK;
        }
        return device_.SetSamplerState(sampler, state, value);
    }

    // Windows 0x004d6270
    HRESULT STDMETHODCALLTYPE SetTextureStageState(DWORD slot, D3DTEXTURESTAGESTATETYPE state,
                                                   DWORD value) override {
        if (slot < stage_.size() && !updateCachedState(stage_[slot], state, value)) {
            return S_OK;
        }
        return device_.SetTextureStageState(slot, state, value);
    }

    // Windows 0x004d62c0
    HRESULT setVertexDeclaration(IDirect3DVertexDeclaration9* d) override {
        return bind(declaration_, d, [&] { return device_.SetVertexDeclaration(d); });
    }

    // Windows 0x004d6300
    HRESULT setIndices(IDirect3DIndexBuffer9* b) override {
        return bind(indices_, b, [&] { return device_.SetIndices(b); });
    }

    // Windows 0x004d6340
    HRESULT STDMETHODCALLTYPE SetVertexShader(IDirect3DVertexShader9* s) override {
        return bind(vertexShader_, s, [&] { return device_.SetVertexShader(s); });
    }

    // Windows 0x004d6380
    HRESULT STDMETHODCALLTYPE SetPixelShader(IDirect3DPixelShader9* s) override {
        return bind(pixelShader_, s, [&] { return device_.SetPixelShader(s); });
    }

    // Windows 0x004d63c0
    HRESULT STDMETHODCALLTYPE SetTexture(DWORD stage, IDirect3DBaseTexture9* texture) override {
        if (stage >= textures_.size()) {
            return device_.SetTexture(stage, texture);
        }
        return bind(textures_[stage], texture, [&] { return device_.SetTexture(stage, texture); });
    }

    // Windows 0x004d6410
    HRESULT setStreamSource(UINT stream, IDirect3DVertexBuffer9* buffer, UINT offset, UINT stride) override {
        return bind(stream_, StreamSource{stream, buffer, offset, stride},
                    [&] { return device_.SetStreamSource(stream, buffer, offset, stride); });
    }

    // Windows 0x004d64a0
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantB(UINT first, const BOOL* data, UINT count) override {
        if (!data || !count || first >= vertexBools_.size()) {
            return device_.SetVertexShaderConstantB(first, data, count);
        }
        if (count == 1 && vertexBools_[first] == *data) {
            return S_OK;
        }
        const auto hr = device_.SetVertexShaderConstantB(first, data, count);
        // ORIGINAL_BUG: Only the first register of a successful multi-register bool write enters the cache.
        if (SUCCEEDED(hr)) {
            vertexBools_[first] = *data;
        }
        return hr;
    }

    // Windows 0x004d6500
    HRESULT STDMETHODCALLTYPE SetPixelShaderConstantF(UINT first, const float* data, UINT count) override {
        return writeFloats(pixelConstants_, first, data, count,
                           [&] { return device_.SetPixelShaderConstantF(first, data, count); });
    }

    // Windows 0x004d6590
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantF(UINT first, const float* data, UINT count) override {
        return writeFloats(vertexConstants_, first, data, count,
                           [&] { return device_.SetVertexShaderConstantF(first, data, count); });
    }
};
}

// Win_CreateEffectStateManager. Windows 0x004d67b0 | Linux 0x0816f200 initializes GLSL resources.
CBaseStateManager* createEffectStateManager(IDirect3DDevice9& device) {
    D3DDEVICE_CREATION_PARAMETERS params{};
    if (FAILED(device.GetCreationParameters(&params))) {
        return nullptr;
    }
    auto allocate = [&]() -> CBaseStateManager* {
        if (params.BehaviorFlags & D3DCREATE_PUREDEVICE) {
            return new (std::nothrow) CPureDeviceStateManager(device);
        }
        return new (std::nothrow) CBaseStateManager(device);
    };
    if (auto* manager = allocate()) {
        return manager;
    }
    system::relieveMemoryPressure();
    return allocate();
}

} // namespace x3fl::engine3d

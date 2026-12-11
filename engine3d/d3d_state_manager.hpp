#pragma once

#include <d3d9.h>

namespace x3fl::engine3d {

// D3DX9's effect-state-manager COM interface, followed by the engine's geometry methods.
// Linux links GLSL programs and keeps its own texture-unit cache. Windows 0x005903d0 (base vtable).
class CBaseStateManager : public IUnknown {
public:
    explicit CBaseStateManager(IDirect3DDevice9& device);
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE SetTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX* matrix);
    virtual HRESULT STDMETHODCALLTYPE SetMaterial(const D3DMATERIAL9* material);
    virtual HRESULT STDMETHODCALLTYPE SetLight(DWORD slot, const D3DLIGHT9* light);
    virtual HRESULT STDMETHODCALLTYPE LightEnable(DWORD slot, BOOL enable);
    virtual HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE state, DWORD value);
    virtual HRESULT STDMETHODCALLTYPE SetTexture(DWORD stage, IDirect3DBaseTexture9* texture);
    virtual HRESULT STDMETHODCALLTYPE SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE state,
                                                           DWORD value);
    virtual HRESULT STDMETHODCALLTYPE SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE state, DWORD value);
    virtual HRESULT STDMETHODCALLTYPE SetNPatchMode(float segments);
    virtual HRESULT STDMETHODCALLTYPE SetFVF(DWORD format);
    virtual HRESULT STDMETHODCALLTYPE SetVertexShader(IDirect3DVertexShader9* shader);
    virtual HRESULT STDMETHODCALLTYPE SetVertexShaderConstantF(UINT first, const float* data, UINT count);
    virtual HRESULT STDMETHODCALLTYPE SetVertexShaderConstantI(UINT first, const int* data, UINT count);
    virtual HRESULT STDMETHODCALLTYPE SetVertexShaderConstantB(UINT first, const BOOL* data, UINT count);
    virtual HRESULT STDMETHODCALLTYPE SetPixelShader(IDirect3DPixelShader9* shader);
    virtual HRESULT STDMETHODCALLTYPE SetPixelShaderConstantF(UINT first, const float* data, UINT count);
    virtual HRESULT STDMETHODCALLTYPE SetPixelShaderConstantI(UINT first, const int* data, UINT count);
    virtual HRESULT STDMETHODCALLTYPE SetPixelShaderConstantB(UINT first, const BOOL* data, UINT count);

    virtual ~CBaseStateManager();
    virtual void clearStateCache();
    virtual void STDMETHODCALLTYPE endPass();
    virtual HRESULT setVertexDeclaration(IDirect3DVertexDeclaration9* declaration);
    virtual HRESULT setStreamSource(UINT stream, IDirect3DVertexBuffer9* buffer, UINT offset, UINT stride);
    virtual HRESULT setIndices(IDirect3DIndexBuffer9* indices);

protected:
    IDirect3DDevice9& device_;

private:
    LONG references_{1};
};

CBaseStateManager* createEffectStateManager(IDirect3DDevice9& device);

} // namespace x3fl::engine3d

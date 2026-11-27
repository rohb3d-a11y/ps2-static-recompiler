#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <cstring>
typedef int HRESULT; typedef unsigned int UINT; typedef unsigned long ULONG; typedef unsigned int DXGI_FORMAT; typedef unsigned int D3D11_USAGE; typedef unsigned int D3D11_BIND_FLAG; typedef unsigned int D3D11_CPU_ACCESS_FLAG;
struct IID { int x; };
#define SUCCEEDED(hr) ((hr)>=0)
#define FAILED(hr) ((hr)<0)
#define DXGI_FORMAT_R8G8B8A8_UNORM 28
#define DXGI_FORMAT_D24_UNORM_S8_UINT 45
#define DXGI_FORMAT_R32G32B32_FLOAT 6
#define DXGI_FORMAT_R32G32B32A32_FLOAT 2
#define DXGI_FORMAT_R32G32B32_FLOAT 6
#define D3D11_USAGE_DEFAULT 0
#define D3D11_USAGE_DYNAMIC 1
#define D3D11_BIND_RENDER_TARGET 0x20
#define D3D11_BIND_DEPTH_STENCIL 0x40
#define D3D11_BIND_SHADER_RESOURCE 0x8
#define D3D11_BIND_VERTEX_BUFFER 0x1
#define D3D11_CPU_ACCESS_WRITE 0x10000
#define D3D11_DEPTH_WRITE_MASK_ALL 1
#define D3D11_DEPTH_WRITE_MASK_ZERO 0
#define D3D11_COMPARISON_LESS_EQUAL 4
#define D3D11_COMPARISON_NEVER 1
#define D3D11_COMPARISON_ALWAYS 8
#define D3D11_COMPARISON_GREATER_EQUAL 7
#define D3D11_COMPARISON_GREATER 5
#define D3D11_FILTER_MIN_MAG_MIP_LINEAR 0x15
#define D3D11_TEXTURE_ADDRESS_WRAP 1
#define DXGI_USAGE_RENDER_TARGET_OUTPUT 0x20
#define D3D11_MAP_WRITE_DISCARD 4
#define D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST 4
#define D3D11_CLEAR_DEPTH 1
#define D3D11_CLEAR_STENCIL 2
#define D3D11_INPUT_PER_VERTEX_DATA 0
#define D3D11_FLOAT32_MAX 3.402823466e+38F
struct DXGI_MODE_DESC { UINT Width, Height, RefreshRateNumerator, RefreshRateDenominator, Format, ScanlineOrdering, Scaling; };
struct DXGI_SAMPLE_DESC { UINT Count, Quality; };
struct DXGI_SWAP_CHAIN_DESC { DXGI_MODE_DESC BufferDesc; UINT BufferCount, BufferUsage; void* OutputWindow; DXGI_SAMPLE_DESC SampleDesc; BOOL Windowed; };
struct D3D11_TEXTURE2D_DESC { UINT Width,Height,MipLevels,ArraySize; DXGI_FORMAT Format; DXGI_SAMPLE_DESC SampleDesc; D3D11_USAGE Usage; UINT BindFlags,CpuAccessFlags,MiscFlags; };
struct D3D11_SUBRESOURCE_DATA { const void* pSysMem; UINT SysMemPitch, SysMemSlicePitch; };
struct D3D11_DEPTH_STENCIL_DESC { BOOL DepthEnable; UINT DepthWriteMask,DepthFunc; BOOL StencilEnable; };
struct D3D11_SAMPLER_DESC { UINT Filter,AddressU,AddressV,AddressW; float MipLODBias; UINT MaxAnisotropy,ComparisonFunc; float BorderColor[4],MinLOD,MaxLOD; };
struct D3D11_BUFFER_DESC { UINT ByteWidth,Usage,BindFlags,CPUAccessFlags,MiscFlags,StructureByteStride; };
struct D3D11_INPUT_ELEMENT_DESC { const char* SemanticName; UINT SemanticIndex,Format,InputSlot,AlignedByteOffset,InputSlotClass,InstanceDataStepRate; };
struct D3D11_VIEWPORT { float TopLeftX,TopLeftY,Width,Height,MinDepth,MaxDepth; };
struct D3D11_MAPPED_SUBRESOURCE { void* pData; UINT RowPitch,DepthPitch; };
struct ID3D11Resource { virtual ~ID3D11Resource(){}; virtual void Release(){ delete this; } };
struct ID3D11Texture2D : ID3D11Resource { UINT width=0,height=0; std::vector<unsigned char> pixels; };
struct ID3D11RenderTargetView { void Release(){ delete this; } };
struct ID3D11DepthStencilView { void Release(){ delete this; } };
struct ID3D11DepthStencilState { void Release(){ delete this; } };
struct ID3D11VertexShader { void Release(){ delete this; } };
struct ID3D11PixelShader { void Release(){ delete this; } };
struct ID3D11InputLayout { void Release(){ delete this; } };
struct ID3D11Buffer : ID3D11Resource { void Release(){ delete this; } };
struct ID3D11SamplerState { void Release(){ delete this; } };
struct ID3D11ShaderResourceView { void Release(){ delete this; } };
struct ID3DBlob { void* GetBufferPointer(){return nullptr;} size_t GetBufferSize(){return 0;} void Release(){}; };
struct ID3D11DeviceContext {
 void OMSetRenderTargets(UINT,ID3D11RenderTargetView* const*,ID3D11DepthStencilView*){}
 void ClearRenderTargetView(ID3D11RenderTargetView*,const float[4]){}
 void ClearDepthStencilView(ID3D11DepthStencilView*,UINT,float,unsigned char){}
 void RSSetViewports(UINT,const D3D11_VIEWPORT*){}
 void OMSetDepthStencilState(ID3D11DepthStencilState*,UINT){}
 HRESULT Map(ID3D11Resource*,UINT,UINT,UINT,D3D11_MAPPED_SUBRESOURCE*){return 0;}
 void Unmap(ID3D11Resource*,UINT){}
 void IASetVertexBuffers(UINT,UINT,ID3D11Buffer* const*,const UINT*,const UINT*){}
 void IASetInputLayout(ID3D11InputLayout*){}
 void IASetPrimitiveTopology(UINT){}
 void VSSetShader(ID3D11VertexShader*,void*,UINT){}
 void PSSetShader(ID3D11PixelShader*,void*,UINT){}
 void PSSetSamplers(UINT,UINT,ID3D11SamplerState* const*){}
 void PSSetShaderResources(UINT,UINT,ID3D11ShaderResourceView* const*){}
 void Draw(UINT,UINT){}
 void Release(){}
};
struct IDXGISwapChain { HRESULT GetBuffer(UINT,const IID&,void**){return 0;} HRESULT Present(UINT,UINT){return 0;} void Release(){}; };
struct ID3D11Device {
 ID3D11Texture2D* last_texture=nullptr;
 HRESULT CreateRenderTargetView(ID3D11Resource*,void*,ID3D11RenderTargetView** out){*out=new ID3D11RenderTargetView();return 0;}
 HRESULT CreateTexture2D(const D3D11_TEXTURE2D_DESC* d,const D3D11_SUBRESOURCE_DATA* init,ID3D11Texture2D** out){
   auto* t=new ID3D11Texture2D(); t->width=d->Width; t->height=d->Height;
   if(init && init->pSysMem){ const unsigned char* p=(const unsigned char*)init->pSysMem; t->pixels.assign(p,p+(size_t)init->SysMemPitch*d->Height); }
   *out=t; last_texture=t; return 0;
 }
 HRESULT CreateDepthStencilView(ID3D11Resource*,void*,ID3D11DepthStencilView** out){*out=new ID3D11DepthStencilView();return 0;}
 HRESULT CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC*,ID3D11DepthStencilState** out){*out=new ID3D11DepthStencilState();return 0;}
 HRESULT CreateVertexShader(const void*,size_t,void*,ID3D11VertexShader**){return 0;}
 HRESULT CreatePixelShader(const void*,size_t,void*,ID3D11PixelShader**){return 0;}
 HRESULT CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC*,UINT,const void*,size_t,ID3D11InputLayout**){return 0;}
 HRESULT CreateBuffer(const D3D11_BUFFER_DESC*,void*,ID3D11Buffer**){return 0;}
 HRESULT CreateSamplerState(const D3D11_SAMPLER_DESC*,ID3D11SamplerState**){return 0;}
 HRESULT CreateShaderResourceView(ID3D11Resource*,void*,ID3D11ShaderResourceView** out){*out=new ID3D11ShaderResourceView();return 0;}
 void Release(){}
};
inline HRESULT D3D11CreateDeviceAndSwapChain(void*,UINT,void*,UINT,void*,UINT,UINT,const DXGI_SWAP_CHAIN_DESC*,IDXGISwapChain**,ID3D11Device**,void*,ID3D11DeviceContext**){return 0;}

#pragma once
#include "d3d11.h"
inline HRESULT D3DCompile(const void*,size_t,const char*,void*,void*,const char*,const char*,UINT,UINT,ID3DBlob**,ID3DBlob**){return 0;}
#define D3D11_SDK_VERSION 7
#define D3D_DRIVER_TYPE_HARDWARE 1

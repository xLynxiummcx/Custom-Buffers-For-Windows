#include <windows.h>
#include <d3d11_3.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include "../src/api.hpp"
using Microsoft::WRL::ComPtr;
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"Failed at line %d: %s\n",__LINE__,#x);return 1;} } while(false)

int wmain(int argc, wchar_t** argv) {
    for(int i=1;i<argc;++i) CHECK(LoadLibraryW(argv[i]));
    auto cb=GetModuleHandleW(L"CustomBuffers11.dll");
    CHECK(cb && GetProcAddress(cb,"CB11_Stats") && GetProcAddress(cb,"CB11_GetPack"));
    if(argc>2){
        auto ds=GetModuleHandleW(L"DynamicShadows.dll");
        CHECK(ds && GetProcAddress(ds,"DynamicShadows_Stats"));
    }
    auto get=reinterpret_cast<GetBuffers>(GetProcAddress(cb,"CB11_SharedRenderer_v2"));
    CHECK(get);
    auto api=get();
    CHECK(api && get()==api);
    api->setup();
    BufferShaders shaders;
    CHECK(api->compile(shaders));
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> base;
    ComPtr<ID3D11DeviceContext1> c;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&base)));
    CHECK(SUCCEEDED(base.As(&c)));
    auto state=api->prepare(d.Get(),c.Get(),shaders);
    CHECK(state);
    const char source[]=R"(
        Texture2D<float4> s_ScreenBuffer:register(t3);
        float4 main(float4 p:SV_Position):SV_Target{return s_ScreenBuffer.Load(int3(p.xy,0));}
    )";
    ComPtr<ID3DBlob> code;
    CHECK(SUCCEEDED(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)));
    ComPtr<ID3D11PixelShader> ps;
    CHECK(SUCCEEDED(d->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)));
    api->identify(code->GetBufferPointer(),code->GetBufferSize(),ps.Get());
    CHECK(api->route(ps.Get())==1);
    int calls=0;
    api->submit(state,ps.Get(),nullptr,nullptr,[](void* p){++*static_cast<int*>(p);},&calls);
    CHECK(calls==1);
    api->present(state);
    api->destroy(state);
    CHECK(d->GetDeviceRemovedReason()==S_OK);
    return 0;
}

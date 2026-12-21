#define NOMINMAX
#include <windows.h>
#include <d3d11_3.h>
#include <DirectXPackedVector.h>
#include <d3d12.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>
#include <string>
#include <string_view>
#include <filesystem>
#include <array>
#include <map>
#include <memory>
#include "api.hpp"
#include <d3d11shader.h>
#pragma comment(lib,"d3d11")
#pragma comment(lib,"d3dcompiler")
using namespace Microsoft::WRL;
using C=ID3D11DeviceContext;
using D=ID3D11Device;
using T=ID3D11Texture2D;
using S=ID3D11ShaderResourceView;
using R=ID3D11RenderTargetView;
using Z=ID3D11DepthStencilView;
using B=ID3D11Buffer;
using V=ID3D11VertexShader;
using P=ID3D11PixelShader;
template<class A> using Ref=ComPtr<A>;
static void logmsg(const char *s){
 wchar_t path[MAX_PATH];auto n=GetTempPathW(MAX_PATH,path);
 if(!n||n>MAX_PATH-25)return;
 wcscat_s(path,L"CustomBuffers11.log");
 FILE*f=nullptr;if(!_wfopen_s(&f,path,L"a")){fprintf(f,"%lu %s\n",GetCurrentProcessId(),s);fclose(f);}
}
struct Info{int mask=0,opaque=-1,glass=-1,history=0,skyOffset=-1;int slots[4]={-1,-1,-1,-1};int nearFar=-1;int planes[2]={-1,-1};int skyControl[1]={-1};int timeOffset=-1;
 bool skyOnly=false;
 UINT revision=0;std::array<BYTE,16> discoveryKey{};
};
struct Record{unsigned char id[16];Info info;};
#include "bindings.inc"
static const Record shaders[]={
#ifdef TEST
#include "replay_test.inc"
#else
#include "shaders.inc"
#endif
};
static const GUID tag={0xcbb5e462,0xa505,0x471b,{0xaf,0x72,0x61,0x37,0x02,0x76,0x63,0xc8}};
static std::atomic_uint hits,draws,replays,copies;
enum class Mode {waiting, standalone, shared};
static std::atomic<Mode> mode{Mode::waiting};
static bool claim(Mode requested){
 Mode expected=Mode::waiting;
 return mode.compare_exchange_strong(expected,requested)||expected==requested;
}
static HINSTANCE module;
static bool standaloneRequested(){
 // Allow either DLL to load first. Never install a second set of callbacks.
 wchar_t path[32768]{};
 auto n=GetModuleFileNameW(module,path,32768);
 if(n && n<32768){
  auto sibling=std::filesystem::path(path).parent_path()/L"DynamicShadows.dll";
  if(GetFileAttributesW(sibling.c_str())!=INVALID_FILE_ATTRIBUTES)
   for(int i=0;i<100 && mode==Mode::waiting && !GetModuleHandleW(L"DynamicShadows.dll");++i)Sleep(10);
 }
 return !GetModuleHandleW(L"DynamicShadows.dll") && claim(Mode::standalone);
}
static void bindContext(ID3D11DeviceChild*);
static bool gameHost=false;
#include "screen_discovery.inc"
static bool nativeTerrain=false,terrainDepth=false;
static bool cloudShader(Info a){return a.history==2;}
static bool waterShader(Info a){return namedPixel(a)||hasPlanes(a);}
// 0 native, 1 screen-only compatibility, 2 all screen color.
static UINT flipMode=1;
static bool flipScreen(const Info& a){
 return a.slots[0]>=0&&(flipMode==2||(flipMode==1&&a.slots[1]<0&&a.slots[2]<0&&!hasPlanes(a)));
}
namespace cb12 { static void start(); }
static void selectMode(){
#ifndef TEST
 wchar_t exe[32768];
 auto len=GetModuleFileNameW(nullptr,exe,32768);
 if(len&&len<32768){
  auto ini=fs::path(exe).parent_path()/L"mods/CustomBuffers11.ini";
  flipMode=GetPrivateProfileIntW(L"ScreenBuffer",L"FlipY",1,ini.c_str());
  if(flipMode>2)flipMode=1;
 }
 logmsg(flipMode==1?"FlipY=1 screen-only":flipMode==2?"FlipY=2 all screen color":"FlipY=0 native");
 loadInstalledBindings();
 if(gameHost)cb12::start();
 nativeTerrain=terrainDepth=true;
 logmsg(mode==Mode::shared?"Shared renderer with Dynamic Shadows":"Standalone Custom Buffers v6 with SunMoon shadow mapping");
#endif
 if(nativeTerrain)logmsg("Native terrain preserved, named water and sky buffers");
}
static void identify(const void*code,SIZE_T bytes,ID3D11DeviceChild*shader){
 if(!shader||bytes<32||memcmp(code,"DXBC",4))return;
 auto id=(const BYTE*)code+4;
 for(const auto& rec:materialShaders)if(!memcmp(rec.id,id,16)){
  bindContext(shader);
  shader->SetPrivateData(tag,sizeof(Info),&rec.info);
  ++hits;return;
 }
 auto p=std::lower_bound(std::begin(shaders),std::end(shaders),id,[](const Record&r,const BYTE*k){return memcmp(r.id,k,16)<0;});
 if(p!=std::end(shaders)&&!memcmp(p->id,id,16)){
  if(nativeTerrain&&!waterShader(p->info)&&!cloudShader(p->info)&&p->info.history<3&&p->info.skyOffset<0)return;
  bindContext(shader);
  shader->SetPrivateData(tag,sizeof(Info),&p->info);
  if(!hits++)logmsg("Matched compiled custom shader");
  return;
 }
#ifndef TEST
 discoverShader(code,bytes,shader);
#endif
}
Info info(ID3D11DeviceChild*x){Info a;UINT n=sizeof a;if(x)x->GetPrivateData(tag,&n,&a);
 if(a.revision&&a.revision!=screenRevision.load())return resolveScreen(x,a.discoveryKey);
 return a;
}
struct Tex{
 Ref<T> tex;Ref<S> srv;Ref<R> rt;Ref<Z> ds;
 UINT w=0,h=0,samples=0,quality=0;DXGI_FORMAT format{};
 bool make(D*d,UINT W,UINT H,DXGI_FORMAT fmt,DXGI_FORMAT read,DXGI_FORMAT depth=DXGI_FORMAT_UNKNOWN,bool target=false,UINT count=1,UINT q=0){
  if(w==W&&h==H&&format==fmt&&samples==count&&quality==q)return true;
  *this={};
  D3D11_TEXTURE2D_DESC desc{W,H,1,1,fmt,{count,q},D3D11_USAGE_DEFAULT};
  desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|(depth?D3D11_BIND_DEPTH_STENCIL:0)|(target?D3D11_BIND_RENDER_TARGET:0);
  if(FAILED(d->CreateTexture2D(&desc,nullptr,&tex)))return false;
  D3D11_SHADER_RESOURCE_VIEW_DESC sd{read,count>1?D3D11_SRV_DIMENSION_TEXTURE2DMS:D3D11_SRV_DIMENSION_TEXTURE2D};
  sd.Texture2D.MipLevels=1;
  if(FAILED(d->CreateShaderResourceView(tex.Get(),&sd,&srv)))return false;
  if(depth){D3D11_DEPTH_STENCIL_VIEW_DESC dd{depth,D3D11_DSV_DIMENSION_TEXTURE2D};
   if(FAILED(d->CreateDepthStencilView(tex.Get(),&dd,&ds)))return false;}
  if(target&&FAILED(d->CreateRenderTargetView(tex.Get(),nullptr,&rt)))return false;
  format=fmt;w=W;h=H;samples=count;quality=q;return true;
 }
};
#include "settings.inc"
struct Atlas{
 Tex solid,all,color;
 bool init(D*d,UINT bits=depthBits,UINT side=tileSize){
  auto fmt=bits==32?DXGI_FORMAT_R32_TYPELESS:bits==24?DXGI_FORMAT_R24G8_TYPELESS:DXGI_FORMAT_R16_TYPELESS;
  auto srv=bits==32?DXGI_FORMAT_R32_FLOAT:bits==24?DXGI_FORMAT_R24_UNORM_X8_TYPELESS:DXGI_FORMAT_R16_UNORM;
  auto ds=bits==32?DXGI_FORMAT_D32_FLOAT:bits==24?DXGI_FORMAT_D24_UNORM_S8_UINT:DXGI_FORMAT_D16_UNORM;
  if(terrainDepth)return solid.make(d,side,side,fmt,srv,ds);
  for(auto t:{&solid,&all})if(!t->make(d,3*side,side,fmt,srv,ds))return false;
  return color.make(d,3*side,side,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true);
 }
 void clear(C*c){float white[]={1,1,1,1};c->ClearDepthStencilView(solid.ds.Get(),1,1,0);if(!all.ds)return;c->ClearDepthStencilView(all.ds.Get(),1,1,0);c->ClearRenderTargetView(color.rt.Get(),white);}
};
// Lazurite SM5 emits vertex globals at b0 and pixel globals at b1.
struct Stage{
 Ref<B> old,buf,visible,patch[3];
 int flagOffset=-1;
 UINT start=0,len=0;
 bool begin(ID3D11DeviceContext1*c,D*d,bool vs,int offset){
  old.Reset();
  for(int i=0;i<3;i++)if(!patch[i]){
   float data[]={1.f,float(i),0,0};D3D11_SUBRESOURCE_DATA init{data};
   D3D11_BUFFER_DESC bd{16,D3D11_USAGE_IMMUTABLE,D3D11_BIND_CONSTANT_BUFFER};
   if(FAILED(d->CreateBuffer(&bd,&init,&patch[i])))return false;
  }
  if(vs)c->VSGetConstantBuffers1(0,1,&old,&start,&len);else c->PSGetConstantBuffers1(1,1,&old,&start,&len);
  if(!old||offset<0||offset%16||UINT(offset/16)>=len)return false;
  D3D11_BUFFER_DESC desc{};old->GetDesc(&desc);
  if(start*16ull>=desc.ByteWidth)return false;
  UINT bytes=std::min({65536u,len*16,desc.ByteWidth-start*16});
  if(start*16ull+bytes>desc.ByteWidth||UINT(offset+16)>bytes)return false;
  if(buf){buf->GetDesc(&desc);if(desc.ByteWidth!=bytes){buf.Reset();visible.Reset();}}
  D3D11_BUFFER_DESC bd{bytes,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  if(!buf&&FAILED(d->CreateBuffer(&bd,nullptr,&buf)))return false;
  // The visible buffer never receives a caster register, even transiently.
  // Reinitialize when switching instanced/non-instanced layouts of equal size.
  if(!visible||flagOffset!=offset){
   static const BYTE zeros[65536]{};
   D3D11_SUBRESOURCE_DATA init{zeros};
   visible.Reset();
   if(FAILED(d->CreateBuffer(&bd,&init,&visible)))return false;
   flagOffset=offset;
  }
  auto copySpan=[&](UINT first,UINT end){
   if(first>=end)return;
   D3D11_BOX box{start*16+first,0,0,start*16+end,1,1};
   c->CopySubresourceRegion1(visible.Get(),0,first,0,0,old.Get(),0,&box,0);
  };
  copySpan(0,offset);
  copySpan(offset+16,bytes);
  c->CopyResource(buf.Get(),visible.Get());
  return true;
 }
 void set(ID3D11DeviceContext1*c,bool vs,int off,int tile){
  D3D11_BOX box{0,0,0,16,1,1};
  c->CopySubresourceRegion1(buf.Get(),0,UINT(off),0,0,patch[tile].Get(),0,&box,0);
  if(vs)c->VSSetConstantBuffers(0,1,buf.GetAddressOf());else c->PSSetConstantBuffers(1,1,buf.GetAddressOf());
 }
 void restore(ID3D11DeviceContext1*c,bool vs){
  if(start==0&&len==4096){
   if(vs)c->VSSetConstantBuffers(0,1,old.GetAddressOf());else c->PSSetConstantBuffers(1,1,old.GetAddressOf());
  }else if(vs)c->VSSetConstantBuffers1(0,1,old.GetAddressOf(),&start,&len);else c->PSSetConstantBuffers1(1,1,old.GetAddressOf(),&start,&len);
  old.Reset();
 }
};

static void** live;
void forwardContext(void**,void**);
#include "diagnostics.inc"
#include "native_light.inc"
struct Engine{
 Diagnostics diag;
 Ref<D>d;Ref<ID3D11DeviceContext1> c;
 Ref<ID3DDeviceContextState> clean;
 Ref<V> tri;Ref<P> resolve,flipPS;
 Tex flipped;bool flipReady=false;

 Ref<ID3D11DepthStencilState> depth;
 Ref<ID3D11RasterizerState> raster;
 Stage vertex,pixel;
 Ref<B> history[2];
 bool captured=false,validHistory=false,hasSolid=false;
 UINT idle=0;
 Ref<ID3D11SamplerState> point,linear;
 // Identity keys only, never dereference after draw or retain swap-chain buffers.
 R* lastRT=nullptr; Z* lastDS=nullptr;
 S *snapshot=nullptr,*snapshotZ=nullptr;
 UINT snapshots=0,reused=0;
 void slice(B* dst,UINT at,B* src,UINT from,UINT bytes){
  D3D11_BOX box{from,0,0,from+bytes,1,1};
  c->CopySubresourceRegion1(dst,0,at,0,0,src,0,&box,0);
 }
 Tex screen,scene,resolved,white,croppedColor,croppedDepth;
 D3D11_VIEWPORT captureVP{};
 UINT captureWidth[2]{},captureHeight[2]{};
 void updateCaptureViewport(){
  D3D11_VIEWPORT vp{};UINT count=1;
  c->RSGetViewports(&count,&vp);
  if(count!=1)vp={};
  if(vp.TopLeftX!=captureVP.TopLeftX||vp.TopLeftY!=captureVP.TopLeftY||
     vp.Width!=captureVP.Width||vp.Height!=captureVP.Height){
   snapshot=snapshotZ=nullptr;
   captureVP=vp;
  }
 }
 Atlas maps[2];int write=0;bool active=false,shadowOK=false,partial=false,tried=false;
 #include "shared_planes.inc"
 bool init(C*ctx,const BufferShaders* shared=nullptr){
  ctx->GetDevice(&d);
  tried=nativeTerrain;
  if(FAILED(ctx->QueryInterface(IID_PPV_ARGS(&c))))return false;
  Ref<ID3D11Device1> dev;
  if(FAILED(d.As(&dev)))return false;
  D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
  d->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof options);
  partial=options.ConstantBufferPartialUpdate;
  D3D11_SAMPLER_DESC samp{};
  samp.AddressU=samp.AddressV=samp.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
  samp.MaxLOD=FLT_MAX;samp.ComparisonFunc=D3D11_COMPARISON_NEVER;
  samp.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
  if(FAILED(d->CreateSamplerState(&samp,&point)))return false;
  samp.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  if(FAILED(d->CreateSamplerState(&samp,&linear)))return false;
  D3D11_BUFFER_DESC hd{32,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  if(partial&&!nativeTerrain)for(auto& h:history)if(FAILED(d->CreateBuffer(&hd,nullptr,&h)))return false;
  if(!partial)logmsg("Partial constant updates unavailable; shadow replay disabled");
  D3D11_DEPTH_STENCIL_DESC z{};z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
  D3D11_RASTERIZER_DESC r{};r.FillMode=D3D11_FILL_SOLID;r.CullMode=D3D11_CULL_NONE;r.DepthClipEnable=TRUE;r.SlopeScaledDepthBias=nativeTerrain?0.f:1.f;
  if(FAILED(d->CreateDepthStencilState(&z,&depth))||FAILED(d->CreateRasterizerState(&r,&raster)))return false;
  if(!white.make(d.Get(),1,1,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM))return false;
  UINT fill=~0u;c->UpdateSubresource(white.tex.Get(),0,nullptr,&fill,4,0);
  auto level=d->GetFeatureLevel();
  UINT flags=(d->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)?D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED:0;
  if(FAILED(dev->CreateDeviceContextState(flags,&level,1,D3D11_SDK_VERSION,__uuidof(D),nullptr,&clean)))logmsg("Context state unavailable, using direct contact pass");
  if(shared)return prepareShared(*shared);
  const char* src=R"(
   float4 vs(uint id:SV_VertexID):SV_Position{return float4(id==2?3:-1,id==1?3:-1,0,1);}
   Texture2D<float4> colorTex:register(t0);
   float4 flip(float4 p:SV_Position):SV_Target{
    uint w,h;colorTex.GetDimensions(w,h);
    return colorTex.Load(int3(int(p.x),int(h)-1-int(p.y),0));
   }
   Texture2DMS<float> ms:register(t1);
   float dep(float4 p:SV_Position):SV_Target{return ms.Load(int2(p.xy),0);}
  )";

  for(auto name:{"vs","dep","flip"}){
   Ref<ID3DBlob> b;
   if(FAILED(D3DCompile(src,strlen(src),nullptr,nullptr,nullptr,name,*name=='v'?"vs_5_0":"ps_5_0",0,0,&b,nullptr)))continue;
   if(*name=='v')d->CreateVertexShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&tri);
   else d->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,(*name=='f'?flipPS:resolve).GetAddressOf());
  }
  return true;
 }
 S* blit(Tex&src,Tex&dst,bool flip=false){
  auto shader=flip?flipPS.Get():resolve.Get();
  if(!tri||!shader||!clean)return nullptr;
  Ref<ID3DDeviceContextState> prior;
  c->SwapDeviceContextState(clean.Get(),&prior);
  D3D11_VIEWPORT vp{0,0,float(dst.w),float(dst.h),0,1};
  c->RSSetViewports(1,&vp);c->RSSetState(raster.Get());
  c->OMSetRenderTargets(1,dst.rt.GetAddressOf(),nullptr);
  c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  c->VSSetShader(tri.Get(),nullptr,0);c->PSSetShader(shader,nullptr,0);
  c->PSSetShaderResources(flip?0:1,1,src.srv.GetAddressOf());c->Draw(3,0);
  c->ClearState();c->SwapDeviceContextState(prior.Get(),nullptr);
  return dst.srv.Get();
 }
 S* capture(ID3D11View*view,DXGI_FORMAT fmt,bool z){
  if(!view)return nullptr;
  Ref<ID3D11Resource> res;view->GetResource(&res);Ref<T> t;
  if(FAILED(res.As(&t)))return nullptr;
  D3D11_TEXTURE2D_DESC a;t->GetDesc(&a);
  UINT w=a.Width,h=a.Height,n=a.SampleDesc.Count;
  if(w<8||h<8||a.ArraySize!=1||a.MipLevels!=1)return nullptr;
  auto read=fmt;
  if(z)switch(fmt){
   case DXGI_FORMAT_D16_UNORM:fmt=DXGI_FORMAT_R16_TYPELESS;read=DXGI_FORMAT_R16_UNORM;break;
   case DXGI_FORMAT_D32_FLOAT:fmt=DXGI_FORMAT_R32_TYPELESS;read=DXGI_FORMAT_R32_FLOAT;break;
   case DXGI_FORMAT_D24_UNORM_S8_UINT:fmt=DXGI_FORMAT_R24G8_TYPELESS;read=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;break;
   case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:fmt=DXGI_FORMAT_R32G8X24_TYPELESS;read=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;break;
   default:return nullptr;
  }
  UINT x=0,y=0,r=w,b=h;
  const auto& v=captureVP;
  if(v.Width>0&&v.Height>0&&v.TopLeftX>=0&&v.TopLeftY>=0&&
     v.TopLeftX+v.Width<=w&&v.TopLeftY+v.Height<=h){
   x=UINT(v.TopLeftX);y=UINT(v.TopLeftY);
   r=UINT(ceilf(v.TopLeftX+v.Width));b=UINT(ceilf(v.TopLeftY+v.Height));
  }
  captureWidth[z]=r-x;captureHeight[z]=b-y;
  const bool crop=x||y||r!=w||b!=h;
  D3D11_BOX region{x,y,0,r,b,1};
  if(crop&&!z&&n==1){
   if(!croppedColor.make(d.Get(),r-x,b-y,fmt,read))return nullptr;
   c->CopySubresourceRegion(croppedColor.tex.Get(),0,0,0,0,t.Get(),0,&region);
   ++copies;return croppedColor.srv.Get();
  }
  auto&buf=z?scene:screen;
  if(!buf.make(d.Get(),w,h,fmt,read,{},false,z?n:1,z?a.SampleDesc.Quality:0))return nullptr;
  if(!z&&n>1)c->ResolveSubresource(buf.tex.Get(),0,t.Get(),0,fmt);
  else c->CopyResource(buf.tex.Get(),t.Get());
  ++copies;
  // Depth-stencil and multisampled sources require whole-subresource copies.
  Tex* source=&buf;
  if(z&&n>1){
   if(!resolved.make(d.Get(),w,h,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{},true))return nullptr;
   if(!blit(buf,resolved))return nullptr;
   source=&resolved;fmt=read=DXGI_FORMAT_R32_FLOAT;
  }
  if(!crop)return source->srv.Get();
  Tex& out=z?croppedDepth:croppedColor;
  if(!out.make(d.Get(),r-x,b-y,fmt,read))return nullptr;
  c->CopySubresourceRegion(out.tex.Get(),0,0,0,0,source->tex.Get(),0,&region);
  return out.srv.Get();
 }
 UINT frames=0,solidDraws=0,glassDraws=0,skipped=0;
 Ref<T> probe;
 UINT probeStride=0;
 void measure(){
  const UINT sampleSide=nativeReady?nativeSide:tileSize;
  if(probe){
   D3D11_MAPPED_SUBRESOURCE m{};
   if(SUCCEEDED(c->Map(probe.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))){
    UINT counts[3]{};
    for(UINT y=0;y<sampleSide;y+=8){
     auto row=(const BYTE*)m.pData+y*m.RowPitch;
     for(UINT x=0;x<(terrainDepth?1:3)*sampleSide;x+=8){
      bool used=probeStride==2?((const UINT16*)row)[x]!=65535:
       probeStride==24?(((const UINT*)row)[x]&0xffffff)!=0xffffff:((const float*)row)[x]<1.f;
      if(used)counts[x/sampleSide]++;
     }
    }
    c->Unmap(probe.Get(),0);probe.Reset();
    diag.line("atlas frame=%u near=%u mid=%u far=%u",diag.atlasFrame,counts[0],counts[1],counts[2]);
    if(diag.atlasFrame<=300){char line[160];sprintf_s(line,"Opaque atlas non-clear samples near=%u mid=%u far=%u",counts[0],counts[1],counts[2]);logmsg(line);}
   }
  }
  if(!active)return;
  ++frames;
  if(frames==1||frames==60||frames==300||frames==1200){
  char line[160];sprintf_s(line,"Shadow frame %u solid=%u transparent=%u skipped=%u replay calls=%u",frames,solidDraws,glassDraws,skipped,replays.load());logmsg(line);
  }
  if(nativeReady)return; // No full shadow-atlas readback in game.
  bool drop=diag.lastSolid>=8&&diag.f.solid<diag.lastSolid/2;
  if(probe||sampleSide>2048||(!drop&&frames!=1&&frames%(nativeReady?300:60)!=0))return;
  diag.atlasFrame=diag.frame;
  auto src=maps[write].solid.tex.Get();
  D3D11_TEXTURE2D_DESC desc;src->GetDesc(&desc);
  probeStride=desc.Format==DXGI_FORMAT_R16_TYPELESS?2:desc.Format==DXGI_FORMAT_R24G8_TYPELESS?24:32;
  desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  if(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&probe)))c->CopyResource(probe.Get(),src);
 }
#include "gradient_fog.inc"
#include "native_map.inc"
#include "sky.inc"
#include "atmosphere.inc"
 // Copy each ranged constant buffer before patching only the requested
 // vec4 registers. The game retains its original constants and offsets.
 Ref<B> planeBuffer[2];
 struct PlaneState{Ref<B> original;UINT start=0,count=0;};
 bool bindPlanes(const Info& shader,bool vs,PlaneState& state,B* sharedPlanes){
  if(!partial||!hasPlanes(shader))return false;
  if(!sharedPlanes&&(!active||!nativeReady))return false;
  auto source=sharedPlanes?sharedPlanes:frameCB[write].Get();
  UINT base=sharedPlanes?0:5;
  if(vs)c->VSGetConstantBuffers1(0,1,&state.original,&state.start,&state.count);
  else c->PSGetConstantBuffers1(1,1,&state.original,&state.start,&state.count);
  if(!state.original)return false;
  D3D11_BUFFER_DESC desc{};state.original->GetDesc(&desc);
  UINT first=state.start*16;
  if(first>=desc.ByteWidth)return false;
  UINT bytes=std::min({desc.ByteWidth-first,state.count*16,65536u});
  if(shader.nearFar>=0&&(shader.nearFar%16||UINT(shader.nearFar)+16>bytes))return false;
  for(int offset:shader.planes)if(offset>=0&&(offset%16||UINT(offset)+16>bytes))return false;
  auto& temp=planeBuffer[vs?0:1];
  if(temp){temp->GetDesc(&desc);if(desc.ByteWidth!=bytes)temp.Reset();}
  D3D11_BUFFER_DESC bd{bytes,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  if(!temp&&FAILED(d->CreateBuffer(&bd,nullptr,&temp)))return false;
  slice(temp.Get(),0,state.original.Get(),first,bytes);
  if(shader.nearFar>=0)slice(temp.Get(),UINT(shader.nearFar),source,base*16,16);
  for(UINT i=0;i<2;i++)if(shader.planes[i]>=0)
   slice(temp.Get(),UINT(shader.planes[i]),source,(base+i)*16,16);
  if(vs)c->VSSetConstantBuffers(0,1,temp.GetAddressOf());
  else c->PSSetConstantBuffers(1,1,temp.GetAddressOf());
  return true;
 }
 UINT skyRevision=screenRevision.load();
 void present(){
  endSky();
  finishAtmosphere();
  UINT revision=screenRevision.load();
  if(skyRevision!=revision){
   skyRevision=revision;
   resetSky();
  }
  if(nativeReady){
   finishTerrain();
   if(active&&(frames<3||frames%30==29||resolvedGroups>1))
    diag.line("lighting frame=%u currentGroups=%u solid=%u firstResolve=%u intervening=%u merged=%u",
              diag.frame,resolvedGroups,diag.f.solid,firstResolveCount,interleavedDraws,mergedBreaks);
   resolvedGroups=interleavedDraws=mergedBreaks=firstResolveCount=0;
   reportSun();
   if(active&&(frames==0||frames==59||frames==299||frames==1199)){
    char msg[160];sprintf_s(msg,"Native shadow counts caster=%u cutout=%u receiver=%u combined=%u SunMoon=%u",solidDraws,alphaCount,nativeReceivers,fusedDraws,sunCount);logmsg(msg);
   }
   skySeen=false;
   if(!active)validHistory=false;
  }
  diag.poll(c.Get());
  measure();
  diag.end(shadowOK,active&&hasSolid,validHistory,captured,idle,write);
  lastRT=nullptr;lastDS=nullptr;snapshot=snapshotZ=nullptr;
  if(shadowOK){
   if(active&&hasSolid){
    write^=1;validHistory=captured;idle=0;
   }else if(++idle==3){maps[1-write].clear(c.Get());validHistory=false;}
  }
  captured=false;hasSolid=false;
  active=false;
 }

 template<typename F>void run(Info ps,F draw,B* sharedPlanes=nullptr){
  if(nativeTerrain && ps.history>=4){
   if(ps.history==14){drawAtmosphere(ps,draw);return;}
   if(ps.history==11||ps.history==12){draw();return;}
   nativeDraw(ps.history,draw,ps.mask!=0,ps.opaque==-2);
   return;
  }
  if(nativeTerrain || (terrainDepth && (waterShader(ps)||cloudShader(ps)))){
   if(cloudShader(ps)){
    draw();
    return;
   }
   // Keep the engine's render targets and all unrelated slots intact.
   if(!waterShader(ps)){draw();return;}
   Ref<R> target;Ref<Z> depthView;
   c->OMGetRenderTargets(1,&target,&depthView);
   auto& f=diag.f;
   bool colorNeeded=ps.slots[0]>=0,depthNeeded=ps.slots[1]>=0;
   if(!target){++f.noTarget;draw();return;}
   if(depthNeeded&&!depthView){
    static std::once_flag warn;
    std::call_once(warn,[]{logmsg("SceneDepthBuffer unavailable: no depth view on this draw");});
   }
   if(!draws++)logmsg("Custom water draw");
   if(colorNeeded||depthNeeded)updateCaptureViewport();
   if(target.Get()!=lastRT||depthView.Get()!=lastDS){
    snapshot=snapshotZ=nullptr;lastRT=target.Get();lastDS=depthView.Get();
   }
   bool fresh=false;
   if(colorNeeded&&!snapshot){
    flipReady=false;
    D3D11_RENDER_TARGET_VIEW_DESC rd{};target->GetDesc(&rd);
    snapshot=capture(target.Get(),rd.Format,false);fresh=true;
   }
   if(depthNeeded&&depthView&&!snapshotZ){
    D3D11_DEPTH_STENCIL_VIEW_DESC zd{};depthView->GetDesc(&zd);
    snapshotZ=capture(depthView.Get(),zd.Format,true);fresh=true;
   }
   const bool depthValid=snapshotZ&&(!colorNeeded||!snapshot||(captureWidth[0]==captureWidth[1]&&captureHeight[0]==captureHeight[1]));
   if((colorNeeded&&!snapshot)||(depthNeeded&&!depthValid))++f.failed;
   fresh=fresh&&((colorNeeded&&snapshot)||(depthNeeded&&depthValid));
   if(fresh){
    ++f.water;++snapshots;
    if(snapshots==1||snapshots==60||snapshots==300){
     char msg[156];sprintf_s(msg,"Water snapshot %u %ux%u samples=%u reused=%u",snapshots,captureWidth[!colorNeeded],captureHeight[!colorNeeded],depthNeeded?scene.samples:1,reused);logmsg(msg);
    }
   }else if(colorNeeded||depthNeeded){++f.reuse;++reused;}
   f.width=captureWidth[!colorNeeded];f.height=captureHeight[!colorNeeded];
   S* colorView=snapshot;
   if(snapshot&&flipScreen(ps)){
    auto& src=snapshot==croppedColor.srv.Get()?croppedColor:screen;
    if(!flipReady&&flipped.make(d.Get(),src.w,src.h,src.format,src.format,{},true))
     flipReady=blit(src,flipped,true)!=nullptr;
    if(flipReady)colorView=flipped.srv.Get();
    static std::once_flag firstFlip;
    std::call_once(firstFlip,[&]{logmsg(flipReady?"ScreenBuffer vertical flip active":"ScreenBuffer flip unavailable, using native color");});
   }
   S* views[]={colorView,depthValid?snapshotZ:nullptr,ps.slots[2]>=0?currentSky():nullptr};
   if(ps.slots[2]>=0&&!views[2]){
    static std::once_flag warn;
    std::call_once(warn,[]{logmsg("SkyCube waiting for a compatible sky draw");});
   }
   static std::atomic_uint reported{};
   UINT available=0;
   for(int i=0;i<3;i++)if(ps.slots[i]>=0&&views[i])available|=1u<<i;
   if(available&&!(reported.fetch_or(1u<<available)&(1u<<available))){
    char line[128];sprintf_s(line,"Bound ScreenBuffer=%d SceneDepthBuffer=%d SkyCube=%d",
     available&1?ps.slots[0]:-1,available&2?ps.slots[1]:-1,available&4?ps.slots[2]:-1);logmsg(line);
   }
   Ref<S> oldViews[4];Ref<ID3D11SamplerState> oldSamplers[4];
   for(int i=0;i<3;i++)if(ps.slots[i]>=0&&views[i]){
    UINT slot=ps.slots[i];
    c->PSGetShaderResources(slot,1,&oldViews[i]);c->PSGetSamplers(slot,1,&oldSamplers[i]);
    c->PSSetShaderResources(slot,1,&views[i]);
    c->PSSetSamplers(slot,1,(i==1?point:linear).GetAddressOf());
   }
   PlaneState pv,pp;
   Ref<V> vs;c->VSGetShader(&vs,nullptr,nullptr);
   bool patchedV=bindPlanes(info(vs.Get()),true,pv,sharedPlanes),patchedP=bindPlanes(ps,false,pp,sharedPlanes);
   draw();++f.visible;
   if(patchedV)c->VSSetConstantBuffers1(0,1,pv.original.GetAddressOf(),&pv.start,&pv.count);
   if(patchedP)c->PSSetConstantBuffers1(1,1,pp.original.GetAddressOf(),&pp.start,&pp.count);
   for(int i=0;i<3;i++)if(ps.slots[i]>=0&&views[i]){
    UINT slot=ps.slots[i];
    c->PSSetShaderResources(slot,1,oldViews[i].GetAddressOf());
    c->PSSetSamplers(slot,1,oldSamplers[i].GetAddressOf());
   }
   if(nativeTerrain&&nativeReady&&active)nativeDraw(10,draw);
   return;
  }
  Ref<V> vs;c->VSGetShader(&vs,nullptr,nullptr);
  auto vi=info(vs.Get());
  bool trans=ps.glass>=0;
  int vo=trans?vi.glass:vi.opaque,po=trans?ps.glass:ps.opaque;
  Ref<Z> ds;R* rt[8]{};c->OMGetRenderTargets(8,rt,&ds);
  UINT nr=8;while(nr&&!rt[nr-1])--nr;
  auto& stats=diag.f;
  if(po>=0&&vo<0)++stats.badPair;
  if(!nr||!rt[0]||!ds){
   ++stats.noTarget;
   S* saved[5]{};c->PSGetShaderResources(3,5,saved);
   for(int i=0;i<5;i++)if(ps.mask&(1<<i))c->PSSetShaderResources(3+i,1,white.srv.GetAddressOf());
   draw();c->PSSetShaderResources(3,5,saved);
   for(auto x:saved)if(x)x->Release();
   for(auto x:rt)if(x)x->Release();
   return;
  }
  if(stats.rt&&(stats.rt!=rt[0]||stats.ds!=ds.Get()))++stats.targetChanges;
  stats.rt=rt[0];stats.ds=ds.Get();
  if(!draws++)logmsg("Custom world draw");
  S* before[5]{};c->PSGetShaderResources(3,5,before);
  S* after[5]{};std::copy_n(before,5,after);
  const bool water=trans&&(ps.mask&3)==3;
  if(water&&snapshot&&snapshotZ&&lastRT==rt[0]&&lastDS==ds.Get()){
   after[0]=snapshot;after[1]=snapshotZ;++reused;++stats.reuse;
  }else if(ps.mask&3){
   snapshot=snapshotZ=nullptr;
   D3D11_RENDER_TARGET_VIEW_DESC rd;rt[0]->GetDesc(&rd);
   D3D11_DEPTH_STENCIL_VIEW_DESC zd;ds->GetDesc(&zd);
   if(ps.mask&1)after[0]=capture(rt[0],rd.Format,false);
   if(ps.mask&2)after[1]=capture(ds.Get(),zd.Format,true);
   if(water){
    snapshot=after[0];snapshotZ=after[1];lastRT=rt[0];lastDS=ds.Get();
    ++stats.water;if(!snapshot||!snapshotZ)++stats.failed;
    if(++snapshots==1||snapshots==60||snapshots==300){
     char line[200];sprintf_s(line,"Water snapshot %u screen=%ux%u depth=%ux%u samples=%u reused=%u",snapshots,
      snapshot?screen.w:0,snapshot?screen.h:0,
      snapshotZ?scene.w:0,snapshotZ?scene.h:0,scene.samples,reused);logmsg(line);
    }
   }
  }
  if(!tried&&(po>=0||(ps.mask&28))){
   tried=true;
   for(UINT bits:{depthBits,16u}){
    if(maps[0].init(d.Get(),bits)&&maps[1].init(d.Get(),bits)){
     shadowOK=true;maps[1-write].clear(c.Get());
     if(bits!=depthBits)logmsg("Shadow allocation fell back to D16");
     break;
    }
    maps[0]={};maps[1]={};
    if(bits==16)break;
   }
   if(!shadowOK)logmsg("Shadow allocation failed, using white fallback");
  }
  bool submitted=false;
  auto visibleDraw=[&]{
   for(int i=0;i<5;i++)if((ps.mask&(1<<i))&&!after[i])after[i]=white.srv.Get();
   ID3D11SamplerState* saved[5]{};
   c->PSGetSamplers(3,5,saved);
   for(int i=0;i<5;i++)if(ps.mask&(1<<i))c->PSSetSamplers(i+3,1,point.GetAddressOf());
   c->PSSetShaderResources(3,5,after);draw();c->PSSetShaderResources(3,5,before);
   c->PSSetSamplers(3,5,saved);for(auto s:saved)if(s)s->Release();
   ++stats.visible;submitted=true;
  };
  if(shadowOK){
   auto&prev=maps[1-write];auto&out=maps[write];
   if(ps.mask&4)after[2]=terrainDepth&&!validHistory?white.srv.Get():prev.solid.srv.Get();
   if(ps.mask&8)after[3]=prev.all.srv.Get();
   if(ps.mask&16)after[4]=prev.color.srv.Get();
   if(partial&&vo>=0&&po>=0&&vertex.begin(c.Get(),d.Get(),true,vo)&&pixel.begin(c.Get(),d.Get(),false,po)){
    // Preserve the actual caster camera and sun constants on the GPU.
    if(vi.history&&!trans&&!captured){
     slice(history[write].Get(),0,vertex.buf.Get(),vo-48,16);
     slice(history[write].Get(),16,vertex.buf.Get(),vo-16,16);
     captured=true;
    }
    if(trans)++stats.glass;
    else {
     ++stats.solid;
     if(vi.history&&vo==112)++stats.inst;
     if(stats.offset>=0&&stats.offset!=vo)++stats.layoutChanges;
     stats.offset=vo;
     if(stats.solid==1){
      stats.firstVS=vertex.start;stats.vsLen=vertex.len;
      stats.firstPS=pixel.start;stats.psLen=pixel.len;
     }
    }
    // Submit terrain before binding any shadow state for this section.
    if(vi.history&&!trans&&validHistory)
     slice(vertex.visible.Get(),vo-32,history[1-write].Get(),0,32);
    if(vi.history&&!trans&&stats.solid==1)diag.sample(d.Get(),c.Get(),vertex,pixel,vo,po);
    c->VSSetConstantBuffers(0,1,vertex.visible.GetAddressOf());
    c->PSSetConstantBuffers(1,1,pixel.visible.GetAddressOf());
    visibleDraw();
    if(trans)++glassDraws;else {++solidDraws;hasSolid=true;}
    if(!active){out.clear(c.Get());active=true;}
    D3D11_VIEWPORT vp[16];UINT n=16;c->RSGetViewports(&n,vp);
    bool verify=!trans&&stats.solid==1;
    Ref<B> expectedV,expectedP;
    if(verify){
     expectedV=vertex.old;expectedP=pixel.old;
     if(n){stats.width=UINT(vp[0].Width);stats.height=UINT(vp[0].Height);}
    }
    Ref<ID3D11RasterizerState> rs;c->RSGetState(&rs);
    Ref<ID3D11DepthStencilState> zs;UINT ref;c->OMGetDepthStencilState(&zs,&ref);
    Ref<ID3D11BlendState> bs;FLOAT factor[4];UINT mask;c->OMGetBlendState(&bs,factor,&mask);
    c->RSSetState(raster.Get());c->OMSetDepthStencilState(depth.Get(),0);c->OMSetBlendState(nullptr,nullptr,~0u);
    for(int tile=0;tile<(terrainDepth?1:3);tile++){
     D3D11_VIEWPORT v{float(tile*tileSize),0,float(tileSize),float(tileSize),0,1};c->RSSetViewports(1,&v);
     vertex.set(c.Get(),true,vo,tile);pixel.set(c.Get(),false,po,tile);
     if(!trans){c->OMSetRenderTargets(0,nullptr,out.solid.ds.Get());draw();++replays;}
     if(terrainDepth)continue;
     c->OMSetRenderTargets(1,out.color.rt.GetAddressOf(),out.all.ds.Get());draw();++replays;
    }
    c->OMSetRenderTargets(nr,rt,ds.Get());c->RSSetViewports(n,vp);
    c->RSSetState(rs.Get());c->OMSetDepthStencilState(zs.Get(),ref);c->OMSetBlendState(bs.Get(),factor,mask);
    vertex.restore(c.Get(),true);pixel.restore(c.Get(),false);
    if(verify){
     Ref<R> current;Ref<Z> depthView;Ref<B> v,p;
     UINT vs=0,vl=0,psStart=0,pl=0;
     c->OMGetRenderTargets(1,&current,&depthView);
     c->VSGetConstantBuffers1(0,1,&v,&vs,&vl);c->PSGetConstantBuffers1(1,1,&p,&psStart,&pl);
     if(current.Get()!=rt[0]||depthView!=ds||v!=expectedV||p!=expectedP||vs!=vertex.start||vl!=vertex.len||psStart!=pixel.start||pl!=pixel.len)++stats.restoration;
    }
   }else if(po>=0&&++stats.miss&&++skipped==1){
    char line[160];sprintf_s(line,"Caster skipped: VS b0 offset=%d PS b1 offset=%d partial=%d VS bound=%d PS bound=%d",vo,po,int(partial),int(vertex.old.Get()!=nullptr),int(pixel.old.Get()!=nullptr));logmsg(line);
   }
  }
  if(!submitted)visibleDraw();
  for(auto x:before)if(x)x->Release();
  for(auto x:rt)if(x)x->Release();
 }
};
#include "d3d12.inc"
#include "shared.inc"
static Engine* engine;
static std::recursive_mutex lock;
static thread_local bool busy;
template<typename F>void dispatch(C*c,F fn){
 if(busy||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE){fn();return;}
 Ref<P> pixel;c->PSGetShader(&pixel,nullptr,nullptr);
 auto a=info(pixel.Get());
 if(nativeTerrain&&a.history!=4&&a.history!=6){
  std::lock_guard guard(lock);
  if(engine&&static_cast<C*>(engine->c.Get())==c&&engine->surfaceTarget){
   busy=true;engine->beforeOtherDraw(a);busy=false;
  }
 }
 // Sky shares both standard cloud pixel shaders. Require the cloud vertex stage too.
 if((nativeTerrain||terrainDepth)&&cloudShader(a)){
  Ref<V> vertex;c->VSGetShader(&vertex,nullptr,nullptr);
  Info vi=info(vertex.Get());
  if(nativeTerrain&&vi.history==11)a.history=11;
  else if(vi.history==3)a.mask=vi.mask;
  else{fn();return;}
 }
 if(nativeTerrain&&a.history==12){
  Ref<V> vs;c->VSGetShader(&vs,nullptr,nullptr);
  if(info(vs.Get()).history!=9){fn();return;}
 }else if(nativeTerrain&&a.history>=4&&a.history!=11&&!(a.history==14&&a.skyControl[0]>=0)){
  Ref<V> vs;c->VSGetShader(&vs,nullptr,nullptr);
  Info vi=info(vs.Get());
  if((a.history&1)||vi.history!=a.history+1){fn();return;}
  a.mask=vi.mask; // Native VS layout, including instanced terrain
 }
 if(nativeTerrain?(!waterShader(a)&&!cloudShader(a)&&a.history<4):(!a.mask&&a.opaque<0&&a.glass<0&&!cloudShader(a))){fn();return;}
 std::lock_guard guard(lock);
 busy=true;
 if(!engine||static_cast<C*>(engine->c.Get())!=c){
  delete engine;engine=new Engine;
  if(!engine->init(c)){delete engine;engine=nullptr;logmsg("Context init failed");}
 }
 if(engine)engine->run(a,fn);else fn();
 busy=false;
}
using U=UINT;
#define DRAW(i,name,args,call) static void STDMETHODCALLTYPE name args{dispatch(c,[&]{reinterpret_cast<decltype(&name)>(live[i]) call;});}
DRAW(12,indexed,(C*c,U n,U s,INT b),(c,n,s,b))
DRAW(13,simple,(C*c,U n,U s),(c,n,s))
DRAW(21,inst,(C*c,U n,U k,U s,U i),(c,n,k,s,i))
DRAW(20,indexInst,(C*c,U n,U k,U s,INT b,U i),(c,n,k,s,b,i))
DRAW(40,indirect,(C*c,B*b,U o),(c,b,o))
DRAW(39,indexIndirect,(C*c,B*b,U o),(c,b,o))
#define CREATE(name,Ty) static HRESULT(STDMETHODCALLTYPE*orig##name)(D*,const void*,SIZE_T,ID3D11ClassLinkage*,Ty**); \
 static HRESULT STDMETHODCALLTYPE name(D*d,const void*p,SIZE_T n,ID3D11ClassLinkage*l,Ty**out){auto h=orig##name(d,p,n,l,out);if(SUCCEEDED(h)&&out)identify(p,n,*out);return h;}
CREATE(makeV,V)
CREATE(makeP,P)
static HRESULT(STDMETHODCALLTYPE*origPresent)(IDXGISwapChain*,U,U);
static HRESULT(STDMETHODCALLTYPE*origPresent1)(IDXGISwapChain1*,U,U,const DXGI_PRESENT_PARAMETERS*);
static void boundary(IDXGISwapChain*s,U flags){
 if(flags&DXGI_PRESENT_TEST)return;
 std::lock_guard guard(lock);Ref<D>d;
 static bool seen11=false,seen12=false;
 if(SUCCEEDED(s->GetDevice(IID_PPV_ARGS(&d)))){
  if(!seen11){logmsg("Observed D3D11 swap chain");seen11=true;}
  if(engine&&d==engine->d)engine->present();
 }else if(!seen12){
  Ref<ID3D12Device> dx12;
  if(SUCCEEDED(s->GetDevice(IID_PPV_ARGS(&dx12)))){
   seen12=true;
   logmsg("Observed D3D12 swap chain");
  }
 }
}
static thread_local bool presenting;
static HRESULT STDMETHODCALLTYPE present(IDXGISwapChain*s,U i,U f){
 if(presenting)return origPresent(s,i,f);
 presenting=true;boundary(s,f);auto hr=origPresent(s,i,f);presenting=false;return hr;
}
static HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1*s,U i,U f,const DXGI_PRESENT_PARAMETERS*p){
 if(presenting)return origPresent1(s,i,f,p);
 presenting=true;boundary(s,f);auto hr=origPresent1(s,i,f,p);presenting=false;return hr;
}
template<class A,class F>bool hook(A*obj,int slot,F fn,F&old){
 void**p=(*reinterpret_cast<void***>(obj))+slot;
 DWORD prev;if(!VirtualProtect(p,sizeof(void*),PAGE_READWRITE,&prev))return false;
 old=reinterpret_cast<F>(*p);
 InterlockedExchangePointer(p,reinterpret_cast<void*>(fn));VirtualProtect(p,sizeof(void*),prev,&prev);return true;
}
// The runtime rewrites its own dispatch entries on Map and state swaps.
// Retain its live table for forwarding each draw.
static void bindContext(ID3D11DeviceChild*shader){
 if(mode!=Mode::standalone)return;
 static std::mutex mutex;std::lock_guard guard(mutex);
 if(live)return;
 Ref<D>d;shader->GetDevice(&d);Ref<C>c;d->GetImmediateContext(&c);
 Ref<ID3D11DeviceContext4> latest;
 if(FAILED(c.As(&latest))||static_cast<C*>(latest.Get())!=c.Get()){
  static std::once_flag once;
  std::call_once(once,[]{logmsg("Unable to attach: incompatible immediate context");});
  return;
 }
 static void* table[149];
 auto ptr=reinterpret_cast<void***>(c.Get());
 live=*ptr;
 forwardContext(table,live);
 table[12]=(void*)indexed;table[13]=(void*)simple;table[20]=(void*)indexInst;
 table[21]=(void*)inst;table[39]=(void*)indexIndirect;table[40]=(void*)indirect;
 InterlockedExchangePointer(reinterpret_cast<void**>(ptr),table);
 logmsg("Attached to matching immediate context");
}
static bool setup(D*d,C*c,IDXGISwapChain*s){
 Ref<IDXGISwapChain1>s1;s->QueryInterface(IID_PPV_ARGS(&s1));
 #define H(o,i,f) hook(o,i,f,orig##f)
 return H(d,12,makeV)&&H(d,15,makeP)&&hook(s,8,present,origPresent)&&(!s1||hook(s1.Get(),22,present1,origPresent1));
}
static DWORD WINAPI start(void*arg){
 if(!standaloneRequested())return 0;
 selectMode();
 bool warp=arg!=nullptr;
 HWND hwnd=CreateWindowExW(0,L"STATIC",L"CB11",WS_POPUP,0,0,32,32,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
 if(!hwnd){logmsg("Could not create D3D11 initialization window");return 1;}
 DXGI_SWAP_CHAIN_DESC sd{};sd.BufferDesc.Width=32;sd.BufferDesc.Height=32;sd.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
 sd.SampleDesc.Count=1;sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;sd.BufferCount=2;sd.OutputWindow=hwnd;sd.Windowed=TRUE;sd.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
 Ref<D>d;Ref<C>c;Ref<IDXGISwapChain>s;
 auto hr=D3D11CreateDeviceAndSwapChain(nullptr,warp?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&sd,&s,&d,nullptr,&c);
 bool ok=SUCCEEDED(hr)&&setup(d.Get(),c.Get(),s.Get());
 logmsg(ok?"Custom Buffers v6 D3D11 callbacks installed; waiting for custom materials":"D3D11 setup failed");
 s.Reset();DestroyWindow(hwnd);
#ifndef TEST
 if(ok||gameHost){scanScreenMaterials();finishScreenScan();}
#endif
 return !ok;
}
extern "C" __declspec(dllexport) void CB11_Stats(UINT*out){if(out){out[0]=hits;out[1]=draws;out[2]=replays;out[3]=copies;}}
#ifndef TEST
// The immutable ZIP remains owned by the DLL. A pack-aware host can
// consume these bytes directly, without a second distribution file.
extern "C" __declspec(dllexport) const void* CB11_GetPack(DWORD* length){
 if(!length)return nullptr;
 *length=0;
 auto resource=FindResourceW(module,MAKEINTRESOURCEW(101),MAKEINTRESOURCEW(10));
 if(!resource)return nullptr;
 auto data=LockResource(LoadResource(module,resource));
 if(data)*length=SizeofResource(module,resource);
 return data;
}
BOOL WINAPI DllMain(HINSTANCE h,DWORD reason,void*){
 if(reason==DLL_PROCESS_ATTACH){
  module=h;
  wchar_t path[MAX_PATH]{};GetModuleFileNameW(nullptr,path,MAX_PATH);
  auto name=wcsrchr(path,L'\\');
  if(name&&!_wcsicmp(name+1,L"Minecraft.Windows.exe")){
   gameHost=true;
   HMODULE pin;GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&start),&pin);
   if(auto thread=CreateThread(nullptr,0,start,nullptr,0,nullptr))CloseHandle(thread);
  }
 }
 return TRUE;
}
#endif

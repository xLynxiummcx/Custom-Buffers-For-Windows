// Native Sky, SunMoon, Stars and Clouds expose the same world-space VS output.
// Reproject the original triangles for every face, including off-screen geometry.
struct SkyCubeTarget {
 Ref<T> tex;Ref<S> srv;Ref<R> rt;Ref<R> face[6];
 UINT side=0,mips=0;
 bool make(D* d,UINT size){
  if(side==size)return true;
  SkyCubeTarget next;
  D3D11_TEXTURE2D_DESC td{size,size,0,6,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},D3D11_USAGE_DEFAULT,
   D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,D3D11_RESOURCE_MISC_TEXTURECUBE|D3D11_RESOURCE_MISC_GENERATE_MIPS};
  D3D11_SHADER_RESOURCE_VIEW_DESC sd{td.Format,D3D11_SRV_DIMENSION_TEXTURECUBE};
  sd.TextureCube.MipLevels=UINT(-1);
  D3D11_RENDER_TARGET_VIEW_DESC rd{td.Format,D3D11_RTV_DIMENSION_TEXTURE2DARRAY};
  rd.Texture2DArray.ArraySize=6;
  if(FAILED(d->CreateTexture2D(&td,nullptr,&next.tex))||
     FAILED(d->CreateShaderResourceView(next.tex.Get(),&sd,&next.srv))||
     FAILED(d->CreateRenderTargetView(next.tex.Get(),&rd,&next.rt)))return false;
  next.tex->GetDesc(&td);next.mips=td.MipLevels;
  rd.Texture2DArray.ArraySize=1;
  for(UINT i=0;i<6;++i){rd.Texture2DArray.FirstArraySlice=i;if(FAILED(d->CreateRenderTargetView(next.tex.Get(),&rd,&next.face[i])))return false;}
  next.side=size;*this=std::move(next);return true;
 }
};
SkyCubeTarget cubeRead,cubeWrite;

Ref<ID3D11GeometryShader> skyGS;
Ref<B> skyParams;
UINT skyN=skySide;
UINT skyFrame=0,lastCube=0,cubeUpdates=0,skyDraws=0;
bool skyPending=false,buildingCube=false,skyFailed=false;
static bool compileSky(Ref<ID3DBlob>& code){
 const char* src=R"(
 struct In {float4 pos:SV_Position; float4 color:COLOR0;float2 uv:TEXCOORD0;float3 world:TEXCOORD3;};
 struct Out {float4 pos:SV_Position; float4 color:COLOR0;float2 uv:TEXCOORD0;float3 world:TEXCOORD3;
             uint face:SV_RenderTargetArrayIndex;};
 [maxvertexcount(18)]
 void projectSky(triangle In t[3],inout TriangleStream<Out> stream){
  [unroll] for(uint f=0;f<6;++f){
   [unroll] for(uint j=0;j<3;++j){
    float3 p=t[j].world;
    // D3D cube slices: +X -X +Y -Y +Z -Z. Clip Y points up.
    float3 v=f==0?float3(-p.z,p.y,p.x):f==1?float3(p.z,p.y,-p.x):
             f==2?float3(p.x,-p.z,p.y):f==3?float3(p.x,p.z,-p.y):
             f==4?p:float3(-p.x,p.y,-p.z);
    Out o;o.pos=float4(v.xy,.5*v.z,v.z);o.face=f;
    o.color=t[j].color;o.uv=t[j].uv;o.world=p;
    stream.Append(o);
   }
   stream.RestartStrip();
  }
 }
 )";
 Ref<ID3DBlob> err;
 if(FAILED(D3DCompile(src,strlen(src),nullptr,nullptr,nullptr,"projectSky","gs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&err))){
  logmsg(err?(char*)err->GetBufferPointer():"Sky cube shader unavailable");
  return false;
 }
 return true;
}
bool initSkyGS(){
 if(skyGS)return true;
 if(skyFailed)return false;
 Ref<ID3DBlob> code;
 if(!compileSky(code)||FAILED(d->CreateGeometryShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&skyGS))){
  skyFailed=true;logmsg("Sky cube shader unavailable");return false;
 }
 return true;
}
// Read one vec4 from the active material's ranged vertex constants. New
// dimensions take effect at a frame boundary, never mid sky pass.
void sampleSkySize(B* vs,UINT first,UINT count,int slot){
 if(skyPending||slot<0||!vs||UINT(slot)+16>count*16)return;
 D3D11_BUFFER_DESC bd{};vs->GetDesc(&bd);
 if(first*16ull+UINT(slot)+16>bd.ByteWidth)return;
 UINT offset=first*16+UINT(slot);
 if(!skyParams){
  D3D11_BUFFER_DESC read{16,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};
  if(FAILED(d->CreateBuffer(&read,nullptr,&skyParams)))return;
 }
 D3D11_BOX part{offset,0,0,offset+16,1,1};
 c->CopySubresourceRegion1(skyParams.Get(),0,0,0,0,vs,0,&part,0);
 skyPending=true;
}
void endSky(){
 if(buildingCube){
  c->GenerateMips(cubeWrite.srv.Get());
  std::swap(cubeRead,cubeWrite);
  lastCube=skyFrame;++cubeUpdates;
  if(cubeUpdates==1||cubeUpdates%120==0){
   char msg[160];sprintf_s(msg,"Sky cube frame=%u side=%u interval=8 draws=%u",skyFrame,cubeRead.side,skyDraws);logmsg(msg);
  }
 }
 buildingCube=false;skyDraws=0;++skyFrame;
 if(!skyPending)return;
 D3D11_MAPPED_SUBRESOURCE m{};
 HRESULT hr=c->Map(skyParams.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
 if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return;
 skyPending=false;
 if(FAILED(hr))return;
 float a[4];memcpy(a,m.pData,sizeof a);c->Unmap(skyParams.Get(),0);
 float side=a[0];
 if(side>=8&&side<=1024&&floorf(side)==side&&skyN!=UINT(side)){
  skyN=UINT(side);
  char msg[96];sprintf_s(msg,"Sky material SkyCubeResolution.x=%u",skyN);logmsg(msg);
 }
}
template<typename F>void replaySky(F draw){
 Ref<ID3D11GeometryShader> gs;c->GSGetShader(&gs,nullptr,nullptr);
 D3D11_PRIMITIVE_TOPOLOGY top;c->IAGetPrimitiveTopology(&top);
 if(gs||(top!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST&&top!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP))return;
 Ref<Z> ds;R* targets[8]{};c->OMGetRenderTargets(8,targets,&ds);
 UINT nr=8;while(nr&&!targets[nr-1])--nr;
 if(!targets[0]){for(auto t:targets)if(t)t->Release();return;}
 if(!skyDraws){
  const float clear[4]{};
  buildingCube=(!cubeUpdates||skyFrame-lastCube>=8)&&initSkyGS()&&cubeWrite.make(d.Get(),skyN);
  if(buildingCube)c->ClearRenderTargetView(cubeWrite.rt.Get(),clear);
 }
 ++skyDraws;
 Ref<ID3D11RasterizerState> rs;c->RSGetState(&rs);
 D3D11_VIEWPORT old[16];UINT n=16;c->RSGetViewports(&n,old);
 auto target=[&](R* rt,UINT width,UINT height){
  D3D11_VIEWPORT vp{0,0,float(width),float(height),0,1};
  c->OMSetRenderTargets(1,&rt,nullptr);c->RSSetViewports(1,&vp);
 };
 // Retain the game's original VS, PS, textures and layer blending.
 c->RSSetState(raster.Get());

 if(buildingCube){
  target(cubeWrite.rt.Get(),skyN,skyN);
  c->GSSetShader(skyGS.Get(),nullptr,0);draw();c->GSSetShader(nullptr,nullptr,0);
 }
 c->RSSetState(rs.Get());c->RSSetViewports(n,old);
 c->OMSetRenderTargets(nr,targets,ds.Get());
 for(auto t:targets)if(t)t->Release();
}

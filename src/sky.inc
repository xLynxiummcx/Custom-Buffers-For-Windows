struct SkyCubeTarget {
 Ref<T> tex;Ref<S> srv;Ref<R> face[6];
 UINT side=0,mips=0;
 bool make(D* d,UINT size){
  if(side==size && srv)return true;
  // psmod GlHooks.cpp: prefer half float and fall back to normalized RGBA.
  return create(d,size,DXGI_FORMAT_R16G16B16A16_FLOAT) ||
         create(d,size,DXGI_FORMAT_R8G8B8A8_UNORM);
 }
 bool create(D* d,UINT size,DXGI_FORMAT format){
  UINT support=0;
  constexpr UINT required=D3D11_FORMAT_SUPPORT_TEXTURECUBE|D3D11_FORMAT_SUPPORT_MIP_AUTOGEN|
      D3D11_FORMAT_SUPPORT_RENDER_TARGET|D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
  if(FAILED(d->CheckFormatSupport(format,&support))||(support&required)!=required)return false;
  SkyCubeTarget next;
  D3D11_TEXTURE2D_DESC td{size,size,0,6,format,{1,0},D3D11_USAGE_DEFAULT,
   D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,D3D11_RESOURCE_MISC_TEXTURECUBE|D3D11_RESOURCE_MISC_GENERATE_MIPS};
  D3D11_SHADER_RESOURCE_VIEW_DESC sd{td.Format,D3D11_SRV_DIMENSION_TEXTURECUBE};
  sd.TextureCube.MipLevels=UINT(-1);
  D3D11_RENDER_TARGET_VIEW_DESC rd{td.Format,D3D11_RTV_DIMENSION_TEXTURE2DARRAY};
  if(FAILED(d->CreateTexture2D(&td,nullptr,&next.tex))||
     FAILED(d->CreateShaderResourceView(next.tex.Get(),&sd,&next.srv)))return false;
  next.tex->GetDesc(&td);next.mips=td.MipLevels;
  rd.Texture2DArray.ArraySize=1;
  for(UINT i=0;i<6;++i){rd.Texture2DArray.FirstArraySlice=i;if(FAILED(d->CreateRenderTargetView(next.tex.Get(),&rd,&next.face[i])))return false;}
  next.side=size;*this=std::move(next);return true;
 }
};
// Keep the published view independent of the six capture targets.
SkyCubeTarget cubeRead,cubeCapture;
static constexpr UINT skyInterval=8;
UINT skyFrame=0,lastCube=UINT(-1),cubeUpdates=0,skyDraws=0;
UINT failedSkyFrames=0,skyRetries=0;
bool skyDirty=false,skyFailed=false;

// Sample one completed capture after each pack switch. Never wait for the GPU.
Ref<T> skyCheck;
bool skyChecked=false;
void queueSkyCheck(){
 if(skyCheck||skyChecked)return;
 D3D11_TEXTURE2D_DESC td{};cubeRead.tex->GetDesc(&td);
 td.BindFlags=td.MiscFlags=0;td.MipLevels=1;
 td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
 if(FAILED(d->CreateTexture2D(&td,nullptr,&skyCheck))){skyChecked=true;return;}
 for(UINT f=0;f<6;f++)c->CopySubresourceRegion(skyCheck.Get(),f,0,0,0,cubeRead.tex.Get(),f*cubeRead.mips,nullptr);
}
void pollSkyCheck(){
 if(!skyCheck)return;
 D3D11_TEXTURE2D_DESC td{};skyCheck->GetDesc(&td);
 const bool halfFloat=td.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
 const int n=int(td.Width);
 using Color=std::array<float,3>;
 std::map<std::array<int,3>,Color> edges;
 UINT64 hashes[6]{};UINT empty=0,count=0;
 float peak=0,total=0;
 for(int f=0;f<6;f++){
  D3D11_MAPPED_SUBRESOURCE m{};
  HRESULT hr=c->Map(skyCheck.Get(),f,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
  if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return;
  if(FAILED(hr)){skyCheck.Reset();skyChecked=true;return;}
  for(int j=0;j<n;j++)for(int i=0;i<n;i++){
   auto p=static_cast<const BYTE*>(m.pData)+j*m.RowPitch+i*(halfFloat?8:4);
   for(int b=0;b<(halfFloat?8:4);b++)hashes[f]=hashes[f]*131+p[b];
   auto sample=[&](int b){
    return halfFloat?DirectX::PackedVector::XMConvertHalfToFloat(reinterpret_cast<const unsigned short*>(p)[b]):float(p[b])/255;
   };
   empty+=sample(3)<0.5f;
   if(i&&j&&i<n-1&&j<n-1)continue;
   Color rgb={sample(0),sample(1),sample(2)};
   auto edge=[&](int x,int y){
    std::array<int,3> dirs[]={{n,y,-x},{-n,y,x},{x,n,-y},{x,-n,y},{x,y,n},{-x,y,-n}};
    auto [it,added]=edges.emplace(dirs[f],rgb);
    if(added)return;
    float delta=0;
    for(int b=0;b<3;b++)delta=std::max(delta,fabsf(rgb[b]-it->second[b]));
    peak=std::max(peak,delta);total+=delta;++count;
   };
   if(!i||i==n-1)edge(i?n:-n,n-1-2*j);
   if(!j||j==n-1)edge(2*i+1-n,j?-n:n);
  }
  c->Unmap(skyCheck.Get(),f);
 }
 std::sort(hashes,hashes+6);
 int distinct=int(std::unique(hashes,hashes+6)-hashes);
 char line[192];sprintf_s(line,"SkyCube check distinct=%d/6 transparent=%u edges=%u mean=%.5f peak=%.5f",distinct,empty,count,count?total/count:0,peak);
 logmsg(line);
 skyCheck.Reset();skyChecked=true;
}
void resetSky(){
 skyCheck.Reset();skyChecked=false;
 cubeRead={};cubeCapture={};
 lastCube=UINT(-1);
 cubeUpdates=skyDraws=failedSkyFrames=skyRetries=0;
 skyDirty=skyFailed=false;
}
bool beginSkyUpdate(){
 if(skyFailed)return false;
 if(lastCube!=UINT(-1)&&lastCube!=skyFrame&&skyFrame-lastCube<skyInterval)return false;
 lastCube=skyFrame;
 if(cubeCapture.make(d.Get(),skySide)&&cubeRead.make(d.Get(),skySide)){
  D3D11_TEXTURE2D_DESC a{},b{};
  cubeRead.tex->GetDesc(&a);cubeCapture.tex->GetDesc(&b);
  if(a.Format==b.Format)return true;
  cubeCapture={};cubeRead={};
 }
 skyFailed=true;
 logmsg("SkyCube allocation failed, retry scheduled");
 return false;
}
S* currentSky(){
 return skyFailed?nullptr:cubeRead.srv.Get();
}
void endSky(){
 pollSkyCheck();
 if(skyDirty&&currentSky()){
  ++cubeUpdates;
  if(cubeUpdates==2)queueSkyCheck();
  if(cubeUpdates==1||cubeUpdates%120==0){
   char msg[160];sprintf_s(msg,"PSMod SkyCube frame=%u side=%u interval=%u draws=%u",skyFrame,skySide,skyInterval,skyDraws);
   logmsg(msg);
  }
 }
 skyDirty=false;skyDraws=0;
 if(skyFailed){
  UINT interval=std::min(300u*(skyRetries+1),3000u);
  if(++failedSkyFrames>=interval){
   failedSkyFrames=0;++skyRetries;skyFailed=false;
  }
 }else failedSkyFrames=0;
 ++skyFrame;
}

// Only the DX12 preview uses a geometry shader for its native sky pairs.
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

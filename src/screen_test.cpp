#include "mod.cpp"
#include <fstream>
#define REQUIRE(x) if(!(x)){printf("FAIL line %d %s\n",__LINE__,#x);return 1;}
int wmain(int argc,wchar_t** argv){
 // With no arguments run the synthetic WARP suite only.
 const bool shared=argc>1 && !wcscmp(argv[1],L"--shared");
 if(shared){
  REQUIRE(CB11_SharedRenderer_v2());
  REQUIRE(!standaloneRequested());
 }else{
  REQUIRE(claim(Mode::standalone));
  REQUIRE(!CB11_SharedRenderer_v2());
 }
 selectMode();REQUIRE(flipMode==2);
 Ref<D>d;Ref<C>c;
 REQUIRE(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c)));
 BufferShaders shaders;
 if(shared){REQUIRE(Engine::compileBuffers(shaders));}
 Engine e{};REQUIRE(e.init(c.Get(),shared?&shaders:nullptr));
 if(shared){
  float values[36]{};values[28]=0.125f;values[32]=768;
  D3D11_BUFFER_DESC desc{sizeof(values),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  D3D11_SUBRESOURCE_DATA init{values};
  Ref<B> frame,read;
  REQUIRE(SUCCEEDED(d->CreateBuffer(&desc,&init,&frame)));
  auto packed=e.packPlanes(frame.Get());REQUIRE(packed);
  desc={32,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};
  REQUIRE(SUCCEEDED(d->CreateBuffer(&desc,nullptr,&read)));
  c->CopyResource(read.Get(),packed);
  D3D11_MAPPED_SUBRESOURCE mapped{};
  REQUIRE(SUCCEEDED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped)));
  auto data=static_cast<float*>(mapped.pData);
  bool valid=data[0]==values[28] && data[1]==values[32] && data[4]==values[32];
  c->Unmap(read.Get(),0);
  REQUIRE(valid);
  puts("PASS shared NearFar.xy and separate far plane");
 }
 Tex target;REQUIRE(target.make(d.Get(),64,64,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true));
 c->OMSetRenderTargets(1,target.rt.GetAddressOf(),nullptr);
 auto verify=[&](P* p,int slot){
  if(info(p).slots[0]!=slot)return false;
  c->PSSetShader(p,nullptr,0);
  bool bound=false;
  e.run(info(p),[&](){Ref<S> s;c->PSGetShaderResources(slot,1,&s);bound=s&&s.Get()==e.flipped.srv.Get()&&e.flipReady;});
  Ref<S> after;c->PSGetShaderResources(slot,1,&after);
  return bound&&!after;
 };
 for(int arg=shared?2:1;arg<argc;arg++){
  std::ifstream in(std::filesystem::path(argv[arg]),std::ios::binary);
  std::vector<BYTE> a((std::istreambuf_iterator<char>(in)),{});
  REQUIRE(!a.empty());
  unsigned matches=0;
  for(size_t i=0;i+32<a.size();i++)if(!memcmp(&a[i],"FSH\x05",4)){
   Record rec{};if(!parseBinding(a.data()+i,a.size()-i,rec)||rec.info.slots[0]<0)continue;
   size_t j=i+4;
   while(j+32<a.size()&&memcmp(&a[j],"DXBC",4))++j;
   REQUIRE(j+32<a.size());
   UINT size=readMaterialUint(&a[j+24]);REQUIRE(j+size<=a.size());
   Ref<P> p;REQUIRE(SUCCEEDED(d->CreatePixelShader(&a[j],size,nullptr,&p)));
   identify(&a[j],size,p.Get());
   if(scanningScreens && info(p.Get()).slots[0]<0){
    REQUIRE(!pendingScreens.empty());
    scanScreenMaterials();finishScreenScan();
    printf("Found %zu IDs\n",screenIndex.size());
   }
   REQUIRE(verify(p.Get(),rec.info.slots[0]));++matches;
  }
  REQUIRE(matches);printf("PASS material %d: %u screen stages\n",arg,matches);
 }
 // Complete discovery before testing lookups in the synthetic material index.
 if(scanningScreens){scanScreenMaterials();finishScreenScan();}
 Tex depth;REQUIRE(depth.make(d.Get(),64,64,DXGI_FORMAT_R32_TYPELESS,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_D32_FLOAT));
 c->OMSetRenderTargets(1,target.rt.GetAddressOf(),depth.ds.Get());
 // Exercise the psmod face protocol, including the camera draw on skipped frames.
 {
  const char* source="float4 main(uint id:SV_VertexID):SV_Position{return float4(id,0,0,1);}";
  Ref<ID3DBlob> code;
  REQUIRE(SUCCEEDED(D3DCompile(source,strlen(source),nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&code,nullptr)));
  Ref<V> vs;
  REQUIRE(SUCCEEDED(d->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs)));
  Info vertex{},pixel{};vertex.history=15;pixel.history=14;
  vertex.skyControl[0]=pixel.skyControl[0]=0;
  REQUIRE(SUCCEEDED(vs->SetPrivateData(tag,sizeof vertex,&vertex)));
  c->VSSetShader(vs.Get(),nullptr,0);
  D3D11_VIEWPORT view{2,3,50,50,0,1};c->RSSetViewports(1,&view);
  D3D11_BUFFER_DESC desc{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  float original[]={0,0,3,2};D3D11_SUBRESOURCE_DATA init{original};
  Ref<B> cb,staging;
  REQUIRE(SUCCEEDED(d->CreateBuffer(&desc,&init,&cb)));
  desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  REQUIRE(SUCCEEDED(d->CreateBuffer(&desc,nullptr,&staging)));
  c->VSSetConstantBuffers(0,1,cb.GetAddressOf());c->PSSetConstantBuffers(1,1,cb.GetAddressOf());
  bool valid=true;
  Ref<S> activeCube;
  for(int frame=0;frame<=27;frame++){
   if(frame==19){
    ++screenRevision;
    e.present();
    REQUIRE(!e.currentSky()&&!e.skyDirty);
   }
   pixel.skyOnly=frame>=8;
   bool refresh=frame<19?frame%8==0:(frame-19)%8==0;
   for(int layer=0;layer<2;layer++){
    int drawsThisLayer=0;
    e.run(pixel,[&]{
     int face=drawsThisLayer-1;
     ++drawsThisLayer;
     Ref<B> v,p;c->VSGetConstantBuffers(0,1,&v);c->PSGetConstantBuffers(1,1,&p);
     if(face<0){
      Ref<R> rt;c->OMGetRenderTargets(1,&rt,nullptr);
      D3D11_VIEWPORT current{};UINT n=1;c->RSGetViewports(&n,&current);
      valid&=v==cb&&p==cb&&rt==target.rt&&n==1&&memcmp(&current,&view,sizeof view)==0;
      return;
     }
     valid&=v==e.skyConstants[0][face];
     if(!pixel.skyOnly)valid&=p==e.skyConstants[1][face];
     if(face>=0)valid&=e.cubeRead.tex!=e.cubeCapture.tex;
     for(auto b:{v.Get(),p.Get()}){
      if(!b){valid=false;continue;}
      c->CopyResource(staging.Get(),b);
      D3D11_MAPPED_SUBRESOURCE mapped{};
      if(FAILED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped))){valid=false;continue;}
      auto a=static_cast<float*>(mapped.pData);
      valid&=a[0]==float(face)&&a[1]==64&&a[2]==0&&a[3]==0;
      c->Unmap(staging.Get(),0);
     }
     Ref<R> rt;c->OMGetRenderTargets(1,&rt,nullptr);
     valid&=rt.Get()==(face<0?target.rt.Get():e.cubeCapture.face[face].Get());
    });
    REQUIRE(valid&&drawsThisLayer==(refresh?7:1));
    Ref<B> restoredV,restoredP;
    c->VSGetConstantBuffers(0,1,&restoredV);c->PSGetConstantBuffers(1,1,&restoredP);
    REQUIRE(restoredV==cb&&restoredP==cb);
   }
   REQUIRE(e.skyDirty==refresh);
   Info water;water.slots[2]=9;
   e.run(water,[&]{
    Ref<S> cube;c->PSGetShaderResources(9,1,&cube);
    valid&=cube && cube.Get()==e.cubeRead.srv.Get();
   });
   REQUIRE(valid&&e.skyDirty==refresh);
   if(frame==0||frame==19){
    REQUIRE(e.currentSky()!=activeCube.Get());
    activeCube=e.currentSky();
   }
   REQUIRE(e.currentSky()==activeCube.Get());
   e.endSky();e.finishAtmosphere();
   if(frame==8||frame==27){
    REQUIRE(e.skyCheck);
    c->Flush();
    for(int attempt=0;attempt<2000&&!e.skyChecked;attempt++){
     e.pollSkyCheck();
     if(!e.skyChecked)Sleep(1);
    }
    REQUIRE(e.skyChecked);
   }
   REQUIRE(!e.skyDirty&&e.cubeRead.mips==7&&e.cubeRead.side==64);
   REQUIRE(e.cubeUpdates==UINT(1+(frame<19?frame:frame-19)/8));
  }
  c->VSSetShader(nullptr,nullptr,0);
  puts("PASS PSMod SkyCube 64px, 6 faces per layer every 8 frames, native camera, isolated capture and camera buffers, pack reset");
  e.resetSky();
  e.skyFailed=true;
  for(int i=0;i<299;i++)e.endSky();
  REQUIRE(!e.beginSkyUpdate()&&!e.currentSky());
  e.endSky();
  REQUIRE(e.beginSkyUpdate()&&e.skyRetries==1);
  e.resetSky();
 }
 REQUIRE(e.cubeRead.make(d.Get(),64));
 e.cubeUpdates=1;
 const int slots[]={11,7,13};
 const char* names[]={"ScreenBuffer","s_SceneDepthBuffer","s_SkyCubeTexture"};
 for(int mask=0;mask<8;mask++){
  std::string src="Texture2D UnrelatedScreenBuffer:register(t2);";
  std::string body="float4 main(float4 p:SV_Position):SV_Target{float4 v=UnrelatedScreenBuffer.Load(int3(p.xy,0));";
  for(int j=0;j<3;j++)if(mask&(1<<j)){
   src+=std::string(j==2?"TextureCube ":"Texture2D ")+names[j]+":register(t"+std::to_string(slots[j])+");";
   if(j==2)src+="SamplerState ss:register(s13);";
   body+=std::string("v+=")+names[j]+(j==2?".SampleLevel(ss,p.xyz,0);":".Load(int3(p.xy,0));");
  }
  src+=body+"return v;}";
  Ref<ID3DBlob>b,stripped;REQUIRE(SUCCEEDED(D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&b,nullptr)));
  REQUIRE(SUCCEEDED(D3DStripShader(b->GetBufferPointer(),b->GetBufferSize(),D3DCOMPILER_STRIP_REFLECTION_DATA,&stripped)));
  std::vector<BYTE> bytes={'F','S','H',5,0,0,0,0,0,0};
  for(int j=0;j<3;j++)if(mask&(1<<j)){
   auto name=bufferNames[j];bytes[8]++;bytes.push_back(BYTE(strlen(name)));
   bytes.insert(bytes.end(),name,name+strlen(name));
   bytes.insert(bytes.end(),{48,1,BYTE(slots[j]),0,1,0});
  }
  // Model a pack with reflection and a loader that removes it at runtime.
  UINT len=UINT(b->GetBufferSize());auto code=(BYTE*)b->GetBufferPointer();
  bytes.insert(bytes.end(),(BYTE*)&len,(BYTE*)&len+4);bytes.insert(bytes.end(),code,code+len);
  auto path=fs::path(L"test-auto.material.bin");
  {std::ofstream out(path,std::ios::binary);out.write((char*)bytes.data(),bytes.size());}
  if(mask==4){
   auto root=fs::temp_directory_path()/("cb-switch-"+std::to_string(GetCurrentProcessId()));
   auto dir=root/"resource_packs/pack/subpacks/core/renderer/materials";
   REQUIRE(fs::create_directories(dir));
   REQUIRE(refreshMaterials(materialFiles(root),true));
   Ref<P> cached;
   REQUIRE(SUCCEEDED(d->CreatePixelShader(stripped->GetBufferPointer(),stripped->GetBufferSize(),nullptr,&cached)));
   identify(stripped->GetBufferPointer(),stripped->GetBufferSize(),cached.Get());
   REQUIRE(route(cached.Get())==0);
   auto file=dir/path;
   fs::copy_file(path,file);
   REQUIRE(refreshMaterials(materialFiles(root)));
   REQUIRE(route(cached.Get())==1&&info(cached.Get()).slots[2]==slots[2]);
   REQUIRE(!refreshMaterials(materialFiles(root)));
   fs::create_directory(root/"minecraftpe");
   std::ofstream(root/"minecraftpe/global_resource_packs.json")<<"[]";
   REQUIRE(refreshMaterials(materialFiles(root)));
   REQUIRE(route(cached.Get())==1);
   fs::remove(file);
   REQUIRE(refreshMaterials(materialFiles(root)));
   REQUIRE(route(cached.Get())==0&&info(cached.Get()).slots[2]<0);
   fs::remove_all(root);
   puts("PASS pack import, stack change and removal on the same SkyCube shader");
  }
  std::vector<BYTE> scratch;indexScreenFile(path,screenIndex,scratch);
  for(auto blob:{b.Get(),stripped.Get()}){
   Ref<P> p;REQUIRE(SUCCEEDED(d->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&p)));
   identify(blob->GetBufferPointer(),blob->GetBufferSize(),p.Get());
   auto a=info(p.Get());
   for(int j=0;j<3;j++)REQUIRE(a.slots[j]==((mask&(1<<j))?slots[j]:-1));
   if(!mask)continue;
   c->PSSetShader(p.Get(),nullptr,0);
   for(auto slot:slots)c->PSSetShaderResources(slot,1,e.white.srv.GetAddressOf());
   bool good=true;
   e.run(a,[&](){
    S* expected[]={e.flipped.srv.Get(),e.snapshotZ,e.cubeRead.srv.Get()};
    for(int j=0;j<3;j++){
     Ref<S> view;c->PSGetShaderResources(slots[j],1,&view);
     if(mask&(1<<j)){
      Ref<ID3D11SamplerState> sm;c->PSGetSamplers(slots[j],1,&sm);
      if(!sm||sm.Get()!=(j==1?e.point:e.linear).Get())good=false;
     }
     if(!view||view.Get()!=((mask&(1<<j))?expected[j]:e.white.srv.Get()))good=false;
    }
   });
   REQUIRE(good);
   for(auto slot:slots){Ref<S> old;c->PSGetShaderResources(slot,1,&old);REQUIRE(old==e.white.srv);}
   if(mask==7){
    c->OMSetRenderTargets(1,target.rt.GetAddressOf(),nullptr);
    e.run(a,[&](){
     Ref<S> color,z,sky;c->PSGetShaderResources(11,1,&color);c->PSGetShaderResources(7,1,&z);c->PSGetShaderResources(13,1,&sky);
     good=color&&color.Get()==e.flipped.srv.Get()&&z==e.white.srv&&sky==e.cubeRead.srv;
    });
    REQUIRE(good);c->OMSetRenderTargets(1,target.rt.GetAddressOf(),depth.ds.Get());
   }
  }
  printf("PASS mask %d reflected and stripped\n",mask);
 }

 // Validate that advancing the viewport origin invalidates both cached captures.
 std::vector<UINT> pixels(64*64);
 for(UINT i=0;i<pixels.size();++i)pixels[i]=0xff000000u+i;
 c->OMSetRenderTargets(0,nullptr,nullptr);
 c->UpdateSubresource(target.tex.Get(),0,nullptr,pixels.data(),256,0);
 c->ClearDepthStencilView(depth.ds.Get(),D3D11_CLEAR_DEPTH,.375f,0);
 c->OMSetRenderTargets(1,target.rt.GetAddressOf(),depth.ds.Get());
 auto checkPixel=[&](Tex& t,UINT first){
  D3D11_TEXTURE2D_DESC desc{};t.tex->GetDesc(&desc);
  desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  Ref<T> st;if(FAILED(d->CreateTexture2D(&desc,nullptr,&st)))return false;
  c->CopyResource(st.Get(),t.tex.Get());D3D11_MAPPED_SUBRESOURCE m{};
  if(FAILED(c->Map(st.Get(),0,D3D11_MAP_READ,0,&m)))return false;
  bool ok=readMaterialUint((BYTE*)m.pData)==first;c->Unmap(st.Get(),0);return ok;
 };
 Info pair{};pair.slots[0]=11;pair.slots[1]=7;pair.mask=3;
 for(UINT x:{4u,19u}){
  D3D11_VIEWPORT vp{float(x),8,32,24,0,1};c->RSSetViewports(1,&vp);
  e.run(pair,[]{});
  REQUIRE(e.snapshot==e.croppedColor.srv.Get()&&e.snapshotZ==e.croppedDepth.srv.Get());
  REQUIRE(e.croppedColor.w==32&&e.croppedColor.h==24&&e.croppedDepth.w==32&&e.croppedDepth.h==24);
  REQUIRE(checkPixel(e.croppedColor,pixels[8*64+x]));
  REQUIRE(e.flipReady&&checkPixel(e.flipped,pixels[31*64+x]));
  REQUIRE(checkPixel(e.croppedDepth,0x3ec00000));
  auto count=copies.load();e.run(pair,[]{});REQUIRE(copies==count);
 }
 D3D11_VIEWPORT full{0,0,64,64,0,1};c->RSSetViewports(1,&full);e.run(pair,[]{});
 REQUIRE(e.snapshot==e.screen.srv.Get()&&e.snapshotZ==e.scene.srv.Get());
 REQUIRE(checkPixel(e.screen,pixels[0]));
 REQUIRE(e.flipReady&&checkPixel(e.flipped,pixels[63*64]));
 REQUIRE(checkPixel(e.scene,0x3ec00000));
 for(UINT mode:{0u,1u,2u}){
  flipMode=mode;
  for(bool withDepth:{false,true}){
   Info test=pair;if(!withDepth)test.slots[1]=-1;
   bool correct=false;
   e.run(test,[&](){
    Ref<S> clr;c->PSGetShaderResources(11,1,&clr);
    correct=clr.Get()==((mode==2||(mode==1&&!withDepth))?e.flipped.srv.Get():e.snapshot);
   });
   REQUIRE(correct);
  }
 }
 // Write depth only to one MSAA sample at a time. Uncovered samples
 // retain the background, just like a silhouette against the sky.
 c->ClearState();
 e.captureVP=full;
 unsigned tested=0;
 for(UINT samples:{2u,4u,8u}){
  UINT quality=0;
  if(FAILED(d->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT,samples,&quality))||!quality)continue;
  D3D11_TEXTURE2D_DESC td{64,64,1,1,DXGI_FORMAT_R32_TYPELESS,{samples,0},D3D11_USAGE_DEFAULT,D3D11_BIND_DEPTH_STENCIL};
  Ref<T> ms;REQUIRE(SUCCEEDED(d->CreateTexture2D(&td,nullptr,&ms)));
  D3D11_DEPTH_STENCIL_VIEW_DESC dd{DXGI_FORMAT_D32_FLOAT,D3D11_DSV_DIMENSION_TEXTURE2DMS};
  Ref<Z> ds;REQUIRE(SUCCEEDED(d->CreateDepthStencilView(ms.Get(),&dd,&ds)));
  D3D11_VIEWPORT vp{0,0,64,64,.375f,1};
  c->RSSetViewports(1,&vp);c->RSSetState(e.raster.Get());
  c->VSSetShader(e.tri.Get(),nullptr,0);
  c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  for(UINT sample=0;sample<samples;sample++){
   printf("MSAA %ux covered sample %u\n",samples,sample);
   c->ClearDepthStencilView(ds.Get(),D3D11_CLEAR_DEPTH,1.f,0);
   c->OMSetRenderTargets(0,nullptr,ds.Get());
   c->OMSetBlendState(nullptr,nullptr,1u<<sample);
   c->Draw(3,0);
   c->OMSetRenderTargets(0,nullptr,nullptr);
   REQUIRE(e.capture(ds.Get(),dd.Format,true)!=nullptr);
   REQUIRE(checkPixel(e.resolved,0x3ec00000));
  }
  c->ClearDepthStencilView(ds.Get(),D3D11_CLEAR_DEPTH,1.f,0);
  REQUIRE(e.capture(ds.Get(),dd.Format,true)!=nullptr);
  REQUIRE(checkPixel(e.resolved,0x3f800000));
  ++tested;
 }
 REQUIRE(tested);
 puts("PASS FlipY=2 full and cropped vertical pixel readback, native depth and all modes");
 puts("PASS linear color, point depth, viewport origin/size, readback, reuse and full target restore");
}

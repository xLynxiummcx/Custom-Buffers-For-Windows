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
 REQUIRE(e.cubeRead.make(d.Get(),32));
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
 puts("PASS FlipY=2 full and cropped vertical pixel readback, native depth and all modes");
 puts("PASS linear color, point depth, viewport origin/size, readback, reuse and full target restore");
}

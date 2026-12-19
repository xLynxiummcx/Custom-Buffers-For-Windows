 // Build both transforms once per frame. Keep the GPU model buffer on
 // the GPU and preserve the game's ranged CB bindings.
 Ref<ID3D11ComputeShader> trackCS;
 Ref<B> frameCB[2],trackOutput;
 Ref<ID3D11UnorderedAccessView> trackView;
 static constexpr UINT trackBytes=112;
 bool initTracking(ID3DBlob* code){
  if(FAILED(d->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&trackCS)))return false;
  D3D11_BUFFER_DESC bd{trackBytes,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  float empty[trackBytes/sizeof(float)]{};D3D11_SUBRESOURCE_DATA init{empty};
  for(auto& cb:frameCB)if(FAILED(d->CreateBuffer(&bd,&init,&cb)))return false;
  bd.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
  bd.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;bd.StructureByteStride=16;
  if(FAILED(d->CreateBuffer(&bd,nullptr,&trackOutput)))return false;
  D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};desc.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;desc.Buffer.NumElements=trackBytes/16;
  return SUCCEEDED(d->CreateUnorderedAccessView(trackOutput.Get(),&desc,&trackView));
 }
 // For instanced terrain, b0 contains no model matrix. Capture one
 // translation in the same register as the ordinary model, using the
 // original draw arguments so indexed and indirect base instances work.
 Ref<V> originVS;
 Ref<ID3D11GeometryShader> originGS;
 Ref<B> originStream,originCB,emptyOrigin;
 bool initOrigin(ID3DBlob* vs,ID3DBlob* gs){
  if(FAILED(d->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&originVS)))return false;
  D3D11_SO_DECLARATION_ENTRY so{0,"TEXCOORD",0,0,4,0};
  UINT stride=16;
  if(FAILED(d->CreateGeometryShaderWithStreamOutput(gs->GetBufferPointer(),gs->GetBufferSize(),&so,1,&stride,1,D3D11_SO_NO_RASTERIZED_STREAM,nullptr,&originGS)))return false;
  D3D11_BUFFER_DESC bd{192,D3D11_USAGE_DEFAULT,D3D11_BIND_STREAM_OUTPUT};
  if(FAILED(d->CreateBuffer(&bd,nullptr,&originStream)))return false;
  bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
  if(FAILED(d->CreateBuffer(&bd,nullptr,&originCB)))return false;
  float zero[48]{};D3D11_SUBRESOURCE_DATA init{zero};
  return SUCCEEDED(d->CreateBuffer(&bd,&init,&emptyOrigin));
 }
 template<typename F>bool captureOrigin(F draw){
  B* streams[4]{};c->SOGetTargets(4,streams);
  bool used=false;for(auto s:streams)if(s){s->Release();used=true;}
  if(used)return false;
  Ref<V> vs;Ref<P> ps;c->VSGetShader(&vs,nullptr,nullptr);c->PSGetShader(&ps,nullptr,nullptr);
  c->CopyResource(originStream.Get(),emptyOrigin.Get());
  // Exactly one float4 fits, even if the primitive counter resets per instance.
  UINT off=11*16;
  c->SOSetTargets(1,originStream.GetAddressOf(),&off);
  c->VSSetShader(originVS.Get(),nullptr,0);c->GSSetShader(originGS.Get(),nullptr,0);
  c->PSSetShader(nullptr,nullptr,0);
  draw();
  c->SOSetTargets(0,nullptr,nullptr);
  c->VSSetShader(vs.Get(),nullptr,0);c->GSSetShader(nullptr,nullptr,0);c->PSSetShader(ps.Get(),nullptr,0);
  c->CopyResource(originCB.Get(),originStream.Get());
  return true;
 }
 template<typename F>void trackMotion(bool instanced,F draw){
  bool fromBatch=instanced&&captureOrigin(draw);
  Ref<B> model;UINT from=0,size=0;
  c->VSGetConstantBuffers1(0,1,&model,&from,&size);
  Ref<ID3D11ComputeShader> old;
  Ref<ID3D11UnorderedAccessView> uav;
  c->CSGetShader(&old,nullptr,nullptr);
  c->CSGetUnorderedAccessViews(0,1,&uav);
  B* saved[4]{};UINT offset[4]{},length[4]{};
  c->CSGetConstantBuffers1(9,4,saved,offset,length);
  c->CSSetShader(trackCS.Get(),nullptr,0);
  B* inputs[]={lightCB[write].Get(),validHistory?frameCB[1-write].Get():nullptr,fromBatch?originCB.Get():nullptr,nullptr};
  c->CSSetConstantBuffers(9,4,inputs);
  if(model&&size>=4)c->CSSetConstantBuffers1(12,1,model.GetAddressOf(),&from,&size);
  if(!instanced&&model&&size>=12)c->CSSetConstantBuffers1(11,1,model.GetAddressOf(),&from,&size);
  c->CSSetUnorderedAccessViews(0,1,trackView.GetAddressOf(),nullptr);
  c->Dispatch(1,1,1);
  c->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
  c->CSSetShader(old.Get(),nullptr,0);
  for(UINT i=0;i<4;i++){
   if(saved[i]){
    c->CSSetConstantBuffers1(9+i,1,&saved[i],&offset[i],&length[i]);saved[i]->Release();
   }else c->CSSetConstantBuffers(9+i,1,&saved[i]);
  }
  c->CopyResource(frameCB[write].Get(),trackOutput.Get());
 }
 // Each map owns the light vector used to render it. Do not change a
 // projection halfway through a frame if the sky arrives after terrain.
 static constexpr UINT nativeSide=1536;
 Ref<ID3D11GeometryShader> castGS[2],sunGS,glassGS;
 Ref<P> glassPS;
 Ref<P> receivePS[2],cutPS;
 Ref<P> recordPS[2],terrainPS[2],shadePS;
 UINT fusedDraws=0;
 Ref<ID3D11BlendState> lastTerrainBlend;
 Ref<ID3D11DepthStencilState> lastTerrainDepth;
 bool blendCompatible=false,depthCompatible=false;
 // D3D11 state objects are immutable. Retain the last pair to avoid
 // repeated descriptor queries and prevent address reuse after release.
 bool canCombine(ID3D11BlendState* blend,ID3D11DepthStencilState* zs){
  if(blend&&blend!=lastTerrainBlend.Get()){
   lastTerrainBlend=blend;
   D3D11_BLEND_DESC desc{};blend->GetDesc(&desc);
   blendCompatible=!desc.IndependentBlendEnable&&!desc.AlphaToCoverageEnable&&!desc.RenderTarget[0].BlendEnable&&
                   desc.RenderTarget[0].RenderTargetWriteMask==D3D11_COLOR_WRITE_ENABLE_ALL;
  }
  if(zs&&zs!=lastTerrainDepth.Get()){
   lastTerrainDepth=zs;
   D3D11_DEPTH_STENCIL_DESC desc{};zs->GetDesc(&desc);
   depthCompatible=desc.DepthEnable&&desc.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL;
  }
  return (!blend||blendCompatible)&&(!zs||depthCompatible);
 }
 Tex surfaces,receiverDepth;
 Ref<R> surfaceTarget;
 Ref<Z> surfaceDepth;
 bool currentSolids=true;
 UINT resolvedGroups=0,interleavedDraws=0,mergedBreaks=0,firstResolveCount=0;
 bool intervening=false;
 Ref<ID3D11DepthStencilState> equalDepth;
 Ref<ID3D11BlendState> dim;
 Ref<B> sunStream,lightCB[2];
 bool nativeReady=false,attempted=false,skySeen=false;
 UINT nativeReceivers=0,sunCount=0,alphaCount=0;
 Ref<B> lightReadback;
 bool lightPending=false,lightSummary=false;
 UINT lightFrame=0;
 void reportSun(){

  if(lightPending){
   D3D11_MAPPED_SUBRESOURCE value{};
   if(SUCCEEDED(c->Map(lightReadback.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&value))){
    const float* a=static_cast<const float*>(value.pData);
    char msg[160];sprintf_s(msg,"Shadow light source=%s vector=(%.4f, %.4f, %.4f)",a[3]>.5f?"SunMoon":"fallback",a[0],a[1],a[2]);
    if(lightSummary)logmsg(msg);
    sprintf_s(msg,"Shadow camera paired=%d origin=(%.3f %.3f %.3f) delta=(%.3f %.3f %.3f)",int(a[11]),a[4],a[5],a[6],a[8],a[9],a[10]);
    if(lightSummary)logmsg(msg);
    if(lightSummary){sprintf_s(msg,"Camera NearFar=(%.6f, %.4f)",a[20],a[21]);logmsg(msg);}
    diag.line("motion frame=%u paired=%d delta=(%.5f %.5f %.5f) phase=(%.4f %.4f)",lightFrame,int(a[11]),a[8],a[9],a[10],a[12]*nativeSide*.5,a[13]*nativeSide*.5);
    c->Unmap(lightReadback.Get(),0);lightPending=false;
   }
  }
  if(!lightPending&&active&&(frames<3||frames==59||frames%300==299)){
   if(!lightReadback){
    D3D11_BUFFER_DESC bd{trackBytes,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};
    if(FAILED(d->CreateBuffer(&bd,nullptr,&lightReadback)))return;
   }
   lightFrame=diag.frame;lightSummary=frames<3||frames==59||frames%300==299;
   c->CopyResource(lightReadback.Get(),frameCB[write].Get());lightPending=true;
  }
 }
 bool initNative(){
  attempted=true;
  auto compile=[&](const char*entry,const char*profile,int cutout,Ref<ID3DBlob>&out){
   char side[16];sprintf_s(side,"%u",nativeSide);
   D3D_SHADER_MACRO defs[]={{"CUTOUT","1"},{"MAP_SIZE",side},{nullptr,nullptr}};
   Ref<ID3DBlob> err;
   HRESULT hr=D3DCompile(nativeLightCode,strlen(nativeLightCode),nullptr,cutout?defs:defs+1,nullptr,entry,profile,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,&err);
   if(FAILED(hr)&&err)logmsg((char*)err->GetBufferPointer());
   return SUCCEEDED(hr);
  };
  Ref<ID3DBlob> originV,originG;
  if(!compile("instanceOrigin","vs_5_0",0,originV)||!compile("firstOrigin","gs_5_0",0,originG)||
     !initOrigin(originV.Get(),originG.Get()))return false;
  Ref<ID3DBlob> tracker;
  if(!compile("track","cs_5_0",0,tracker)||!initTracking(tracker.Get()))return false;
  for(int i=0;i<2;i++){
   Ref<ID3DBlob> fog;
   if(!compile("gradientFog","gs_5_0",i,fog)||
      FAILED(d->CreateGeometryShader(fog->GetBufferPointer(),fog->GetBufferSize(),nullptr,&fogGS[i])))
    logmsg("Gradient fog unavailable for this terrain layout");
   Ref<ID3DBlob> fused;
   if(compile("terrainMRT","ps_5_0",i,fused))
    d->CreatePixelShader(fused->GetBufferPointer(),fused->GetBufferSize(),nullptr,&terrainPS[i]);
   Ref<ID3DBlob> record;
   if(!compile("recordSurface","ps_5_0",i,record)||
      FAILED(d->CreatePixelShader(record->GetBufferPointer(),record->GetBufferSize(),nullptr,&recordPS[i])))return false;
   Ref<ID3DBlob> gs,ps;
   if(!compile("caster","gs_5_0",i,gs)||!compile("receive","ps_5_0",i,ps))return false;
   if(FAILED(d->CreateGeometryShader(gs->GetBufferPointer(),gs->GetBufferSize(),nullptr,&castGS[i]))||
      FAILED(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&receivePS[i])))return false;
   if(!maps[i].init(d.Get(),16,nativeSide)||
      !maps[i].all.make(d.Get(),nativeSide,nativeSide,DXGI_FORMAT_R16_TYPELESS,DXGI_FORMAT_R16_UNORM,DXGI_FORMAT_D16_UNORM)||
      !maps[i].color.make(d.Get(),nativeSide,nativeSide,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true))return false;
   maps[i].clear(c.Get());
   D3D11_BUFFER_DESC bd{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
   if(FAILED(d->CreateBuffer(&bd,nullptr,&lightCB[i])))return false;
  }
  Ref<ID3DBlob> glassV,glassP;
  Ref<ID3DBlob> shade;
  if(!compile("shadeSurface","ps_5_0",0,shade)||
     FAILED(d->CreatePixelShader(shade->GetBufferPointer(),shade->GetBufferSize(),nullptr,&shadePS)))return false;
  if(!compile("glassCaster","gs_5_0",0,glassV)||!compile("glassColor","ps_5_0",0,glassP)||
     FAILED(d->CreateGeometryShader(glassV->GetBufferPointer(),glassV->GetBufferSize(),nullptr,&glassGS))||
     FAILED(d->CreatePixelShader(glassP->GetBufferPointer(),glassP->GetBufferSize(),nullptr,&glassPS)))return false;
  Ref<ID3DBlob> ps,gs;
  if(!compile("cut","ps_5_0",0,ps)||FAILED(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&cutPS)))return false;
  if(!compile("celestial","gs_5_0",0,gs))return false;
  D3D11_SO_DECLARATION_ENTRY so{0,"TEXCOORD",0,0,4,0};
  UINT stride=16;
  if(FAILED(d->CreateGeometryShaderWithStreamOutput(gs->GetBufferPointer(),gs->GetBufferSize(),&so,1,&stride,1,D3D11_SO_NO_RASTERIZED_STREAM,nullptr,&sunGS)))return false;
  D3D11_BUFFER_DESC bd{16,D3D11_USAGE_DEFAULT,D3D11_BIND_STREAM_OUTPUT};
  float fallback[]={-.6f,.8f,0,0};D3D11_SUBRESOURCE_DATA init{fallback};
  if(FAILED(d->CreateBuffer(&bd,&init,&sunStream)))return false;
  D3D11_DEPTH_STENCIL_DESC z{};z.DepthEnable=TRUE;z.DepthFunc=D3D11_COMPARISON_EQUAL;
  if(FAILED(d->CreateDepthStencilState(&z,&equalDepth)))return false;
  D3D11_BLEND_DESC blend{};
  blend.RenderTarget[0]={TRUE,D3D11_BLEND_ZERO,D3D11_BLEND_SRC_COLOR,D3D11_BLEND_OP_ADD,
    D3D11_BLEND_ZERO,D3D11_BLEND_ONE,D3D11_BLEND_OP_ADD,7};
  if(FAILED(d->CreateBlendState(&blend,&dim)))return false;
  shadowOK=nativeReady=true;
  logmsg("Colored shadow mapping ready, 1536 D16, 48 block radius");
  return true;
 }
 // Sky, visibility queries and entities can separate opaque terrain from
 // cutouts. Hold both until the scene is needed. The depth test at resolve
 // rejects foreground draws that replaced the terrain in the meantime.
 void beforeOtherDraw(Info shader){
  if(!surfaceTarget)return;
  if(waterShader(shader)){finishTerrain();return;}
  if(shader.history!=8&&!cloudShader(shader)){
   Ref<R> target;Ref<Z> ds;c->OMGetRenderTargets(1,&target,&ds);
   // Queries and independent offscreen passes don't consume the scene.
   // Finish before an overlay on this target or a post-process reading it.
   if(target==surfaceTarget&&ds!=surfaceDepth){finishTerrain();return;}
   if(target&&target!=surfaceTarget){
    Ref<ID3D11Resource> sceneColor;surfaceTarget->GetResource(&sceneColor);
    S* inputs[16]{};c->PSGetShaderResources(0,16,inputs);
    bool readsScene=false;
    for(auto input:inputs)if(input){
     Ref<ID3D11Resource> resource;input->GetResource(&resource);
     if(resource==sceneColor)readsScene=true;
     input->Release();
    }
    if(readsScene){finishTerrain();return;}
   }
  }
  ++interleavedDraws;intervening=true;
 }
 void finishTerrain(){
  if(!surfaceTarget)return;
  Ref<R> target=std::move(surfaceTarget);
  Ref<Z> ds=std::move(surfaceDepth);
  intervening=false;
  if(!resolvedGroups)firstResolveCount=diag.f.solid;
  Ref<ID3DDeviceContextState> prior;
  c->SwapDeviceContextState(clean.Get(),&prior);
  D3D11_VIEWPORT vp{0,0,float(surfaces.w),float(surfaces.h),0,1};
  c->RSSetViewports(1,&vp);c->RSSetState(raster.Get());
  c->OMSetRenderTargets(1,target.GetAddressOf(),ds.Get());
  c->OMSetDepthStencilState(equalDepth.Get(),0);
  c->OMSetBlendState(dim.Get(),nullptr,~0u);
  c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  c->VSSetShader(tri.Get(),nullptr,0);c->PSSetShader(shadePS.Get(),nullptr,0);
  c->PSSetConstantBuffers(9,1,frameCB[write].GetAddressOf());
  auto& prev=maps[1-write];
  S* views[]={maps[write].solid.srv.Get(),prev.all.srv.Get(),prev.color.srv.Get(),surfaces.srv.Get(),receiverDepth.srv.Get()};
  c->PSSetShaderResources(9,5,views);
  c->Draw(3,0);
  c->ClearState();c->SwapDeviceContextState(prior.Get(),nullptr);
  ++resolvedGroups;
 }
 bool beginTerrain(R* target,Z* ds){
  if(!currentSolids||!tri||!clean)return false;
  if(surfaceTarget){
   if(intervening){++mergedBreaks;intervening=false;}
   return true;
  }
  D3D11_RENDER_TARGET_VIEW_DESC view{};target->GetDesc(&view);
  if(view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D||view.Texture2D.MipSlice)return false;
  Ref<ID3D11Resource> res;target->GetResource(&res);
  Ref<T> tex;if(FAILED(res.As(&tex)))return false;
  D3D11_TEXTURE2D_DESC desc{};tex->GetDesc(&desc);
  if(desc.SampleDesc.Count!=1||desc.ArraySize!=1)return false;
  if(!surfaces.make(d.Get(),desc.Width,desc.Height,DXGI_FORMAT_R32G32B32A32_UINT,
                    DXGI_FORMAT_R32G32B32A32_UINT,{},true))return false;
  if(!receiverDepth.make(d.Get(),desc.Width,desc.Height,DXGI_FORMAT_R32_FLOAT,
                         DXGI_FORMAT_R32_FLOAT,{},true))return false;
  float clear[4]{};c->ClearRenderTargetView(surfaces.rt.Get(),clear);
  surfaceTarget=target;surfaceDepth=ds;
  return true;
 }
 template<typename F>void nativeDraw(int role,F draw,bool batched=false,bool standard=false){
  const bool glass=role==10;
  if(!attempted&&!initNative())logmsg("Shadow setup failed; original terrain retained");
  bool terrain=role==4||role==6;
  auto visible=[&](){
   if(terrain&&nativeReady)drawGradientFog(role==6,draw);
   else if(terrain||(!glass&&!atmosphereVisible))draw();
  };
  if(!nativeReady||(glass&&!active)){visible();return;}
  Ref<ID3D11GeometryShader> gs;c->GSGetShader(&gs,nullptr,nullptr);
  D3D11_PRIMITIVE_TOPOLOGY top;c->IAGetPrimitiveTopology(&top);
  if(gs||(top!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST&&top!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)){if(!glass&&!(role==8&&atmosphereVisible))draw();return;}
  if(role==8)visible();
  Ref<P> oldPS;c->PSGetShader(&oldPS,nullptr,0);
  if(role==8){
   if(skySeen)return;
   B* streams[4]{};c->SOGetTargets(4,streams);
   bool used=false;for(auto s:streams)if(s){s->Release();used=true;}
   if(used)return;
   UINT off=0;
   c->GSSetShader(sunGS.Get(),nullptr,0);c->PSSetShader(nullptr,nullptr,0);
   c->SOSetTargets(1,sunStream.GetAddressOf(),&off);
   draw();
   c->SOSetTargets(0,nullptr,nullptr);c->GSSetShader(nullptr,nullptr,0);
   c->PSSetShader(oldPS.Get(),nullptr,0);
   skySeen=true;
   if(++sunCount==1)logmsg("SunMoon geometry captured for shadow direction");
   return;
  }
  Ref<Z> ds;R* targets[8]{};c->OMGetRenderTargets(8,targets,&ds);
  if(surfaceTarget&&(surfaceTarget.Get()!=targets[0]||surfaceDepth!=ds))finishTerrain();
  UINT nr=8;while(nr&&!targets[nr-1])--nr;
  if(!targets[0]||!ds){visible();for(auto s:targets)if(s)s->Release();++diag.f.noTarget;return;}
  int cutout=role==6;
  if(batched)++diag.f.inst;
  if(!active){
   maps[write].clear(c.Get());c->CopyResource(lightCB[write].Get(),sunStream.Get());
   diag.f.firstBatch=batched;
   trackMotion(batched,draw);
   active=hasSolid=captured=true;
  }
  if(glass){++glassDraws;++diag.f.glass;}
  else{++solidDraws;++diag.f.solid;++diag.f.visible;++draws;alphaCount+=cutout;}
  Ref<ID3D11DepthStencilState> zs;UINT stencil;c->OMGetDepthStencilState(&zs,&stencil);
  Ref<ID3D11BlendState> blend;float factors[4];UINT mask;c->OMGetBlendState(&blend,factors,&mask);
  Ref<ID3D11RasterizerState> rs;c->RSGetState(&rs);
  D3D11_VIEWPORT views[16];UINT count=16;c->RSGetViewports(&count,views);
  Ref<B> prevGS;UINT start=0,len=0;c->GSGetConstantBuffers1(9,1,&prevGS,&start,&len);
  // The native section model may occupy a slice of a larger constant
  // buffer. Preserve its exact range, and never read fog as a batch model.
  Ref<B> model,savedGSModel;UINT modelStart=0,modelLen=0,gsStart=0,gsLen=0;
  if(!glass){
   if(!batched)c->VSGetConstantBuffers1(0,1,&model,&modelStart,&modelLen);

   c->GSGetConstantBuffers1(11,1,&savedGSModel,&gsStart,&gsLen);
   if(model&&modelLen>=12)c->GSSetConstantBuffers1(11,1,model.GetAddressOf(),&modelStart,&modelLen);
   else c->GSSetConstantBuffers(11,1,emptyOrigin.GetAddressOf());
  }
  bool record=!glass&&beginTerrain(targets[0],ds.Get());
  bool fuse=record&&standard&&gradientFogValid&&terrainPS[cutout]&&nr==1;
  fuse=fuse&&canCombine(blend.Get(),zs.Get());
  if(fuse){
   B* saved[4]{};UINT from[4]{},num[4]{};
   c->PSGetConstantBuffers1(8,4,saved,from,num);
   B* colors[]={gradientColor.Get(),frameCB[write].Get()};
   c->PSSetConstantBuffers(8,2,colors);
   if(model&&modelLen>=12)c->PSSetConstantBuffers1(11,1,model.GetAddressOf(),&modelStart,&modelLen);
   else c->PSSetConstantBuffers(11,1,emptyOrigin.GetAddressOf());
   R* fields[]={targets[0],surfaces.rt.Get(),receiverDepth.rt.Get()};
   c->OMSetRenderTargets(3,fields,ds.Get());
   c->PSSetShader(terrainPS[cutout].Get(),nullptr,0);
   draw();++fusedDraws;++diag.f.combined;
   // Preserve any offsets and sizes the renderer supplied for b8..b11.
   c->PSSetConstantBuffers1(8,4,saved,from,num);
   for(auto buffer:saved)if(buffer)buffer->Release();
  }else if(!glass)visible();
  if(glass)c->OMSetRenderTargets(1,maps[write].color.rt.GetAddressOf(),maps[write].all.ds.Get());
  else c->OMSetRenderTargets(0,nullptr,maps[write].solid.ds.Get());
  c->OMSetBlendState(nullptr,nullptr,~0u);c->OMSetDepthStencilState(depth.Get(),0);
  D3D11_VIEWPORT vp{0,0,float(nativeSide),float(nativeSide),0,1};
  c->RSSetViewports(1,&vp);c->RSSetState(raster.Get());
  c->GSSetConstantBuffers(9,1,frameCB[write].GetAddressOf());
  c->GSSetShader(glass?glassGS.Get():castGS[cutout].Get(),nullptr,0);c->PSSetShader(glass?glassPS.Get():(cutout?cutPS.Get():nullptr),nullptr,0);
  draw();++replays;
  c->GSSetShader(nullptr,nullptr,0);
  if(prevGS)c->GSSetConstantBuffers1(9,1,prevGS.GetAddressOf(),&start,&len);
  else c->GSSetConstantBuffers(9,1,prevGS.GetAddressOf());
  if(!glass){
   if(savedGSModel)c->GSSetConstantBuffers1(11,1,savedGSModel.GetAddressOf(),&gsStart,&gsLen);
   else c->GSSetConstantBuffers(11,1,savedGSModel.GetAddressOf());
  }
  if(!record||fuse)c->OMSetRenderTargets(nr,targets,ds.Get());
  c->RSSetViewports(count,views);c->RSSetState(rs.Get());
  if(!fuse&&!glass&&(record||validHistory)){
   Ref<B> oldCB;UINT first=0,length=0;
   c->PSGetConstantBuffers1(9,1,&oldCB,&first,&length);
   c->PSSetConstantBuffers(9,1,frameCB[write].GetAddressOf());
   Ref<B> savedPSModel;UINT psStart=0,psLen=0;
   c->PSGetConstantBuffers1(11,1,&savedPSModel,&psStart,&psLen);
   if(model&&modelLen>=12)c->PSSetConstantBuffers1(11,1,model.GetAddressOf(),&modelStart,&modelLen);
   else c->PSSetConstantBuffers(11,1,emptyOrigin.GetAddressOf());
   c->OMSetDepthStencilState(equalDepth.Get(),0);
   if(record){
    R* fields[]={surfaces.rt.Get(),receiverDepth.rt.Get()};
    c->OMSetRenderTargets(2,fields,ds.Get());
    c->OMSetBlendState(nullptr,nullptr,mask);
    c->PSSetShader(recordPS[cutout].Get(),nullptr,0);
    draw();++nativeReceivers;
    c->OMSetRenderTargets(nr,targets,ds.Get());
   }else{
    S* oldViews[3]{};
    c->PSGetShaderResources(9,3,oldViews);
    c->OMSetBlendState(dim.Get(),nullptr,mask);
    auto& prev=maps[1-write];
    S* views[]={prev.solid.srv.Get(),prev.all.srv.Get(),prev.color.srv.Get()};
    c->PSSetShaderResources(9,3,views);
    c->PSSetShader(receivePS[cutout].Get(),nullptr,0);
    draw();++nativeReceivers;
    c->PSSetShaderResources(9,3,oldViews);for(auto v:oldViews)if(v)v->Release();
   }
   if(oldCB)c->PSSetConstantBuffers1(9,1,oldCB.GetAddressOf(),&first,&length);
   else c->PSSetConstantBuffers(9,1,oldCB.GetAddressOf());
   if(savedPSModel)c->PSSetConstantBuffers1(11,1,savedPSModel.GetAddressOf(),&psStart,&psLen);
   else c->PSSetConstantBuffers(11,1,savedPSModel.GetAddressOf());
  }
  for(auto s:targets)if(s)s->Release();
  c->PSSetShader(oldPS.Get(),nullptr,0);
  c->OMSetDepthStencilState(zs.Get(),stencil);c->OMSetBlendState(blend.Get(),factors,mask);
 }


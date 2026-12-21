// The material owns the cube projection and the final sky color.
// Replay the original VS, PS, input layout, geometry and all material varyings.
Ref<B> skyConstants[2],skyFaces[7];
bool atmosphereVisible=false;

bool initAtmosphere(){
 for(int i=0;i<7;i++)if(!skyFaces[i]){
  float face[4]={float(i-1),float(skySide),0,0};
  D3D11_BUFFER_DESC bd{16,D3D11_USAGE_IMMUTABLE,D3D11_BIND_CONSTANT_BUFFER};
  D3D11_SUBRESOURCE_DATA init{face};
  if(FAILED(d->CreateBuffer(&bd,&init,&skyFaces[i])))return false;
 }
 return true;
}
void finishAtmosphere(){
 atmosphereVisible=false;
}
struct SkyStage {
 Ref<B> original;
 UINT first=0,count=0;
 Info shader;
};
bool prepareSkyStage(SkyStage& stage,bool vertex,const Info& shader){
 stage.shader=shader;
 if(vertex)c->VSGetConstantBuffers1(0,1,&stage.original,&stage.first,&stage.count);
 else c->PSGetConstantBuffers1(1,1,&stage.original,&stage.first,&stage.count);
 if(!vertex&&shader.skyOnly)return true;
 if(!stage.original||shader.skyControl[0]<0)return false;
 D3D11_BUFFER_DESC bd{};stage.original->GetDesc(&bd);
 if(stage.first*16ull>=bd.ByteWidth)return false;
 UINT bytes=std::min({65536u,stage.count*16,bd.ByteWidth-stage.first*16});
 for(int off:shader.skyControl)if(off>=0&&(off%16||UINT(off)+16>bytes))return false;
 auto& dest=skyConstants[vertex?0:1];
 if(dest){dest->GetDesc(&bd);if(bd.ByteWidth!=bytes)dest.Reset();}
 D3D11_BUFFER_DESC desc{bytes,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
 if(!dest&&FAILED(d->CreateBuffer(&desc,nullptr,&dest)))return false;
 slice(dest.Get(),0,stage.original.Get(),stage.first*16,bytes);
 return true;
}
void patchSkyStage(const SkyStage& stage,bool vertex,UINT index){
 if(!vertex&&stage.shader.skyOnly){c->PSSetConstantBuffers(1,1,skyFaces[index].GetAddressOf());return;}
 auto& dest=skyConstants[vertex?0:1];
 slice(dest.Get(),UINT(stage.shader.skyControl[0]),skyFaces[index].Get(),0,16);
 if(vertex)c->VSSetConstantBuffers(0,1,dest.GetAddressOf());
 else c->PSSetConstantBuffers(1,1,dest.GetAddressOf());
}

template<typename F>void drawAtmosphere(const Info& shader,F draw){
 D3D11_VIEWPORT vp{};UINT n=1;c->RSGetViewports(&n,&vp);
 Ref<ID3D11GeometryShader> gs;c->GSGetShader(&gs,nullptr,0);
 Ref<V> vs;c->VSGetShader(&vs,nullptr,0);
 Ref<R> target;Ref<Z> depthView;c->OMGetRenderTargets(1,&target,&depthView);
 SkyStage vertex,pixel;
 if(!partial||gs||!target||n!=1||vp.Width<1||vp.Height<1||
    !initAtmosphere()||!prepareSkyStage(vertex,true,info(vs.Get()))||
    !prepareSkyStage(pixel,false,shader)){
  draw();return;
 }
 if(!atmosphereVisible&&pixel.original)updateGradientFog(pixel.original.Get(),pixel.first,pixel.count,shader.timeOffset);
 atmosphereVisible=true;
 const bool firstDraw=lastCube!=skyFrame;
 auto controls=[&](int face){
  patchSkyStage(vertex,true,face+1);patchSkyStage(pixel,false,face+1);
 };
 if(beginSkyUpdate()){
  if(!cubeUpdates&&!skyDraws)logmsg(shader.skyOnly?"SkyCube direct face constants":"SkyCube mixed face constants");
  ++skyDraws;
  Ref<ID3D11RasterizerState> rs;c->RSGetState(&rs);
  Ref<ID3D11BlendState> blend;float factor[4];UINT mask;c->OMGetBlendState(&blend,factor,&mask);
  R* targets[8]{};c->OMGetRenderTargets(8,targets,nullptr);
  UINT nr=8;while(nr&&!targets[nr-1])--nr;
  c->OMSetBlendState(nullptr,nullptr,~0u);c->RSSetState(raster.Get());
  D3D11_VIEWPORT cube{0,0,float(skySide),float(skySide),0,1};
  c->RSSetViewports(1,&cube);
  const float clear[4]{};
  for(UINT i=0;i<6;++i){
   c->OMSetRenderTargets(1,cubeRead.face[i].GetAddressOf(),nullptr);
   if(firstDraw)c->ClearRenderTargetView(cubeRead.face[i].Get(),clear);
   controls(int(i));draw();
  }
  skyDirty=true;
  c->OMSetRenderTargets(nr,targets,depthView.Get());
  for(auto t:targets)if(t)t->Release();
  c->RSSetViewports(1,&vp);c->RSSetState(rs.Get());c->OMSetBlendState(blend.Get(),factor,mask);
 }
 // Never depend on the pack's default uniform for the camera draw.
 controls(-1);draw();
 c->VSSetConstantBuffers1(0,1,vertex.original.GetAddressOf(),&vertex.first,&vertex.count);
 c->PSSetConstantBuffers1(1,1,pixel.original.GetAddressOf(),&pixel.first,&pixel.count);
}

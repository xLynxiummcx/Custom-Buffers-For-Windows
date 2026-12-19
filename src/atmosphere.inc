// The material owns the cube projection and the final sky color.
// Replay the original VS, PS, input layout, geometry and all material varyings.
Ref<B> skyConstants[2],skyPatch;
bool atmosphereVisible=false;

bool initAtmosphere(){
 if(skyPatch)return true;
 D3D11_BUFFER_DESC bd{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
 return SUCCEEDED(d->CreateBuffer(&bd,nullptr,&skyPatch));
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
void patchSkyStage(const SkyStage& stage,bool vertex){
 auto& dest=skyConstants[vertex?0:1];
 slice(dest.Get(),UINT(stage.shader.skyControl[0]),skyPatch.Get(),0,16);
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
 bool firstDraw=!atmosphereVisible;
 if(firstDraw)sampleSkySize(vertex.original.Get(),vertex.first,vertex.count,vertex.shader.skyOffset);
 if(firstDraw)updateGradientFog(pixel.original.Get(),pixel.first,pixel.count,shader.timeOffset);
 if(firstDraw)buildingCube=(!cubeUpdates||skyFrame-lastCube>=8)&&cubeWrite.make(d.Get(),skyN);
 atmosphereVisible=true;++skyDraws;
 if(!buildingCube||!firstDraw){draw();return;}
 auto controls=[&](float face){
  float constants[4]={face,float(skyN),vp.TopLeftX,vp.TopLeftY};
  c->UpdateSubresource(skyPatch.Get(),0,nullptr,constants,0,0);
  patchSkyStage(vertex,true);patchSkyStage(pixel,false);
 };
 Ref<ID3D11RasterizerState> rs;c->RSGetState(&rs);
 Ref<ID3D11BlendState> blend;float factor[4];UINT mask;c->OMGetBlendState(&blend,factor,&mask);
 R* targets[8]{};c->OMGetRenderTargets(8,targets,nullptr);
 UINT nr=8;while(nr&&!targets[nr-1])--nr;
 c->OMSetBlendState(nullptr,nullptr,~0u);c->RSSetState(raster.Get());
 {
  D3D11_VIEWPORT cube{0,0,float(skyN),float(skyN),0,1};
  c->RSSetViewports(1,&cube);
  const float clear[4]{};
  for(UINT i=0;i<6;++i){
   c->OMSetRenderTargets(1,cubeWrite.face[i].GetAddressOf(),nullptr);
   c->ClearRenderTargetView(cubeWrite.face[i].Get(),clear);
   controls(float(i));draw();
  }
 }
 c->OMSetRenderTargets(nr,targets,depthView.Get());
 for(auto t:targets)if(t)t->Release();
 c->RSSetViewports(1,&vp);c->RSSetState(rs.Get());c->OMSetBlendState(blend.Get(),factor,mask);
 c->VSSetConstantBuffers1(0,1,vertex.original.GetAddressOf(),&vertex.first,&vertex.count);
 c->PSSetConstantBuffers1(1,1,pixel.original.GetAddressOf(),&pixel.first,&pixel.count);
 draw();
}

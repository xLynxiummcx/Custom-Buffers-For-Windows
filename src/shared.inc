// Dynamic Shadows owns dispatch and terrain. CustomBuffers11 only handles
// material inputs and sky captures when its v2 interface is claimed.
static void* prepareShared(D*,ID3D11DeviceContext1* context,const BufferShaders& code){
 auto engine=std::make_unique<Engine>();
 if(!engine->init(context,&code))return nullptr;
 return engine.release();
}

static int route(P* pixel){
 auto a=info(pixel);
 if(waterShader(a))return 1;
 return a.history==14?2:0;
}

static void submit(void* state,P* pixel,V* vs,B* frame,BufferAPI::Draw call,void* opaque){
 auto& e=*static_cast<Engine*>(state);
 auto draw=[&]{call(opaque);};
 auto a=info(pixel);
 auto vertex=info(vs);
 if(waterShader(a)){
  B* planes=nullptr;
  if(frame&&(hasPlanes(a)||hasPlanes(vertex)))planes=e.packPlanes(frame);
  e.run(a,draw,planes);
  return;
 }
 if(a.history==14)e.run(a,draw);
 else draw();
}

extern "C" __declspec(dllexport) const BufferAPI* CB11_SharedRenderer_v2(){
 if(!claim(Mode::shared))return nullptr;
 static const BufferAPI api{selectMode,scanScreenMaterials,identify,finishScreenScan,
    Engine::compileBuffers,prepareShared,[](void* p){delete static_cast<Engine*>(p);},
    route,submit,[](void* p){static_cast<Engine*>(p)->present();}};
 return &api;
}

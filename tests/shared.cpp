#define DS_TEST
#include "mod.cpp"
extern "C" __declspec(dllimport) const BufferAPI* CB11_SharedRenderer_v2();
extern "C" __declspec(dllimport) void CB11_Stats(UINT*);
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d failed: %s\n",__LINE__,#x);return 1;}}while(false)
static bool waitReady(const CompileJob& job){
    for(int n=0;n<3000 && job.phase==Progress::pending;n++){
        engine->installNext();
        Sleep(10);
    }
    return job.done() && engine->lastCompiler!=GetCurrentThreadId() && engine->lastInstaller==GetCurrentThreadId();
}
int main(int argc,char**){
    Ref<Device> d;
    Ref<Context> c;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,argc>1?D3D11_CREATE_DEVICE_SINGLETHREADED:0,nullptr,0,
                                     D3D11_SDK_VERSION,&d,nullptr,&c)));
    partner=CB11_SharedRenderer_v2();
    partner->setup();
    engine=std::make_shared<Renderer>();
    // Deliberately stop the compiler. Draw dispatch must still return and
    // execute the unmodified game draw, even during initial warm-up.
    HANDLE gate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    CHECK(gate && Renderer::compiler().submit([gate]{WaitForSingleObject(gate,10000);}));
    engine->startAsync(c.Get(),partner);
    int calls=0;
    dispatch(c.Get(),3,[&]{++calls;});
    CHECK(calls==1 && !engine->startup.done());
    SetEvent(gate);
    for(int n=0;n<3000 && engine->uploads.front().code->result==Progress::pending;n++)Sleep(10);
    CHECK(engine->uploads.front().code->result==Progress::ready);
    CHECK(!engine->bufferState && !engine->tri && !engine->startup.done());
    CHECK(waitReady(engine->startup) && engine->bufferState);
    CloseHandle(gate);
    const char src[]=R"(
    struct Terrain {float4 pos:SV_Position;float4 color:COLOR0;float4 fog:COLOR2;float2 lightmap:TEXCOORD1;
        float3 extra:TEXCOORD5;float4 data:TEXCOORD4;float3 world:TEXCOORD3;centroid float2 uv:TEXCOORD0;float3 more:TEXCOORD2;};
    Terrain vs(uint id:SV_VertexID){
        Terrain t=(Terrain)0;
        float2 p=float2(id==1?3:-1,id==2?3:-1);
        t.pos=float4(p,.5,1);t.world=float3(p.x,-3,p.y);t.lightmap=float2(0,1);
        return t;
    }
    float4 ps(Terrain t):SV_Target{return float4(.4,.6,.8,1);}
    Texture2D<float4> s_ScreenBuffer:register(t4);
    Texture2D<float> s_SceneDepthBuffer:register(t5);
    float4 water(float4 pos:SV_Position):SV_Target{
        return float4(s_ScreenBuffer.Load(int3(pos.xy,0)).rgb,s_SceneDepthBuffer.Load(int3(pos.xy,0)));
    })";
    auto compile=[&](const char* name, const char* profile){
        Ref<ID3DBlob> code;
        D3DCompile(src,sizeof(src)-1,nullptr,nullptr,nullptr,name,profile,0,0,&code,nullptr);
        return code;
    };
    auto vb=compile("vs","vs_5_0"),pb=compile("ps","ps_5_0"),wb=compile("water","ps_5_0");
    CHECK(vb && pb && wb);
    Ref<VertexShader> vs;
    Ref<PixelShader> ps,water;
    CHECK(SUCCEEDED(d->CreateVertexShader(vb->GetBufferPointer(),vb->GetBufferSize(),nullptr,&vs)));
    CHECK(SUCCEEDED(d->CreatePixelShader(pb->GetBufferPointer(),pb->GetBufferSize(),nullptr,&ps)));
    CHECK(SUCCEEDED(d->CreatePixelShader(wb->GetBufferPointer(),wb->GetBufferSize(),nullptr,&water)));
    auto pi=terrain::classify(pb->GetBufferPointer(),pb->GetBufferSize());
    CHECK(pi.layout>=terrain::firstAuto);
    ShaderInfo vi{0,pi.role+1,pi.layout,true};
    vs->SetPrivateData(tag,sizeof vi,&vi);
    ps->SetPrivateData(tag,sizeof pi,&pi);
    partner->identify(wb->GetBufferPointer(),wb->GetBufferSize(),water.Get());
    CHECK(partner->route(water.Get())==1);
    TextureTarget color,z;
    CHECK(color.make(d.Get(),64,64,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true));
    CHECK(z.make(d.Get(),64,64,DXGI_FORMAT_R32_TYPELESS,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_D32_FLOAT));
    D3D11_VIEWPORT vp{0,0,64,64,0,1};
    c->RSSetViewports(1,&vp);
    c->RSSetState(engine->raster.Get());
    c->OMSetRenderTargets(1,color.rt.GetAddressOf(),z.ds.Get());
    c->VSSetShader(vs.Get(),nullptr,0);
    c->PSSetShader(ps.Get(),nullptr,0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto draw=[&]{++calls;c->Draw(3,0);};
    gate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    CHECK(gate && Renderer::compiler().submit([gate]{WaitForSingleObject(gate,10000);}));
    auto& replay=engine->replayFor(pi.layout,false,0);
    c->ClearDepthStencilView(z.ds.Get(),1,1,0);
    for(int n=0;n<100;n++)dispatch(c.Get(),3,draw);
    CHECK(calls==101 && replay.job.phase==Progress::pending && !replays);
    SetEvent(gate);
    CHECK(waitReady(replay.job));
    CHECK(!engine->sceneMask(pi.layout,false));
    CHECK(waitReady(engine->masks[pi.layout][0].job));
    CHECK(engine->sceneMask(pi.layout,false));
    float projection[64]{};
    projection[10]=-1.001f;projection[11]=-1;projection[14]=-.1001f;
    D3D11_BUFFER_DESC bd{sizeof projection,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
    D3D11_SUBRESOURCE_DATA initial{projection};
    Ref<Buffer> camera;
    CHECK(SUCCEEDED(d->CreateBuffer(&bd,&initial,&camera)));
    c->VSSetConstantBuffers(0,1,camera.GetAddressOf());
    c->CSSetConstantBuffers(13,1,camera.GetAddressOf());
    CloseHandle(gate);
    c->ClearDepthStencilView(z.ds.Get(),1,1,0);
    dispatch(c.Get(),3,draw);
    CHECK(engine->surfaceTarget && replays==1 && !resolves);
    Ref<Buffer> restoredCamera;
    c->CSGetConstantBuffers(13,1,&restoredCamera);
    CHECK(restoredCamera==camera);
    D3D11_BUFFER_DESC staging{Renderer::trackBytes,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};
    Ref<Buffer> readback;
    CHECK(SUCCEEDED(d->CreateBuffer(&staging,nullptr,&readback)));
    c->CopyResource(readback.Get(),engine->frameCB[engine->write].Get());
    D3D11_MAPPED_SUBRESOURCE data{};
    CHECK(SUCCEEDED(c->Map(readback.Get(),0,D3D11_MAP_READ,0,&data)));
    auto f=static_cast<const float*>(data.pData);
    CHECK(std::abs(f[28]-.1f)<.001f && std::abs(f[32]-100.1f)<.02f);
    c->Unmap(readback.Get(),0);
    c->PSSetShader(water.Get(),nullptr,0);
    D3D11_DEPTH_STENCIL_DESC off{};
    off.DepthFunc=D3D11_COMPARISON_ALWAYS;
    Ref<ID3D11DepthStencilState> noDepth;
    CHECK(SUCCEEDED(d->CreateDepthStencilState(&off,&noDepth)));
    c->OMSetDepthStencilState(noDepth.Get(),0);
    bool bound=false;
    auto sample=[&]{
        Ref<ShaderView> screen,depth;
        c->PSGetShaderResources(4,1,&screen);
        c->PSGetShaderResources(5,1,&depth);
        bound=screen && depth && resolves==1;
        draw();
    };
    dispatch(c.Get(),3,sample);
    CHECK(bound && !engine->surfaceTarget);
    D3D11_TEXTURE2D_DESC td{};
    color.tex->GetDesc(&td);
    td.Usage=D3D11_USAGE_STAGING;td.BindFlags=0;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Ref<Texture2D> output;
    CHECK(SUCCEEDED(d->CreateTexture2D(&td,nullptr,&output)));
    c->CopyResource(output.Get(),color.tex.Get());
    CHECK(SUCCEEDED(c->Map(output.Get(),0,D3D11_MAP_READ,0,&data)));
    auto rgba=static_cast<const BYTE*>(data.pData)+32*data.RowPitch+32*4;
    printf("Water readback %d %d %d depth %d\n",rgba[0],rgba[1],rgba[2],rgba[3]);
    CHECK(rgba[0]==102 && rgba[1]==153 && rgba[2]==204 && std::abs(int(rgba[3])-128)<=1);
    c->Unmap(output.Get(),0);
    dispatch(c.Get(),3,sample);
    Ref<ShaderView> restored;
    c->PSGetShaderResources(4,1,&restored);
    CHECK(!restored);
    c->PSGetShaderResources(5,1,&restored);
    CHECK(!restored);
    UINT stats[4]{};
    CB11_Stats(stats);
    CHECK(stats[1]==2 && stats[3]==2 && replays==1 && resolves==1);
    engine->present();partner->present(engine->bufferState);
    dispatch(c.Get(),3,sample);
    CB11_Stats(stats);
    CHECK(stats[3]==4);
    printf("100 pending draws, 1 terrain replay, 1 resolve, screen/depth reused and refreshed\n");
    // The automatic shader pair is already warm. Opt it into depth mode,
    // then invalidate one stage and check that the original replay resumes.
    profiles::Profile declaration;
    declaration.camera=1;
    profiles::index.add({},declaration);
    ShaderInfo overrideVS{0,CutoutVS,-1,true,false,0,1,0,0,1};
    ShaderInfo overridePS{0,CutoutPS,-1,true,false,0,0,0,0,1};
    vs->SetPrivateData(manualTag,sizeof overrideVS,&overrideVS);
    ps->SetPrivateData(manualTag,sizeof overridePS,&overridePS);
    stages={};
    c->OMSetDepthStencilState(nullptr,0);
    c->PSSetShader(ps.Get(),nullptr,0);
    c->ClearDepthStencilView(z.ds.Get(),1,1,0);
    dispatch(c.Get(),3,draw);
    CHECK(engine->scenePending);
    engine->present();
    overridePS.profileId=2;
    ps->SetPrivateData(manualTag,sizeof overridePS,&overridePS);
    stages={};
    c->ClearDepthStencilView(z.ds.Get(),1,1,0);
    dispatch(c.Get(),3,draw);
    CHECK(!engine->scenePending && engine->surfaceTarget);
    engine->present();
    printf("Manual depth priority and automatic replay fallback passed\n");
    profiles::Overrides pack;
    pack.values["strength"]=.31f;
    auto group=profiles::index.packs.group(pack);
    selection.observe(group);
    updatePanel(d.Get());
    CHECK(replacement && panel::state==0);
    auto settle=[&]{
        for(int i=0;replacement && i<3000;++i){
            replacement->installNext();
            updatePanel(d.Get());
            Sleep(10);
        }
    };
    settle();
    CHECK(panel::packActive && settings.cfg.strength==.31f && preferences.cfg.strength==.62f);
    CHECK(engine->config.sameRenderer(settings) && engine->bufferState);
    for(int i=0;i<4;i++){
        selection.observe(0);
        updatePanel(d.Get());
        if(i<3)CHECK(!replacement);
    }
    settle();
    CHECK(!panel::packActive && settings.sameRenderer(preferences) && !replacement);
    printf("Pack settings applied and restored with shared renderer active\n");
    c->ClearState();
    engine.reset();
}

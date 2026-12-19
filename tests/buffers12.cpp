#include "../src/mod.cpp"
#include <dxgi1_4.h>
#pragma comment(lib,"dxgi")
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d failed: %s\n",__LINE__,#x);return 1;}}while(false)
#define OK(x) do{auto hr_=(x);if(FAILED(hr_)){fprintf(stderr,"line %d failed %08x: %s\n",__LINE__,unsigned(hr_),#x);return 1;}}while(false)

int wmain(int argc,wchar_t** argv){
    using namespace cb12;
    Ref<IDXGIFactory4> factory;
    Ref<IDXGIAdapter> adapter;
    Ref<Dev> d;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    CHECK(cb12::install(d.Get()));
    D3D12_COMMAND_QUEUE_DESC qd{};
    Ref<ID3D12CommandQueue> q;
    OK(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&q)));
    Ref<Alloc> a;
    Ref<List> l;
    OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a)));
    OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(&l)));
    CHECK(get<State>(l.Get()));
    Ref<Heap> rh,zh,heap,stage;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1};
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rh)));
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&zh)));
    hd.Type=resources;hd.NumDescriptors=5;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&stage)));
    hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));
    CPU rt=rh->GetCPUDescriptorHandleForHeapStart(),ds=zh->GetCPUDescriptorHandleForHeapStart();
    D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
    hp.CreationNodeMask=hp.VisibleNodeMask=1;
    Ref<Resource> color,depth,read;
    D3D12_RESOURCE_DESC td{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,32,16,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,
        {1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
    constexpr auto rtState=D3D12_RESOURCE_STATE_RENDER_TARGET;
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,rtState,nullptr,IID_PPV_ARGS(&color)));
    td.Format=DXGI_FORMAT_D32_FLOAT;td.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_DEPTH_WRITE,nullptr,IID_PPV_ARGS(&depth)));
    d->CreateRenderTargetView(color.Get(),nullptr,rt);
    d->CreateDepthStencilView(depth.Get(),nullptr,ds);
    CHECK(target(rt).resource==color.Get() && target(ds).resource==depth.Get());
    hp.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bd{D3D12_RESOURCE_DIMENSION_BUFFER,0,256*16,1,1,1,DXGI_FORMAT_UNKNOWN,
        {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&bd,destState,nullptr,IID_PPV_ARGS(&read)));
    UINT step=d->GetDescriptorHandleIncrementSize(resources);
    auto cpu=stage->GetCPUDescriptorHandleForHeapStart();
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format=DXGI_FORMAT_R8G8B8A8_UNORM;srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels=1;srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    for(UINT j=0;j<3;++j)d->CreateShaderResourceView(nullptr,&srv,{cpu.ptr+SIZE_T(j)*step});
    CPU dest=heap->GetCPUDescriptorHandleForHeapStart();dest.ptr+=step;
    UINT three=3;
    d->CopyDescriptors(1,&dest,&three,1,&cpu,&three,resources);
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,4,0,0};
    D3D12_ROOT_PARAMETER rp{};
    rp.DescriptorTable={1,&range};rp.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd{1,&rp};
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    rd.NumStaticSamplers=1;rd.pStaticSamplers=&sampler;
    Ref<ID3DBlob> blob;
    Ref<Root> root;
    OK(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr));
    OK(d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)));
    CHECK(get<Signature>(root.Get())->valid);
    const char code[]=R"(
    Texture2D<float4> s_ScreenBuffer:register(t4);
    Texture2D<float> s_SceneDepthBuffer:register(t5);
    Texture2D<float4> extra:register(t6);
    float4 vs(uint i:SV_VertexID):SV_Position{
        return float4(i==1?3:-1,i==2?3:-1,0,1);
    }
    TextureCube<float4> s_SkyCube:register(t7);
    SamplerState pointSampler:register(s0);
    struct Sky {float4 pos:SV_Position;float2 uv:TEXCOORD4;float3 world:TEXCOORD3;};
    Sky skyVS(uint i:SV_VertexID){
        Sky o;o.pos=vs(i);o.world=0;o.uv=o.pos.xy;return o;
    }
    float4 skyPS(Sky i):SV_Target{return float4(i.world+i.uv.x*0.00001,1);}
    float4 ps(float4 p:SV_Position):SV_Target{
        int3 q=int3(p.xy,0);
        for(int i=0;i<6;++i){
            float3 dir=float3(i/2==0,i/2==1,i/2==2)*(i%2?-1:1);
            if(dot(s_SkyCube.SampleLevel(pointSampler,dir,0).rgb,dir)<0.99)return 0;
        }
        return float4(s_ScreenBuffer.Load(q).rgb+extra.Load(q).rgb,s_SceneDepthBuffer.Load(q));
    }
    Texture2D<float4> original:register(t4);
    float4 plain(float4 p:SV_Position):SV_Target{return original.Load(int3(p.xy,0));}
    )";
    Ref<ID3DBlob> vs,ps,plain;
    OK(D3DCompile(code,sizeof(code),nullptr,nullptr,nullptr,"vs","vs_5_0",0,0,&vs,nullptr));
    OK(D3DCompile(code,sizeof(code),nullptr,nullptr,nullptr,"ps","ps_5_0",0,0,&ps,nullptr));
    OK(D3DCompile(code,sizeof(code),nullptr,nullptr,nullptr,"plain","ps_5_0",0,0,&plain,nullptr));
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature=root.Get();
    pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
    pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    pd.SampleMask=UINT_MAX;pd.SampleDesc.Count=1;
    pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask=15;
    pd.DepthStencilState.DepthEnable=TRUE;
    pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
    pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    pd.DSVFormat=DXGI_FORMAT_D32_FLOAT;
    pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
    Ref<PSO> pso,other;
    OK(d->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pso)));
    auto match=get<Pipeline>(pso.Get());
    CHECK(match && match->info.slots[0]==4 && match->info.slots[1]==5);
    pd.PS={plain->GetBufferPointer(),plain->GetBufferSize()};
    OK(d->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&other)));
    Ref<ID3DBlob> skyVS,skyPS;
    OK(D3DCompile(code,sizeof(code),nullptr,nullptr,nullptr,"skyVS","vs_5_0",0,0,&skyVS,nullptr));
    OK(D3DCompile(code,sizeof(code),nullptr,nullptr,nullptr,"skyPS","ps_5_0",0,0,&skyPS,nullptr));
    for(auto shader:{skyVS.Get(),skyPS.Get()}){
        Record record{};
        memcpy(record.id,static_cast<BYTE*>(shader->GetBufferPointer())+4,16);
        record.info.history=shader==skyVS.Get()?15:14;
        materialShaders.push_back(record);
    }
    pd.VS={skyVS->GetBufferPointer(),skyVS->GetBufferSize()};
    pd.PS={skyPS->GetBufferPointer(),skyPS->GetBufferSize()};
    Ref<PSO> sky;
    OK(d->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&sky)));
    CHECK(get<Pipeline>(sky.Get())->sky);
    // Optional loose tester materials. Validate the actual stripped bytecode
    // against a root signature with the sky constants visible to both stages.
    if(argc==3){
        CHECK(loadBindings(argv[1])&&loadBindings(argv[2],true));
        bool water=false;
        for(auto& rec:materialShaders)
            water|=rec.info.slots[0]==3&&rec.info.slots[1]==4&&rec.info.slots[2]==9;
        CHECK(water);
        FILE* f=nullptr;
        CHECK(!_wfopen_s(&f,argv[2],L"rb"));
        fseek(f,0,SEEK_END);long bytes=ftell(f);rewind(f);
        CHECK(bytes>0&&bytes<64*1024*1024);
        std::vector<BYTE> data(bytes);
        CHECK(fread(data.data(),1,data.size(),f)==data.size());
        fclose(f);
        D3D12_DESCRIPTOR_RANGE constants{D3D12_DESCRIPTOR_RANGE_TYPE_CBV,14,0,0,0};
        D3D12_ROOT_PARAMETER param{};param.DescriptorTable={1,&constants};
        D3D12_ROOT_SIGNATURE_DESC layout{1,&param};
        layout.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        Ref<ID3DBlob> serialized;Ref<Root> materialRoot;
        OK(D3D12SerializeRootSignature(&layout,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,nullptr));
        OK(d->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&materialRoot)));
        auto actual=pd;
        actual.pRootSignature=materialRoot.Get();
        actual.VS={};actual.PS={};
        D3D12_INPUT_ELEMENT_DESC inputs[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,12},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,28},
            {"TEXCOORD",7,DXGI_FORMAT_R32G32B32A32_FLOAT,1,0,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
            {"TEXCOORD",6,DXGI_FORMAT_R32G32B32A32_FLOAT,1,16,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
            {"TEXCOORD",5,DXGI_FORMAT_R32G32B32A32_FLOAT,1,32,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1}
        };
        actual.InputLayout={inputs,6};
        int pairs=0;
        for(size_t i=0;i+10<data.size();++i){
            Record rec{};const BYTE* shader=nullptr;
            if(!parseBinding(data.data()+i,data.size()-i,rec,&shader))continue;
            if(rec.info.history!=14&&rec.info.history!=15)continue;
            auto& stage=rec.info.history==14?actual.PS:actual.VS;
            stage={shader,readMaterialUint(shader+24)};
            if(actual.VS.BytecodeLength&&actual.PS.BytecodeLength){
                printf("Sky pair %d\n",pairs+1);
                Ref<PSO> material;
                OK(d->CreateGraphicsPipelineState(&actual,IID_PPV_ARGS(&material)));
                CHECK(get<Pipeline>(material.Get())->sky);
                ++pairs;actual.VS={};actual.PS={};
            }
        }
        CHECK(pairs>0);
        printf("Validated %d sky pairs and water slots 3, 4, 9\n",pairs);
    }
    Ref<ID3D12Fence> fence;
    OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    for(UINT frame=0;frame<2;frame++){
        if(frame){
            OK(a->Reset());
            CHECK(!get<Lifetime>(a.Get()));
            OK(l->Reset(a.Get(),pso.Get()));
            d->CopyDescriptorsSimple(3,dest,cpu,resources);
            transition(l.Get(),color.Get(),sourceState,rtState);
        }else l->SetPipelineState(pso.Get());
        FLOAT clearColor[]={frame?.8f:.4f,.6f,.2f,1};
        l->ClearRenderTargetView(rt,clearColor,0,nullptr);
        l->ClearDepthStencilView(ds,D3D12_CLEAR_FLAG_DEPTH,.5f,0,0,nullptr);
        l->OMSetRenderTargets(1,&rt,FALSE,&ds);
        l->SetGraphicsRootSignature(root.Get());
        l->SetDescriptorHeaps(1,heap.GetAddressOf());
        auto table=heap->GetGPUDescriptorHandleForHeapStart();table.ptr+=step;
        l->SetGraphicsRootDescriptorTable(0,table);
        l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D12_VIEWPORT viewport{0,0,32,16,0,1};
        l->RSSetViewports(1,&viewport);
        D3D12_RECT scissor{0,0,16,16};l->RSSetScissorRects(1,&scissor);
        l->SetPipelineState(sky.Get());
        l->DrawInstanced(3,1,0,0);
        CHECK(get<State>(l.Get())->cube);
        l->ClearRenderTargetView(rt,clearColor,0,nullptr);
        l->ClearDepthStencilView(ds,D3D12_CLEAR_FLAG_DEPTH,.5f,0,0,nullptr);
        flipMode=frame?2:1;
        D3D12_RECT bottom{0,8,32,16};
        float alternate[4]{};
        if(frame)l->ClearRenderTargetView(rt,alternate,1,&bottom);
        l->SetPipelineState(pso.Get());
        l->DrawInstanced(3,1,0,0);
        l->DrawInstanced(3,1,0,0);
        CHECK(boundCount==2*(frame+1));
        auto lifetime=get<Lifetime>(a.Get());
        CHECK(lifetime && lifetime->snapshots.size()==1);
        scissor={16,0,32,16};l->RSSetScissorRects(1,&scissor);
        l->SetPipelineState(other.Get());
        l->DrawInstanced(3,1,0,0);
        transition(l.Get(),color.Get(),rtState,sourceState);
        D3D12_TEXTURE_COPY_LOCATION to{},from{};
        to.pResource=read.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint.Footprint={pd.RTVFormats[0],32,16,1,256};
        from.pResource=color.Get();
        l->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        OK(l->Close());
        ID3D12CommandList* lists[]={l.Get()};
        q->ExecuteCommandLists(1,lists);
        OK(q->Signal(fence.Get(),frame+1));
        OK(fence->SetEventOnCompletion(frame+1,nullptr));
        OK(d->GetDeviceRemovedReason());
        BYTE* ptr=nullptr;OK(read->Map(0,nullptr,reinterpret_cast<void**>(&ptr)));
        ptr+=256*8+8*4;
        printf("D3D12 WARP frame %u: %u %u %u %u, restored %u\n",frame,ptr[0],ptr[1],ptr[2],ptr[3],ptr[64]);
        CHECK(ptr[0]==(frame?204:102)&&ptr[1]==153&&ptr[2]==51&&ptr[3]==128&&ptr[64]==0);
        read->Unmap(0,nullptr);
    }
    return 0;
}

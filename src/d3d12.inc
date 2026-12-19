// D3D12 uses explicit recording state. Keep each list independent and let
// its allocator own GPU references until the application's next safe Reset.
#include <d3d12shader.h>
#include <memory>
#include <set>
#pragma comment(lib,"d3d12")
namespace cb12 {
using Dev=ID3D12Device;
using List=ID3D12GraphicsCommandList;
using Alloc=ID3D12CommandAllocator;
using Heap=ID3D12DescriptorHeap;
using Resource=ID3D12Resource;
using PSO=ID3D12PipelineState;
using Root=ID3D12RootSignature;
using CPU=D3D12_CPU_DESCRIPTOR_HANDLE;
using GPU=D3D12_GPU_DESCRIPTOR_HANDLE;
constexpr auto resources=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
constexpr auto readState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr auto destState=D3D12_RESOURCE_STATE_COPY_DEST;
constexpr auto sourceState=D3D12_RESOURCE_STATE_COPY_SOURCE;
constexpr GUID dataId={0x73e992d8,0x7410,0x4a60,{0x8b,0x66,0xa3,0x37,0x72,0x8f,0x71,0x91}};

struct Attachment : IUnknown {
    std::atomic<ULONG> refs{1};
    virtual ~Attachment()=default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown)return E_NOINTERFACE;
        *out=static_cast<IUnknown*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {
        auto n=--refs;if(!n)delete this;return n;
    }
};
template<class T> Ref<T> get(ID3D12Object* object){
    Ref<T> result;
    IUnknown* p=nullptr;
    UINT size=sizeof p;
    if(object && SUCCEEDED(object->GetPrivateData(dataId,&size,&p)) && p)
        result.Attach(static_cast<T*>(static_cast<Attachment*>(p)));
    return result;
}
template<class T> Ref<T> attach(ID3D12Object* object){
    Ref<T> p;p.Attach(new T);
    if(FAILED(object->SetPrivateDataInterface(dataId,p.Get())))p.Reset();
    return p;
}
struct Pipeline : Attachment {
    ScreenKey key{};
    Info info;
    Ref<PSO> sky;
};
static Info builtIn(D3D12_SHADER_BYTECODE code){
    if(!code.pShaderBytecode||code.BytecodeLength<32)return {};
    auto key=static_cast<const BYTE*>(code.pShaderBytecode)+4;
    for(auto& rec:materialShaders)if(!memcmp(key,rec.id,16))return rec.info;
    for(auto& rec:shaders)if(!memcmp(key,rec.id,16))return rec.info;
    return {};
}
static bool skyPair(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& p){
    auto vs=builtIn(p.VS),ps=builtIn(p.PS);
    return (ps.history==14&&vs.history==15) || ((ps.history==8||ps.history==12)&&vs.history==9) ||
           (ps.history==2&&(vs.history==11||(vs.history==3&&vs.mask)));
}
static Info recognize(D3D12_SHADER_BYTECODE shader,ScreenKey& key){
    Info result;
    auto code=static_cast<const BYTE*>(shader.pShaderBytecode);
    if(!code || shader.BytecodeLength<32 || memcmp(code,"DXBC",4))return result;
    memcpy(key.data(),code+4,16);
    auto known=builtIn(shader);
    if(namedPixel(known))return known;
    Ref<ID3D12ShaderReflection> r;
    D3D12_SHADER_DESC desc{};
    if(SUCCEEDED(D3DReflect(code,shader.BytecodeLength,IID_PPV_ARGS(&r))) && SUCCEEDED(r->GetDesc(&desc))){
        for(UINT i=0;i<desc.BoundResources;++i){
            D3D12_SHADER_INPUT_BIND_DESC b{};
            if(FAILED(r->GetResourceBindingDesc(i,&b))||!b.Name||b.Space||b.BindCount!=1||
               b.Type!=D3D_SIT_TEXTURE||b.BindPoint>=16)continue;
            int n=bufferIndex(b.Name);
            if(n>=0 && b.Dimension==(n==2?D3D_SRV_DIMENSION_TEXTURECUBE:D3D_SRV_DIMENSION_TEXTURE2D))
                result.slots[n]=int(b.BindPoint);
        }
    }
    return result;
}
struct Table {
    UINT index=0,count=0;
    std::array<int,16> offsets;
    Table(){offsets.fill(-1);}
};
struct Signature : Attachment {
    std::vector<Table> tables;
    bool valid=false;
    void parse(const void* data,SIZE_T len){
        Ref<ID3D12VersionedRootSignatureDeserializer> r;
        const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* version=nullptr;
        if(FAILED(D3D12CreateVersionedRootSignatureDeserializer(data,len,IID_PPV_ARGS(&r))) ||
           FAILED(r->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_0,&version)))return;
        const auto& desc=version->Desc_1_0;
        for(UINT i=0;i<desc.NumParameters;++i){
            auto& p=desc.pParameters[i];
            if(p.ParameterType!=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)continue;
            Table t;t.index=i;
            UINT cursor=0;
            for(UINT j=0;j<p.DescriptorTable.NumDescriptorRanges;++j){
                auto& range=p.DescriptorTable.pDescriptorRanges[j];
                if(range.RangeType==D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER)continue;
                if(range.OffsetInDescriptorsFromTableStart!=D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND)
                    cursor=range.OffsetInDescriptorsFromTableStart;
                if(cursor>256 || range.NumDescriptors>256-cursor)return;
                if(range.RangeType==D3D12_DESCRIPTOR_RANGE_TYPE_SRV && !range.RegisterSpace &&
                   (p.ShaderVisibility==D3D12_SHADER_VISIBILITY_PIXEL || p.ShaderVisibility==D3D12_SHADER_VISIBILITY_ALL)){
                    for(UINT k=0;k<range.NumDescriptors && k+range.BaseShaderRegister<16;++k)
                        t.offsets[k+range.BaseShaderRegister]=int(cursor+k);
                }
                cursor+=range.NumDescriptors;
                t.count=std::max(cursor,t.count);
            }
            if(t.count)tables.push_back(t);
        }
        valid=true;
    }
};
struct Target {
    Resource* resource=nullptr;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    D3D12_RESOURCE_STATES state=D3D12_RESOURCE_STATE_COMMON;
};
struct HeapInfo : Attachment {
    CPU start{};
    GPU gpu{};
    UINT stride=0,count=0;
    Ref<Heap> mirror;
    std::vector<bool> initialized;
    std::map<SIZE_T,Target> targets;
    ~HeapInfo() override;
};
static std::recursive_mutex heapLock;
static std::map<SIZE_T,HeapInfo*> heaps;
HeapInfo::~HeapInfo(){
    std::lock_guard guard(heapLock);
    heaps.erase(start.ptr);
}
static HeapInfo* lookup(CPU h){
    auto it=heaps.upper_bound(h.ptr);
    if(it==heaps.begin())return nullptr;
    auto p=(--it)->second;
    return (h.ptr-p->start.ptr)/p->stride<p->count?p:nullptr;
}
static Target target(CPU h){
    std::lock_guard guard(heapLock);
    if(auto p=lookup(h)){
        auto it=p->targets.find(h.ptr);
        if(it!=p->targets.end())return it->second;
    }
    return {};
}
static void remember(CPU h,Target t){
    std::lock_guard guard(heapLock);
    if(auto p=lookup(h))p->targets[h.ptr]=t;
}
// Shader-visible heaps cannot be sources of CopyDescriptors. Replicate CPU
// writes into a non-visible heap, then clone only the bound graphics tables.
static CPU mirror(CPU h){
    auto p=lookup(h);
    if(!p||!p->mirror)return {};
    auto offset=h.ptr-p->start.ptr;
    p->initialized[offset/p->stride]=true;
    return {p->mirror->GetCPUDescriptorHandleForHeapStart().ptr+offset};
}
struct Snapshot {
    bool flip=false;
    Ref<Resource> color,depth;
    Resource* rt=nullptr;
    Resource* ds=nullptr;
    DXGI_FORMAT format[2]{};
};
struct Lifetime : Attachment {
    std::vector<std::unique_ptr<Snapshot>> snapshots;
    std::vector<Ref<Heap>> tables;
    std::vector<Ref<Resource>> cubes;
    std::vector<Ref<PSO>> skyPipelines;
};
struct State : Attachment {
    Alloc* allocator=nullptr;
    PSO* current=nullptr;
    Ref<Pipeline> pipeline;
    Root *graphics=nullptr,*compute=nullptr;
    Ref<Signature> signature;
    Target rt,ds;
    Heap *heap=nullptr,*samplers=nullptr;
    std::array<GPU,64> gt{},ct{};
    bool unsupported=false;
    Snapshot* last=nullptr;
    CPU rtv{},dsv{};
    D3D12_VIEWPORT viewport{};
    D3D12_RECT scissor{};
    Ref<Resource> cube;
    Ref<Heap> faces;
    bool sampling=false;
    std::map<Resource*,D3D12_RESOURCE_STATES> states;
};
static DXGI_FORMAT depthFormat(DXGI_FORMAT format,DXGI_FORMAT& view){
    switch(format){
    case DXGI_FORMAT_D16_UNORM:view=DXGI_FORMAT_R16_UNORM;return DXGI_FORMAT_R16_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT:view=DXGI_FORMAT_R32_FLOAT;return DXGI_FORMAT_R32_TYPELESS;
    case DXGI_FORMAT_D24_UNORM_S8_UINT:view=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;return DXGI_FORMAT_R24G8_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:view=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;return DXGI_FORMAT_R32G8X24_TYPELESS;
    default:return DXGI_FORMAT_UNKNOWN;
    }
}
static bool prepare(Dev* device,Target src,bool depth,Ref<Resource>& dst,DXGI_FORMAT& fmt){
    if(!src.resource)return false;
    auto desc=src.resource->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.DepthOrArraySize!=1 ||
       desc.SampleDesc.Count!=1 || desc.MipLevels!=1 || !desc.Width || !desc.Height)return false;
    fmt=src.format;
    if(depth)desc.Format=depthFormat(src.format,fmt);
    if(desc.Format==DXGI_FORMAT_UNKNOWN || fmt==DXGI_FORMAT_UNKNOWN)return false;
    desc.Flags=D3D12_RESOURCE_FLAG_NONE;
    desc.Alignment=0;
    desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
    D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
    hp.CreationNodeMask=hp.VisibleNodeMask=1;
    return SUCCEEDED(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,destState,nullptr,IID_PPV_ARGS(&dst)));
}

#define CB12(name,ret,...) static ret STDMETHODCALLTYPE name(__VA_ARGS__); \
    static decltype(&name) orig##name; static ret STDMETHODCALLTYPE name(__VA_ARGS__)
CB12(makeHeap,HRESULT,Dev* d,const D3D12_DESCRIPTOR_HEAP_DESC* desc,REFIID iid,void** out){
    HRESULT hr=origmakeHeap(d,desc,iid,out);
    if(FAILED(hr)||!out||!*out||!desc || desc->Type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)return hr;
    bool visible=desc->Type==resources && (desc->Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE);
    if(desc->Type==resources&&!visible)return hr;
    Ref<Heap> h;
    if(FAILED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&h))))return hr;
    auto info=attach<HeapInfo>(h.Get());
    if(!info)return hr;
    info->start=h->GetCPUDescriptorHandleForHeapStart();
    info->stride=d->GetDescriptorHandleIncrementSize(desc->Type);
    info->count=desc->NumDescriptors;
    if(visible){
        auto cpu=*desc;cpu.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if(FAILED(origmakeHeap(d,&cpu,IID_PPV_ARGS(&info->mirror))))return hr;
        info->gpu=h->GetGPUDescriptorHandleForHeapStart();
        info->initialized.resize(info->count);
    }
    std::lock_guard guard(heapLock);
    heaps[info->start.ptr]=info.Get();
    return hr;
}
CB12(makeRT,void,Dev* d,Resource* r,const D3D12_RENDER_TARGET_VIEW_DESC* v,CPU h){
    origmakeRT(d,r,v,h);
    Target t;
    if(r&&(!v||v->ViewDimension==D3D12_RTV_DIMENSION_TEXTURE2D))
        t={r,v&&v->Format!=DXGI_FORMAT_UNKNOWN?v->Format:r->GetDesc().Format,D3D12_RESOURCE_STATE_RENDER_TARGET};
    remember(h,t);
}
CB12(makeDS,void,Dev* d,Resource* r,const D3D12_DEPTH_STENCIL_VIEW_DESC* v,CPU h){
    origmakeDS(d,r,v,h);
    Target t;
    if(r&&(!v||v->ViewDimension==D3D12_DSV_DIMENSION_TEXTURE2D))
        t={r,v&&v->Format!=DXGI_FORMAT_UNKNOWN?v->Format:r->GetDesc().Format,
           v&&(v->Flags&D3D12_DSV_FLAG_READ_ONLY_DEPTH)?D3D12_RESOURCE_STATE_DEPTH_READ:D3D12_RESOURCE_STATE_DEPTH_WRITE};
    remember(h,t);
}
CB12(makeSRV,void,Dev* d,Resource* r,const D3D12_SHADER_RESOURCE_VIEW_DESC* v,CPU h){
    origmakeSRV(d,r,v,h);
    std::lock_guard guard(heapLock);
    auto m=mirror(h);if(m.ptr)origmakeSRV(d,r,v,m);
}
CB12(makeCBV,void,Dev* d,const D3D12_CONSTANT_BUFFER_VIEW_DESC* v,CPU h){
    origmakeCBV(d,v,h);
    std::lock_guard guard(heapLock);
    auto m=mirror(h);if(m.ptr)origmakeCBV(d,v,m);
}
CB12(makeUAV,void,Dev* d,Resource* r,Resource* counter,const D3D12_UNORDERED_ACCESS_VIEW_DESC* v,CPU h){
    origmakeUAV(d,r,counter,v,h);
    std::lock_guard guard(heapLock);
    auto m=mirror(h);if(m.ptr)origmakeUAV(d,r,counter,v,m);
}
using Kind=D3D12_DESCRIPTOR_HEAP_TYPE;
CB12(copySimple,void,Dev* d,UINT count,CPU dst,CPU src,Kind type){
    origcopySimple(d,count,dst,src,type);
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)return;
    std::lock_guard guard(heapLock);
    UINT step=d->GetDescriptorHandleIncrementSize(type);
    if(type==resources){
        auto m=mirror(dst);
        if(!m.ptr)return;
        origcopySimple(d,count,m,src,type);
        for(UINT i=1;i<count;i++)mirror({dst.ptr+SIZE_T(i)*step});
    }else for(UINT i=0;i<count;i++)
        remember({dst.ptr+SIZE_T(i)*step},target({src.ptr+SIZE_T(i)*step}));
}
CB12(copyMany,void,Dev* d,UINT nd,const CPU* dst,const UINT* dn,UINT ns,const CPU* src,const UINT* sn,Kind type){
    origcopyMany(d,nd,dst,dn,ns,src,sn,type);
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)return;
    UINT step=d->GetDescriptorHandleIncrementSize(type);
    std::lock_guard guard(heapLock);
    UINT j=0,k=0;
    for(UINT i=0;i<nd;i++)for(UINT a=0;a<(dn?dn[i]:1);a++){
        while(j<ns && k>=(sn?sn[j]:1)){++j;k=0;}
        if(j>=ns)return;
        CPU to{dst[i].ptr+SIZE_T(a)*step},from{src[j].ptr+SIZE_T(k++)*step};
        if(type==resources){
            auto m=mirror(to);if(m.ptr)origcopySimple(d,1,m,from,type);
        }else remember(to,target(from));
    }
}
CB12(makeRoot,HRESULT,Dev* d,UINT node,const void* data,SIZE_T size,REFIID iid,void** out){
    auto hr=origmakeRoot(d,node,data,size,iid,out);
    if(SUCCEEDED(hr)&&out&&*out){
        Ref<Root> r;
        if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&r)))){
            auto sig=attach<Signature>(r.Get());
            if(sig)sig->parse(data,size);
        }
    }
    return hr;
}
static Ref<PSO> skyPipeline(Dev* d,D3D12_GRAPHICS_PIPELINE_STATE_DESC p);
CB12(makePipeline,HRESULT,Dev* d,const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,REFIID iid,void** out){
    auto hr=origmakePipeline(d,desc,iid,out);
    if(SUCCEEDED(hr)&&out&&*out&&desc&&desc->PS.BytecodeLength){
        Ref<PSO> p;
        if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&p)))){
            auto pipeline=attach<Pipeline>(p.Get());
            if(pipeline){
                pipeline->info=recognize(desc->PS,pipeline->key);
                if(skyPair(*desc))pipeline->sky=skyPipeline(d,*desc);
            }
        }
    }
    return hr;
}
static Ref<PSO> skyPipeline(Dev* d,D3D12_GRAPHICS_PIPELINE_STATE_DESC p){
    if(p.GS.BytecodeLength||p.NumRenderTargets!=1||p.StreamOutput.NumEntries||
       p.PrimitiveTopologyType!=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE)return {};
    static Ref<ID3DBlob> standard=[](){Ref<ID3DBlob> code;Engine::compileSky(code);return code;}();
    // The v6 sky vertex shader emits a screen quad. Supply the unnormalized
    // direction per corner so the fragment shader normalizes after interpolation.
    static Ref<ID3DBlob> quad=[](){
        constexpr char source[]=R"(
struct In { float4 pos:SV_Position; float2 uv:TEXCOORD4; float3 world:TEXCOORD3; };
struct Out { float4 pos:SV_Position; float2 uv:TEXCOORD4; float3 world:TEXCOORD3; uint layer:SV_RenderTargetArrayIndex; };
[maxvertexcount(18)]
void main(triangle In v[3], inout TriangleStream<Out> stream) {
    for(uint f=0;f<6;++f){
        for(uint i=0;i<3;++i){
            Out o; o.layer=f; o.uv=v[i].uv;
            float x=o.uv.x,y=o.uv.y;
            o.pos=float4(x,y,0,1);
            o.world=f==0?float3(1,y,-x):f==1?float3(-1,y,x):
                    f==2?float3(x,1,-y):f==3?float3(x,-1,y):
                    f==4?float3(x,y,1):float3(-x,y,-1);
            stream.Append(o);
        }
        stream.RestartStrip();
    }
})";
        Ref<ID3DBlob> code;
        D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"main","gs_5_0",0,0,&code,nullptr);
        return code;
    }();
    auto& gs=builtIn(p.PS).history==14?quad:standard;
    if(!gs)return {};
    p.GS={gs->GetBufferPointer(),gs->GetBufferSize()};
    p.DepthStencilState.DepthEnable=p.DepthStencilState.StencilEnable=FALSE;
    p.DSVFormat=DXGI_FORMAT_UNKNOWN;
    p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    p.RasterizerState.DepthClipEnable=TRUE;
    p.SampleDesc={1,0};p.CachedPSO={};
    p.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
    Ref<PSO> sky;
    if(FAILED(origmakePipeline(d,&p,IID_PPV_ARGS(&sky))))return {};
    return sky;
}
static bool watchList(List*,Alloc*);
static bool watchClosed(List*);
CB12(closeList,HRESULT,List* l){
    auto hr=origcloseList(l);
    if(SUCCEEDED(hr)&&l->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT){
        l->SetPrivateDataInterface(dataId,nullptr);
        watchClosed(l);
    }
    return hr;
}
CB12(makeList1,HRESULT,ID3D12Device4* d,UINT node,D3D12_COMMAND_LIST_TYPE type,D3D12_COMMAND_LIST_FLAGS flags,REFIID iid,void** out){
    auto hr=origmakeList1(d,node,type,flags,iid,out);
    if(SUCCEEDED(hr)&&out&&*out&&type==D3D12_COMMAND_LIST_TYPE_DIRECT){
        Ref<List> l;
        if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&l))))watchClosed(l.Get());
    }
    return hr;
}
CB12(makeList,HRESULT,Dev* d,UINT node,D3D12_COMMAND_LIST_TYPE type,Alloc* a,PSO* p,REFIID iid,void** out){
    auto hr=origmakeList(d,node,type,a,p,iid,out);
    if(SUCCEEDED(hr)&&out&&*out&&type==D3D12_COMMAND_LIST_TYPE_DIRECT){
        Ref<List> l;
        if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&l)))){
            if(!watchList(l.Get(),a))return hr;
            auto s=attach<State>(l.Get());
            if(s){s->allocator=a;s->current=p;s->pipeline=get<Pipeline>(p);}
        }
    }
    return hr;
}
CB12(recycle,HRESULT,Alloc* a){
    auto hr=origrecycle(a);
    if(SUCCEEDED(hr)&&get<Lifetime>(a))a->SetPrivateDataInterface(dataId,nullptr);
    return hr;
}
CB12(reset,HRESULT,List* l,Alloc* a,PSO* p){
    auto hr=origreset(l,a,p);
    if(SUCCEEDED(hr)&&l->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT&&watchList(l,a)){
        auto s=attach<State>(l);
        if(s){s->allocator=a;s->current=p;s->pipeline=get<Pipeline>(p);}
    }
    return hr;
}
CB12(clear,void,List* l,PSO* p){
    origclear(l,p);
    if(auto old=get<State>(l)){
        auto s=attach<State>(l);
        if(s){s->allocator=old->allocator;s->current=p;s->pipeline=get<Pipeline>(p);s->states.swap(old->states);}
    }
}
CB12(pipeline,void,List* l,PSO* p){
    origpipeline(l,p);
    if(auto s=get<State>(l)){s->current=p;s->pipeline=get<Pipeline>(p);}
}
CB12(barriers,void,List* l,UINT n,const D3D12_RESOURCE_BARRIER* b){
    origbarriers(l,n,b);
    if(auto s=get<State>(l))for(UINT i=0;i<n;i++){
        if(b[i].Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)continue;
        auto& tr=b[i].Transition;
        if(tr.Subresource!=0 && tr.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)continue;
        s->states[tr.pResource]=tr.StateAfter;
        if(s->last&&(s->last->rt==tr.pResource||s->last->ds==tr.pResource))s->last=nullptr;
    }
}
CB12(outputs,void,List* l,UINT n,const CPU* rt,BOOL single,const CPU* depth){
    origoutputs(l,n,rt,single,depth);
    if(auto s=get<State>(l)){
        s->rt=n==1&&rt?target(*rt):Target{};
        s->ds=depth?target(*depth):Target{};
        s->rtv=n==1&&rt?*rt:CPU{};s->dsv=depth?*depth:CPU{};
        if(s->last&&(s->last->rt!=s->rt.resource||s->last->ds!=s->ds.resource))s->last=nullptr;
    }
}
CB12(viewports,void,List* l,UINT n,const D3D12_VIEWPORT* vp){
    origviewports(l,n,vp);
    if(auto s=get<State>(l))s->viewport=n==1?*vp:D3D12_VIEWPORT{};
}
CB12(scissors,void,List* l,UINT n,const D3D12_RECT* rect){
    origscissors(l,n,rect);
    if(auto s=get<State>(l))s->scissor=n==1?*rect:D3D12_RECT{};
}
CB12(bindHeaps,void,List* l,UINT n,Heap* const* h){
    origbindHeaps(l,n,h);
    if(auto s=get<State>(l)){
        Heap *r=nullptr,*sampler=nullptr;
        for(UINT i=0;i<n;i++){
            if(h[i]->GetDesc().Type==resources)r=h[i];else sampler=h[i];
        }
        if(r!=s->heap||sampler!=s->samplers){s->gt={};s->ct={};}
        s->heap=r;s->samplers=sampler;
    }
}
CB12(graphicsRoot,void,List* l,Root* root){
    origgraphicsRoot(l,root);
    if(auto s=get<State>(l);s&&s->graphics!=root){
        s->graphics=root;s->signature=get<Signature>(root);s->gt={};
    }
}
CB12(computeRoot,void,List* l,Root* root){
    origcomputeRoot(l,root);
    if(auto s=get<State>(l);s&&s->compute!=root){s->compute=root;s->ct={};}
}
CB12(graphicsTable,void,List* l,UINT index,GPU h){
    origgraphicsTable(l,index,h);
    if(auto s=get<State>(l);s&&index<64)s->gt[index]=h;
}
CB12(computeTable,void,List* l,UINT index,GPU h){
    origcomputeTable(l,index,h);
    if(auto s=get<State>(l);s&&index<64)s->ct[index]=h;
}
CB12(bundle,void,List* l,List* other){
    origbundle(l,other);
    if(auto s=get<State>(l))s->unsupported=true;
}

static void transition(List* l,Resource* r,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
    if(before==after)return;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    origbarriers(l,1,&barrier);
}
static void capture(List* l,Target src,Resource* dst,bool flip=false){
    transition(l,src.resource,src.state,sourceState);
    if(flip){
        auto desc=dst->GetDesc();
        D3D12_TEXTURE_COPY_LOCATION to{},from{};
        to.pResource=dst;from.pResource=src.resource;
        for(UINT y=0;y<desc.Height;++y){
            D3D12_BOX row{0,y,0,UINT(desc.Width),y+1,1};
            l->CopyTextureRegion(&to,0,desc.Height-1-y,0,&from,&row);
        }
    }else l->CopyResource(dst,src.resource);
    transition(l,src.resource,sourceState,src.state);
    transition(l,dst,destState,readState);
}
static std::atomic_uint boundCount;
static bool bind(List* l,State& s){
    if(s.unsupported || !s.allocator || !s.pipeline || !s.signature || !s.signature->valid ||
       !s.heap || !s.rt.resource)return false;
    Info info=s.pipeline->info;
    if(!namedPixel(info)){
        std::lock_guard guard(screenMutex);
        auto it=screenIndex.find(s.pipeline->key);
        if(it==screenIndex.end())return false;
        info=it->second;
    }
    bool color=info.slots[0]>=0,depth=info.slots[1]>=0;
    bool sky=info.slots[2]>=0;
    if((!color&&!depth&&!sky)||(depth&&!s.ds.resource))return false;
    auto heap=get<HeapInfo>(s.heap);
    if(!heap||!heap->mirror)return false;
    auto rt=s.rt,ds=s.ds;
    if(auto it=s.states.find(rt.resource);it!=s.states.end())rt.state=it->second;
    if(rt.state!=D3D12_RESOURCE_STATE_RENDER_TARGET)return false;
    if(depth){
        if(auto it=s.states.find(ds.resource);it!=s.states.end())ds.state=it->second;
        if(!(ds.state&(D3D12_RESOURCE_STATE_DEPTH_READ|D3D12_RESOURCE_STATE_DEPTH_WRITE)))return false;
        auto a=rt.resource->GetDesc(),b=ds.resource->GetDesc();
        if(a.Width!=b.Width||a.Height!=b.Height)return false;
    }
    UINT total=0,step=heap->stride;
    int replace[3]={-1,-1,-1};
    std::array<int,64> offsets;offsets.fill(-1);
    for(auto& t:s.signature->tables){
        if(t.index>=64)return false;
        UINT64 gpu=s.gt[t.index].ptr;
        if(!gpu)continue;
        auto diff=gpu-heap->gpu.ptr;
        if(diff%step || diff/step+t.count>heap->count)return false;
        offsets[t.index]=int(total);
        for(int i=0;i<3;i++)if(info.slots[i]>=0 && info.slots[i]<16){
            int local=t.offsets[info.slots[i]];
            if(local>=0)replace[i]=int(total)+local;
        }
        total+=t.count;
    }
    if((color&&replace[0]<0)||(depth&&replace[1]<0)||(sky&&replace[2]<0)||!total||total>1024)return false;
    Ref<Dev> d;
    if(FAILED(l->GetDevice(IID_PPV_ARGS(&d))))return false;
    auto life=get<Lifetime>(s.allocator);
    if(!life)life=attach<Lifetime>(s.allocator);
    if(!life||life->tables.size()>=256)return false;
    auto snap=s.last;
    bool fresh=(color||depth)&&(!snap || (color&&(!snap->color||snap->flip!=flipScreen(info))) || (depth&&!snap->depth));
    if(fresh){
        if(life->snapshots.size()>=4)return false;
        auto next=std::make_unique<Snapshot>();
        next->flip=flipScreen(info);
        next->rt=rt.resource;next->ds=ds.resource;
        if(color&&!prepare(d.Get(),rt,false,next->color,next->format[0]))return false;
        if(depth&&!prepare(d.Get(),ds,true,next->depth,next->format[1]))return false;
        snap=next.get();
        life->snapshots.push_back(std::move(next));
    }
    D3D12_DESCRIPTOR_HEAP_DESC desc{resources,total,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
    Ref<Heap> temp;
    if(FAILED(origmakeHeap(d.Get(),&desc,IID_PPV_ARGS(&temp))))return false;
    auto start=temp->GetCPUDescriptorHandleForHeapStart();
    auto other=heap->mirror->GetCPUDescriptorHandleForHeapStart();
    {
        std::lock_guard guard(heapLock);
        for(auto& t:s.signature->tables){
            int offset=offsets[t.index];
            if(offset<0)continue;
            auto base=(s.gt[t.index].ptr-heap->gpu.ptr)/step;
            for(UINT j=0;j<t.count;j++){
                int slot=offset+int(j);
                CPU dest{start.ptr+SIZE_T(slot)*step};
                if(slot==replace[2]){
                    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
                    view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
                    view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
                    view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    view.TextureCube.MipLevels=1;
                    origmakeSRV(d.Get(),s.cube.Get(),&view,dest);
                }else if(slot==replace[0]||slot==replace[1]){
                    int i=slot==replace[0]?0:1;
                    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
                    view.Format=snap->format[i];view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
                    view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    view.Texture2D.MipLevels=1;
                    origmakeSRV(d.Get(),i?snap->depth.Get():snap->color.Get(),&view,dest);
                }else if(heap->initialized[base+j]){
                    origcopySimple(d.Get(),1,dest,{other.ptr+(base+j)*step},resources);
                }
            }
        }
    }
    life->tables.push_back(temp);
    if(fresh){
        if(color)capture(l,rt,snap->color.Get(),snap->flip);
        if(depth)capture(l,ds,snap->depth.Get());
        s.last=snap;
    }
    if(sky&&s.cube&&!s.sampling){
        transition(l,s.cube.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,readState);
        s.sampling=true;
    }
    Heap* active[]={temp.Get(),s.samplers};
    origbindHeaps(l,s.samplers?2:1,active);
    auto gpu=temp->GetGPUDescriptorHandleForHeapStart();
    for(UINT i=0;i<64;i++)if(s.gt[i].ptr)
        origgraphicsTable(l,i,offsets[i]<0?s.gt[i]:GPU{gpu.ptr+UINT64(offsets[i])*step});
    if(++boundCount==1)logmsg("D3D12 named texture snapshot bound");
    return true;
}
// Keep sky reads and writes in one direct list. There is no dependency on
// which order other queues submit their lists.
template<class F> static void replaySky(List* l,State& s,F draw){
    if(s.unsupported||!s.allocator||!s.rt.resource||!s.viewport.Width||!s.viewport.Height||
       s.scissor.right<=s.scissor.left||s.scissor.bottom<=s.scissor.top||
       target(s.rtv).resource!=s.rt.resource||
       (s.dsv.ptr&&(!s.ds.resource||target(s.dsv).resource!=s.ds.resource)))return;
    auto life=get<Lifetime>(s.allocator);
    if(!life)life=attach<Lifetime>(s.allocator);
    if(!life)return;
    constexpr UINT side=128;
    if(!s.cube){
        if(life->cubes.size()>=4)return;
        Ref<Dev> d;
        if(FAILED(l->GetDevice(IID_PPV_ARGS(&d))))return;
        D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
        hp.CreationNodeMask=hp.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC td{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,side,side,6,1,
            DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1};
        if(FAILED(origmakeHeap(d.Get(),&hd,IID_PPV_ARGS(&s.faces)))||
           FAILED(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,
                nullptr,IID_PPV_ARGS(&s.cube))))return;
        life->cubes.push_back(s.cube);
        auto handle=s.faces->GetCPUDescriptorHandleForHeapStart();
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;view.Format=td.Format;
        view.Texture2DArray.ArraySize=6;
        origmakeRT(d.Get(),s.cube.Get(),&view,handle);
        const float clearColor[4]{};
        l->ClearRenderTargetView(handle,clearColor,0,nullptr);
    }
    life->skyPipelines.push_back(s.pipeline->sky);
    auto handle=s.faces->GetCPUDescriptorHandleForHeapStart();
    if(s.sampling){
        transition(l,s.cube.Get(),readState,D3D12_RESOURCE_STATE_RENDER_TARGET);
        s.sampling=false;
    }
    D3D12_VIEWPORT viewport{0,0,float(side),float(side),0,1};
    D3D12_RECT rect{0,0,side,side};
    origpipeline(l,s.pipeline->sky.Get());
    origoutputs(l,1,&handle,FALSE,nullptr);
    origviewports(l,1,&viewport);
    origscissors(l,1,&rect);
    draw();
    origscissors(l,1,&s.scissor);
    origviewports(l,1,&s.viewport);
    origoutputs(l,1,&s.rtv,FALSE,s.dsv.ptr?&s.dsv:nullptr);
    origpipeline(l,s.current);
}
template<class F> static void submitDraw(List* l,F draw){
    auto s=get<State>(l);
    if(s&&s->pipeline&&s->pipeline->sky){
        draw();replaySky(l,*s.Get(),draw);return;
    }
    if(!s || !bind(l,*s.Get()))return draw();
    draw();
    Heap* active[]={s->heap,s->samplers};
    origbindHeaps(l,s->samplers?2:1,active);
    for(UINT i=0;i<64;i++){
        if(s->gt[i].ptr)origgraphicsTable(l,i,s->gt[i]);
        if(s->ct[i].ptr)origcomputeTable(l,i,s->ct[i]);
    }
}
CB12(draw,void,List* l,UINT n,UINT instances,UINT start,UINT first){
    submitDraw(l,[&]{origdraw(l,n,instances,start,first);});
}
CB12(indexed,void,List* l,UINT n,UINT instances,UINT start,INT base,UINT first){
    submitDraw(l,[&]{origindexed(l,n,instances,start,base,first);});
}
#undef CB12

static std::mutex callbackLock;
static std::set<void**> registered;
template<class T,class F> static bool callback(T* object,UINT slot,F fn,F& original){
    auto entry=*reinterpret_cast<void***>(object)+slot;
    std::lock_guard guard(callbackLock);
    if(registered.count(entry))return true;
    if(original&&*entry!=reinterpret_cast<void*>(original))return false;
    DWORD previous;
    if(!VirtualProtect(entry,sizeof(void*),PAGE_READWRITE,&previous))return false;
    original=reinterpret_cast<F>(*entry);
    InterlockedExchangePointer(entry,reinterpret_cast<void*>(fn));
    VirtualProtect(entry,sizeof(void*),previous,&previous);
    registered.insert(entry);
    return true;
}
#define HOOK12(o,i,n) if(!callback(o,i,n,orig##n))return false
static bool watchClosed(List* l){return callback(l,10,reset,origreset);}
static bool watchList(List* l,Alloc* a){
    HOOK12(a,8,recycle);
    HOOK12(l,9,closeList);
    HOOK12(l,11,clear);
    HOOK12(l,21,viewports);
    HOOK12(l,22,scissors);
    HOOK12(l,25,pipeline);
    HOOK12(l,26,barriers);
    HOOK12(l,27,bundle);
    HOOK12(l,28,bindHeaps);
    HOOK12(l,29,computeRoot);
    HOOK12(l,30,graphicsRoot);
    HOOK12(l,31,computeTable);
    HOOK12(l,32,graphicsTable);
    HOOK12(l,46,outputs);
    HOOK12(l,12,draw);
    HOOK12(l,13,indexed);
    return true;
}
static bool install(Dev* d){
    Ref<Alloc> a;
    Ref<List> l;
    if(FAILED(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a)))||
       FAILED(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(&l))))return false;
    if(!watchList(l.Get(),a.Get())||FAILED(l->Close())||!watchClosed(l.Get()))return false;
    HOOK12(d,10,makePipeline);
    HOOK12(d,16,makeRoot);
    HOOK12(d,14,makeHeap);
    HOOK12(d,17,makeCBV);
    HOOK12(d,18,makeSRV);
    HOOK12(d,19,makeUAV);
    HOOK12(d,20,makeRT);
    HOOK12(d,21,makeDS);
    HOOK12(d,24,copySimple);
    HOOK12(d,23,copyMany);
    Ref<ID3D12Device4> d4;
    if(SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(&d4)))){
        HOOK12(d4.Get(),51,makeList1);
    }
    HOOK12(d,12,makeList);
#undef HOOK12
    return true;
}
static void start(){
    Ref<Dev> d;
    if(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d))))
        logmsg(install(d.Get())?"D3D12 callbacks installed":"D3D12 callbacks unavailable");
}
}



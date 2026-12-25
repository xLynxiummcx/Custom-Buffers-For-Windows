// Both standalone and shared rendering use this same capture program.
inline static constexpr char captureShader[]=R"(
   float4 vs(uint id:SV_VertexID):SV_Position{return float4(id==2?3:-1,id==1?3:-1,0,1);}
   Texture2D<float4> colorTex:register(t0);
   float4 flip(float4 p:SV_Position):SV_Target{
    uint w,h;colorTex.GetDimensions(w,h);
    return colorTex.Load(int3(int(p.x),int(h)-1-int(p.y),0));
   }
   Texture2DMS<float> ms:register(t1);
   // Bedrock uses forward depth (clear = 1). Preserve the nearest
   // covered surface even if sample zero contains the sky.
   float dep(float4 p:SV_Position):SV_Target{
    uint w,h,samples;
    ms.GetDimensions(w,h,samples);
    float nearest = ms.Load(int2(p.xy),0);
    [loop] for(uint i=1;i<samples;++i)
     nearest = min(nearest,ms.Load(int2(p.xy),i));
    return nearest;
   }
  )";

// The v2 frame stores near and far in separate vec4s (slots 7 and 8).
// Custom Buffers v6 expects NearFar.xy plus optional separate plane uniforms.
// Convert on the GPU without mapping game resources or stalling for readback.
static bool compileBuffers(BufferShaders& code){
 const char* src=captureShader;
 auto compile=[&](const char* name,Ref<ID3DBlob>& out){
  return SUCCEEDED(D3DCompile(src,strlen(src),nullptr,nullptr,nullptr,name,
      *name=='v'?"vs_5_0":"ps_5_0",0,0,&out,nullptr));
 };
 static std::once_flag once;
 std::call_once(once,[]{
  const char compute[]=R"(
    cbuffer Frame:register(b0){float4 frame[9];}
    RWStructuredBuffer<float4> planes:register(u0);
    [numthreads(1,1,1)] void main(){
      planes[0]=float4(frame[7].x,frame[8].x,0,0);
      planes[1]=frame[8];
    }
  )";
  D3DCompile(compute,sizeof(compute)-1,nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&planeCode,nullptr);
 });
 return planeCode && compile("vs",code.vs) &&
        compile("dep",code.depth) && compile("flip",code.flip);
}
inline static Ref<ID3DBlob> planeCode;
Ref<ID3D11ComputeShader> packShader;
Ref<ID3D11UnorderedAccessView> planeView;
Ref<B> planeOutput,packedPlanes;

bool prepareShared(const BufferShaders& code){
 auto makePixel=[&](const Ref<ID3DBlob>& b,Ref<P>& out){
  return SUCCEEDED(d->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&out));
 };
 if(FAILED(d->CreateVertexShader(code.vs->GetBufferPointer(),code.vs->GetBufferSize(),nullptr,&tri))||
    !makePixel(code.flip,flipPS)||!makePixel(code.depth,resolve))return false;
 if(!partial||!clean)return true;
 D3D11_BUFFER_DESC bd{32,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
 if(FAILED(d->CreateBuffer(&bd,nullptr,&packedPlanes)))return false;
 bd.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
 bd.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
 bd.StructureByteStride=16;
 D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
 view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
 view.Buffer.NumElements=2;
 return SUCCEEDED(d->CreateBuffer(&bd,nullptr,&planeOutput))&&
        SUCCEEDED(d->CreateUnorderedAccessView(planeOutput.Get(),&view,&planeView))&&
        SUCCEEDED(d->CreateComputeShader(planeCode->GetBufferPointer(),planeCode->GetBufferSize(),nullptr,&packShader));
}

B* packPlanes(B* frame){
 if(!packShader)return nullptr;
 D3D11_BUFFER_DESC desc{};
 frame->GetDesc(&desc);
 if(desc.ByteWidth<9*16)return nullptr;
 Ref<ID3DDeviceContextState> previous;
 c->SwapDeviceContextState(clean.Get(),&previous);
 c->CSSetConstantBuffers(0,1,&frame);
 c->CSSetShader(packShader.Get(),nullptr,0);
 c->CSSetUnorderedAccessViews(0,1,planeView.GetAddressOf(),nullptr);
 c->Dispatch(1,1,1);
 c->ClearState();
 c->CopyResource(packedPlanes.Get(),planeOutput.Get());
 c->SwapDeviceContextState(previous.Get(),nullptr);
 return packedPlanes.Get();
}

// Compute the shared horizon once per sky frame, keeping the time and color on GPU.
Ref<ID3D11ComputeShader> gradientFogCS;
Ref<B> gradientTime,gradientOutput,gradientColor;
Ref<ID3D11GeometryShader> fogGS[2];
Ref<ID3D11UnorderedAccessView> gradientUAV;
bool gradientFogValid=false,gradientFogFailed=false;
bool initGradientFog(){
 if(gradientFogCS)return true;
 if(gradientFogFailed)return false;
 gradientFogFailed=true;
 const char* palette=
 #include "sky_gradient.inc"
 ;
 std::string code="#define vec3 float3\n#define vec4 float4\n#define fract frac\n#define mix lerp\n";
 code+=palette;
 code+=R"(
 cbuffer Clock:register(b0){float4 time;}
 RWStructuredBuffer<float4> result:register(u0);
 [numthreads(1,1,1)] void main(){result[0]=float4(skyHorizon(time.x),1);}
 )";
 Ref<ID3DBlob> blob,err;
 Ref<ID3D11ComputeShader> cs;
 D3D11_BUFFER_DESC bd{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
 if(FAILED(D3DCompile(code.data(),code.size(),nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&blob,&err))||
    FAILED(d->CreateComputeShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&cs))||
    FAILED(d->CreateBuffer(&bd,nullptr,&gradientTime))||
    FAILED(d->CreateBuffer(&bd,nullptr,&gradientColor)))return false;
 bd.BindFlags=D3D11_BIND_UNORDERED_ACCESS;bd.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;bd.StructureByteStride=16;
 if(FAILED(d->CreateBuffer(&bd,nullptr,&gradientOutput)))return false;
 D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};ud.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;ud.Buffer.NumElements=1;
 if(FAILED(d->CreateUnorderedAccessView(gradientOutput.Get(),&ud,&gradientUAV)))return false;
 gradientFogCS=cs;return true;
}
void updateGradientFog(B* original,UINT first,UINT count,int offset){
 if(!original||offset<0||UINT(offset)+16>count*16||!initGradientFog())return;
 D3D11_BUFFER_DESC bd{};original->GetDesc(&bd);
 if(first*16ull+UINT(offset)+16>bd.ByteWidth)return;
 slice(gradientTime.Get(),0,original,first*16+UINT(offset),16);
 Ref<ID3D11ComputeShader> old;c->CSGetShader(&old,nullptr,nullptr);
 Ref<ID3D11UnorderedAccessView> uav;c->CSGetUnorderedAccessViews(0,1,&uav);
 Ref<B> saved;UINT start=0,len=0;c->CSGetConstantBuffers1(0,1,&saved,&start,&len);
 c->CSSetShader(gradientFogCS.Get(),nullptr,0);
 c->CSSetConstantBuffers(0,1,gradientTime.GetAddressOf());
 c->CSSetUnorderedAccessViews(0,1,gradientUAV.GetAddressOf(),nullptr);
 c->Dispatch(1,1,1);
 c->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
 c->CSSetShader(old.Get(),nullptr,0);
 c->CSSetConstantBuffers1(0,1,saved.GetAddressOf(),&start,&len);
 c->CopyResource(gradientColor.Get(),gradientOutput.Get());
 gradientFogValid=true;
}
// Only the visible draw gets the fog RGB override. Keep VS b0 (including
// any ranged section transforms) bound unchanged for every terrain pass.
template<typename F>void drawGradientFog(bool cutout,F draw){
 auto shader=fogGS[cutout].Get();
 if(!gradientFogValid||!shader){draw();return;}
 Ref<B> saved;UINT first=0,count=0;c->GSGetConstantBuffers1(8,1,&saved,&first,&count);
 c->GSSetConstantBuffers(8,1,gradientColor.GetAddressOf());
 c->GSSetShader(shader,nullptr,0);
 draw();
 c->GSSetShader(nullptr,nullptr,0);
 if(saved)c->GSSetConstantBuffers1(8,1,saved.GetAddressOf(),&first,&count);
 else c->GSSetConstantBuffers(8,1,saved.GetAddressOf());
}

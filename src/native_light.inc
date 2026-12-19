// The original VS stays bound for all three draws. These signatures mirror
// Minecraft 1.26.71.1 SM5 (including its packed lightmap and fog registers).
static const char* nativeLightCode=R"(
struct Terrain {
 float4 pos:SV_Position;
 #ifdef CUTOUT
 float4 extra:COLOR1;
 #endif
 float4 color:COLOR0;
 float2 flags:TEXCOORD2;
 float2 lightmap:TEXCOORD1;
 float4 fog:COLOR2;
 centroid float2 uv:TEXCOORD0;
 float3 world:TEXCOORD3;
 #ifdef CUTOUT
 float4 extra2:COLOR3;
 #endif
};
cbuffer Horizon:register(b8){float4 horizonColor;}
[maxvertexcount(3)]
void gradientFog(triangle Terrain vertices[3],inout TriangleStream<Terrain> stream){
 [unroll] for(int i=0;i<3;i++){
  Terrain v=vertices[i];
  v.fog.rgb=horizonColor.rgb;
  stream.Append(v);
 }
}
struct Sky {float4 pos:SV_Position;float4 color:COLOR0;float2 uv:TEXCOORD0;float3 world:TEXCOORD3;};
struct Axis {float4 dir:TEXCOORD0;};
// The native instanced VS builds world XYZ from three dot products.
// Preserve the exact input register order of both terrain layouts.
Axis instanceOrigin(float4 color:COLOR0,float3 pos:POSITION0,float2 uv:TEXCOORD0,
                    float2 light:TEXCOORD1,float4 x:TEXCOORD7,float4 y:TEXCOORD6,float4 z:TEXCOORD5){
 Axis o;o.dir=float4(x.w,y.w,z.w,1);return o;
}
[maxvertexcount(1)]
void firstOrigin(triangle Axis t[3],uint id:SV_PrimitiveID,inout PointStream<Axis> stream){
 if(id==0)stream.Append(t[0]);
}
[maxvertexcount(1)]
void celestial(triangle Sky t[3],uint id:SV_PrimitiveID,inout PointStream<Axis> stream){
 if(id!=0)return;
 float3 n=cross(t[1].world-t[0].world,t[2].world-t[0].world);
 if(dot(n,n)<1e-9)return;
 Axis a;
 a.dir=float4(normalize(n)*(n.y<0?-1:1),1);
 stream.Append(a);
}
// track reads only the first register at b9. The terrain stages read the
// resulting complete packet at b9, with the previous sun and texel phase.
cbuffer Light:register(b9){
 float4 direction,chunkOrigin,cameraDelta,phase,previousDirection;
}
cbuffer History:register(b10){float4 lastLight,lastOrigin,lastDelta,lastPhase;}
cbuffer NativeModel:register(b11){float4 modelColumns[12];}
cbuffer NativeProjection:register(b12){float4 projColumns[4];}
RWStructuredBuffer<float4> tracked:register(u0);
float3 project(float3 p,float3 L){
 float3 right=normalize(cross(abs(L.z)<.95?float3(0,0,1):float3(1,0,0),L));
 return float3(dot(p,right)/48,dot(p,cross(L,right))/48,.5-dot(p,L)/384);
}
[numthreads(1,1,1)]
void track(){
 float4 origin=modelColumns[11];
 // A section translation is sectionOrigin - camera. Reduce each origin
 // separately before subtraction to keep the low bits when draw order
 // switches between distant chunks. +Z travel decreases the model Z.
 bool valid=abs(origin.w-1)<.001 && all(abs(origin.xyz)<65536);
 bool paired=valid && lastOrigin.w>.5;
 float3 travel=0;
 if(paired){
  float3 now=frac(-origin.xyz/16.0);
  float3 prev=frac(-lastOrigin.xyz/16.0);
  float3 raw=(now-prev)*16.0;
  // The two possible directions meet at half a section. Pick the
  // equivalent step closest to recent motion, with at most two blocks
  // of influence. Never smooth the measured delta or move on a stop.
  float3 prediction=lastDelta.w>.5?clamp(lastDelta.xyz,-2.0,2.0):0;
  travel=raw-16.0*round((raw-prediction)/16.0);
 }
 float3 L=dot(direction.xyz,direction.xyz)>.5?normalize(direction.xyz):float3(-.6,.8,0);
 if(length(L-lastLight.xyz)<.00004)L=lastLight.xyz;
 // Keep the residual in light clip space. +Z moves along the second
 // light axis. Only the final depth lookup flips Y for D3D texture space.
 float2 texels=(project(travel,L).xy+lastPhase.xy)*(MAP_SIZE*.5);
 float2 snapped=paired?(texels-round(texels))/(MAP_SIZE*.5):0;
 tracked[0]=float4(L,direction.w);
 tracked[1]=valid?float4(origin.xyz,1):0;
 tracked[2]=float4(travel,paired?1:0);
 tracked[3]=float4(snapped,lastPhase.xy);
 tracked[4]=lastLight;
 // D3D depth endpoints: (A*z+B)/(C*z+D) = 0 and 1.
 // Use distances for either handedness and sort for reversed projection.
 float A=projColumns[2].z,B=projColumns[3].z,C=projColumns[2].w,D=projColumns[3].w;
 float z0=abs(B)/max(abs(A),1e-12);
 float z1=abs(D-B)/max(abs(C-A),1e-12);
 float nearZ=min(z0,z1),farZ=max(z0,z1);
 bool usable=abs(C)>.00001 && nearZ>0 && farZ>nearZ && nearZ<1e6;
 tracked[5]=float4(usable?nearZ:.05,usable?min(farZ,1e7):512,0,0);
 tracked[6]=float4(usable?min(farZ,1e7):512,0,0,0);
}
// The frame delta belongs to the first submitted section. Other sections
// must use that same camera origin in BOTH maps and receiver lookups.
// Remove only the residual translation, keeping block heights, slopes
// and the section's integer displacement intact. b11 is empty for batches.
float3 sectionDrift(){
 float4 model=modelColumns[11];
 float3 delta=model.xyz-chunkOrigin.xyz;
 float3 error=delta-16*round(delta/16);
 return chunkOrigin.w>.5 && abs(model.w-1)<.001 && all(abs(error)<2) ? error : 0;
}
// Conservative clipping in light space. Keep triangles crossing any edge,
// including off-camera casters. The vertex shader already ran on the GPU.
bool outsideMap(float3 a,float3 b,float3 c){
 float3 lo=min(a,min(b,c)),hi=max(a,max(b,c));
 return any(lo>float3(1,1,1))||any(hi<float3(-1,-1,0));
}
struct Cast {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
[maxvertexcount(3)]
void caster(triangle Terrain t[3], inout TriangleStream<Cast> stream){
 float3 drift=sectionDrift();
 float3 q[3];
 [unroll] for(int j=0;j<3;j++)q[j]=project(t[j].world-drift,direction.xyz)+float3(phase.xy,0);
 if(outsideMap(q[0],q[1],q[2]))return;
 [unroll] for(int i=0;i<3;i++){
  Cast o;o.pos=float4(q[i],1);o.uv=t[i].uv;stream.Append(o);
 }
}
Texture2D<float4> atlas:register(t1);SamplerState texSampler:register(s1);
void cut(Cast i){clip(atlas.Sample(texSampler,i.uv).a-.5);}
struct Transparent {
 float4 pos:SV_Position;
 float4 color:COLOR0;
 float4 fog:COLOR2;
 float2 lightmap:TEXCOORD1;
 float3 localPos:TEXCOORD5;
 float4 unusedShadow:TEXCOORD4;
 float3 original:TEXCOORD3;
 centroid float2 uv:TEXCOORD0;
 float3 world:TEXCOORD2;
};
struct Glass { float4 pos:SV_Position;float2 uv:TEXCOORD0;float4 tint:COLOR0; };
[maxvertexcount(3)]
void glassCaster(triangle Transparent t[3],inout TriangleStream<Glass> stream){
 float3 q[3];
 [unroll] for(int i=0;i<3;i++)q[i]=project(t[i].world,direction.xyz)+float3(phase.xy,0);
 if(outsideMap(q[0],q[1],q[2]))return;
 [unroll] for(int j=0;j<3;j++){
  Glass o;o.pos=float4(q[j],1);
  o.uv=t[j].uv;
  // Transparent VS fades alpha with distance. TEXCOORD3.y keeps the original.
  o.tint=float4(t[j].color.rgb,t[j].original.y);
  stream.Append(o);
 }
}
float4 glassColor(Glass i):SV_Target{
 float4 c=atlas.Sample(texSampler,i.uv)*i.tint;
 clip(c.a-.1);
 return c;
}
Texture2D<float> depthMap:register(t9);
Texture2D<float> glassMap:register(t10);
Texture2D<float4> tintMap:register(t11);
// mode 0 combines both layers for the multisample fallback. The
// single-sample resolve filters current solids (1) and prior glass (2)
// at independent light-space coordinates.
float3 tap(int2 p,float d,float2 groundRange,int mode){
 // A solid blocker anywhere along the light ray wins over tinted glass.
 float visible=1;
 if(mode!=2){
  float clearance=(d-depthMap.Load(int3(p,0)))*384;
  visible=1-smoothstep(groundRange.x,groundRange.y,clearance);
  if(mode==1||visible<=0)return visible;
 }
 if(glassMap.Load(int3(p,0))>=d-.014/384)return visible;
 float3 c=tintMap.Load(int3(p,0)).rgb;
 float3 hue=c/max(.001,max(c.r,max(c.g,c.b)));
 return lerp(float3(1,1,1),hue,.85)*(.70*visible);
}
float3 transmission(float3 q,float3 n,float3 L,int mode,bool cutout){
 // Compare the receiver plane at each texel center instead of pushing
 // the whole caster away from its contact edge with slope-scaled bias.
 float3 right=normalize(cross(abs(L.z)<.95?float3(0,0,1):float3(1,0,0),L));
 float facing=dot(n,L);
 // Measure separation perpendicular to the ground. A fixed light-ray
 // bias loses most of its effective height when the sun is low.
 float flat=cutout?0:smoothstep(.96,.999,n.y);
 float2 groundRange=lerp(float2(.013,.015),float2(.029,.047)/max(facing,.035),flat);
 float2 gradient=float2(dot(n,right),-dot(n,cross(L,right)))*(96.0/MAP_SIZE)/facing;
 gradient=clamp(gradient,-.25,.25);
 float2 center=(q.xy*float2(.5,-.5)+.5)*MAP_SIZE-.5;
 int2 cell=int2(floor(center+.5));
 float2 f=center-cell;
 // Separable quadratic B-spline. Weight taps after testing both depths.
 float2 lo=.5*(.5-f)*(.5-f),hi=.5*(.5+f)*(.5+f),mid=1-lo-hi;
 float3 wx=float3(lo.x,mid.x,hi.x),wy=float3(lo.y,mid.y,hi.y);
 float3 total=0;
 [unroll] for(int y=0;y<3;y++) [unroll] for(int x=0;x<3;x++){
  int2 delta=int2(x-1,y-1);
  float d=q.z+dot(gradient,delta-f)/384;
  total+=wx[x]*wy[y]*tap(cell+delta,d,groundRange,mode);
 }
 return total;
}
float4 receive(Terrain i):SV_Target{
 // Never interpret a missing transform as a stationary camera.
 if(cameraDelta.w<.5)discard;
 float3 L=previousDirection.xyz;
 float3 q=project(i.world-sectionDrift()+cameraDelta.xyz,L);
 q.xy+=phase.zw;
 float3 n=cross(ddx(i.world),ddy(i.world));
 n*=rsqrt(max(dot(n,n),1e-12));
 // Orient the geometric normal toward the camera. Walls parallel to the
 // solar rays and the undersides of opaque blocks receive no direct sun.
 if(dot(n,i.world)>0)n=-n;
 float cosine=dot(n,L);
 #ifdef CUTOUT
 cosine=abs(cosine);
 #endif
 float weight=(1-smoothstep(.78,.99,max(abs(q.x),abs(q.y))))*(1-saturate(i.fog.a));
 weight*=smoothstep(.02,.22,L.y)*smoothstep(.12,.90,i.lightmap.y);
 weight*=smoothstep(.035,.30,cosine);
 if(weight<.001 || q.z<=0 || q.z>=1)discard;
 #ifdef CUTOUT
 clip(atlas.Sample(texSampler,i.uv).a-.5);
 #endif
 float3 lit=transmission(q,n,L,0,
 #ifdef CUTOUT
 true
 #else
 false
 #endif
 );
 return float4(lerp(float3(1,1,1),lit,.48*weight),1);
}
// Record the visible surface once. Keep XYZ at full precision. The last
// word holds three signed normal components, exposure and a cutout flag.
uint4 packSurface(Terrain i){
 float3 n=cross(ddx(i.world),ddy(i.world));
 n*=rsqrt(max(dot(n,n),1e-12));
 if(dot(n,i.world)>0)n=-n;
 float exposure=(1-saturate(i.fog.a))*smoothstep(.12,.90,i.lightmap.y);
 uint3 packed=uint3(round(clamp(n,-1,1)*127)+128);
 uint w=packed.x|(packed.y<<8)|(packed.z<<16)|(uint(round(exposure*127))<<24);
 #ifdef CUTOUT
 w|=0x80000000u;
 #endif
 return uint4(asuint(i.world-sectionDrift()),w);
}
uint4 recordSurface(Terrain i,out float sceneZ:SV_Target1):SV_Target0{
 sceneZ=i.pos.z;
 #ifdef CUTOUT
 clip(atlas.Sample(texSampler,i.uv).a-.5);
 #endif
 return packSurface(i);
}
Texture2D<float4> lightTexture:register(t0);
SamplerState lightSampler:register(s0);
// Standard terrain only. Keep the original vertex position and depth test.
// Reuse the visible pixel's atlas sample for cutout coverage.
float4 terrainMRT(Terrain i,out uint4 surface:SV_Target1,out float z:SV_Target2):SV_Target0{
 float4 texel=atlas.Sample(texSampler,i.uv);
 float3 light=lightTexture.Sample(lightSampler,i.lightmap).rgb;
 surface=packSurface(i);
 z=i.pos.z;
 float4 base;
 #ifdef CUTOUT
 clip(texel.a-.5);
 base=float4(texel.rgb*i.color.rgb,texel.a);
 #else
 base=float4(texel.rgb*i.color.rgb,i.color.a);
 if(i.flags.y>.5)base=float4(lerp(texel.rgb,base.rgb,texel.a)*i.color.a,1);
 #endif
 return float4(lerp(base.rgb*light,horizonColor.rgb,i.fog.a),base.a);
}
Texture2D<uint4> surfaces:register(t12);
Texture2D<float> receiverZ:register(t13);
float4 shadeSurface(float4 pos:SV_Position,out float sceneZ:SV_Depth):SV_Target{
 // Only apply the recorded terrain's shading if it still owns the pixel.
 // The original scene depth attachment is bound with read-only EQUAL.
 sceneZ=receiverZ.Load(int3(int2(pos.xy),0));
 uint4 s=surfaces.Load(int3(int2(pos.xy),0));
 uint exposure=(s.w>>24)&127;
 if(exposure==0)discard;
 bool cutout=(s.w>>31)!=0;
 float3 world=asfloat(s.xyz);
 float3 n=float3(s.w&255,(s.w>>8)&255,(s.w>>16)&255)-128;
 n*=rsqrt(max(dot(n,n),1e-12));
 float3 L=direction.xyz;
 float cosine=dot(n,L);
 float3 q=project(world,L);q.xy+=phase.xy;
 float weight=(exposure/127.0)*(1-smoothstep(.78,.99,max(abs(q.x),abs(q.y))));
 weight*=smoothstep(.02,.22,L.y)*smoothstep(.035,.30,cutout?abs(cosine):cosine);
 if(weight<.001||q.z<=0||q.z>=1)discard;
 float3 lit=transmission(q,n,L,1,cutout);
 // Transparent terrain is submitted after the opaque scene capture.
 // Reproject just that layer. Solids never use stale depth.
 if(cameraDelta.w>.5 && lit.x>.001){
  float3 last=previousDirection.xyz;
  float3 g=project(world+cameraDelta.xyz,last);g.xy+=phase.zw;
  if(all(abs(g.xy)<.995)&&g.z>0&&g.z<1&&abs(dot(n,last))>.035)
   lit*=transmission(g,n,last,2,cutout);
 }
 return float4(lerp(float3(1,1,1),lit,.48*weight),1);
}
)";




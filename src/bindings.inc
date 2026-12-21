// The game passes stripped DXBC to D3D11. Its enclosing bgfx v5 record
// still contains sampler names and registers, keyed by that DXBC checksum.
static constexpr const char* bufferNames[]={
 "s_ScreenBuffer","s_SceneDepthBuffer","s_SkyCube"
};
static int bufferIndex(std::string_view name){
 if(name.substr(0,2)=="s_")name.remove_prefix(2);
 if(name.size()>=7&&name.substr(name.size()-7)=="Texture")name.remove_suffix(7);
 for(int i=0;i<3;i++)if(name==bufferNames[i]+2)return i;
 return -1;
}
static std::vector<Record> materialShaders;
static bool hasPlanes(const Info& a){return a.nearFar>=0||a.planes[0]>=0||a.planes[1]>=0;}
static bool namedPixel(const Info& a){
 for(int slot:a.slots)if(slot>=0)return true;
 return false;
}
static UINT readMaterialUint(const BYTE* p){
 UINT value;memcpy(&value,p,4);return value;
}
static bool parseBinding(const BYTE* data,size_t size,Record& result,const BYTE** bytecode=nullptr){
 if(size<10||(data[0]!='F'&&data[0]!='V')||memcmp(data+1,"SH\x05",3))return false;
 const bool pixel=data[0]=='F';
 UINT count=data[8]+256u*data[9];
 if(!count||count>512)return false;
 size_t pos=10;
 Info a{};
 bool otherConstants=false;
 int owners[16]{}; // 0 unoccupied, -1 unrelated, otherwise logical index + 1
 for(UINT n=0;n<count;n++){
  if(pos>=size)return false;
  UINT len=data[pos++];
  if(!len||size-pos<len+6)return false;
  std::string_view name(reinterpret_cast<const char*>(data+pos),len);pos+=len;
  const BYTE* u=data+pos;pos+=6;
  int slot=u[2]+256*u[3],length=u[4]+256*u[5];
  if(name=="NearFar"||name=="NearPlane"||name=="FarPlane"){
   if((u[0]&15)!=2||length!=1||slot%16||slot>65520)return false;
   int& offset=name=="NearFar"?a.nearFar:a.planes[name=="NearPlane"?0:1];
   if(offset>=0&&offset!=slot)return false;
   offset=slot;
  }
  if(pixel&&name=="GameTimeOfDay"&&(u[0]&15)==2&&length==1&&slot%16==0)a.timeOffset=slot;
  if(!(u[0]&32)&&name!="CB_SkyFace")otherConstants=true;
  if(name=="CB_SkyFace"){
   if((u[0]&15)!=2||length!=1||slot%16||slot>65520)return false;
   a.skyControl[0]=slot;
  }
  if(name=="ShadowTransparentPass")a.glass=slot;
  if(!pixel&&name=="SkyCubeResolution"){
   if((u[0]&15)!=2||slot%16||length!=1||slot>65520)return false;
   if(a.skyOffset>=0&&a.skyOffset!=slot)return false;
   a.skyOffset=slot;
  }
  if(!pixel||!(u[0]&32))continue;
  int index=bufferIndex(name);
  int owner=index<0?-1:index+1;
  if(slot>=16||length<1||length>16-slot)return false;
  for(int i=slot;i<slot+length;i++){
   if(owners[i]&&owners[i]!=owner)return false;
   owners[i]=owner;
  }
  if(owner<0)continue;
  int& found=a.slots[owner-1];
  if(length!=1||(found>=0&&found!=slot))return false;
  found=slot;
 }
 if(pixel){
  if(a.skyControl[0]>=0){a.history=14;a.skyOnly=!otherConstants&&a.skyControl[0]==0;}
  if(a.history!=14&&!namedPixel(a)&&!hasPlanes(a))return false;
  a.mask=(a.slots[0]>=0?1:0)|(a.slots[1]>=0?2:0);
 }else{
  if(a.skyControl[0]>=0)a.history=15;
  else a.skyOffset=-1;
  if(a.skyOffset<0&&!hasPlanes(a)&&a.history!=15)return false;
 }
 if(size-pos<36)return false;
 UINT bytes=readMaterialUint(data+pos);pos+=4;
 const BYTE* code=data+pos;
 if(bytes<32||bytes>size-pos||memcmp(code,"DXBC",4)||readMaterialUint(code+24)!=bytes)return false;
 UINT chunks=readMaterialUint(code+28);
 if(chunks>64||chunks>(bytes-32)/4)return false;
 for(UINT j=0;j<chunks;j++){
  UINT offset=readMaterialUint(code+32+4*j);
  if(offset>bytes-12)return false;
  auto chunk=code+offset;
  if(memcmp(chunk,"SHEX",4)&&memcmp(chunk,"SHDR",4)&&memcmp(chunk,"DXIL",4))continue;
  if((readMaterialUint(chunk+8)>>16)!=(pixel?0u:1u))return false;
  memcpy(result.id,code+4,16);result.info=a;if(bytecode)*bytecode=code;return true;
 }
 return false;
}
static bool loadBindings(const wchar_t* path,bool append=false){
 FILE* f=nullptr;
 if(_wfopen_s(&f,path,L"rb"))return false;
 fseek(f,0,SEEK_END);long length=ftell(f);rewind(f);
 if(length<36||length>64*1024*1024){fclose(f);return false;}
 std::vector<BYTE> data(length);
 size_t bytes=fread(data.data(),1,data.size(),f);fclose(f);
 if(bytes!=data.size())return false;
 std::vector<Record> parsed=append?materialShaders:std::vector<Record>{};
 for(size_t i=0;i+10<=bytes;i++){
  if(data[i]!='F'&&data[i]!='V')continue;
  Record rec{};
  if(!parseBinding(data.data()+i,bytes-i,rec))continue;
  auto same=[&](const Record& other){return !memcmp(rec.id,other.id,16);};
  auto it=std::find_if(parsed.begin(),parsed.end(),same);
  if(it!=parsed.end()){
   if(it->info.nearFar!=rec.info.nearFar||memcmp(it->info.planes,rec.info.planes,sizeof rec.info.planes)||memcmp(it->info.slots,rec.info.slots,sizeof rec.info.slots)||it->info.skyOffset!=rec.info.skyOffset||memcmp(it->info.skyControl,rec.info.skyControl,sizeof rec.info.skyControl))return false;
   continue;
  }
  if(parsed.size()>=1024)return false;
  parsed.push_back(rec);
 }
 if(parsed.empty())return false;
 for(const auto& rec:parsed)if(namedPixel(rec.info)){
  char msg[180];auto slots=rec.info.slots;
  sprintf_s(msg,"Material bindings %02x%02x%02x%02x ScreenBuffer=%d SceneDepthBuffer=%d SkyCube=%d",
   rec.id[0],rec.id[1],rec.id[2],rec.id[3],slots[0],slots[1],slots[2]);logmsg(msg);
 }
 materialShaders.swap(parsed);return true;
}
static void loadInstalledBindings(){
 wchar_t exe[32768];
 DWORD length=GetModuleFileNameW(nullptr,exe,32768);
 if(!length||length>=32768)return;
 auto slash=wcsrchr(exe,L'\\');if(!slash)return;
 std::wstring path(exe,slash+1);
 path+=L"data\\renderer\\materials\\RenderChunk.material.bin";
 if(!loadBindings(path.c_str()))logmsg("Using packaged RenderChunk bindings");
 path.assign(exe,slash+1);path+=L"data\\renderer\\materials\\Sky.material.bin";
 if(!loadBindings(path.c_str(),true))logmsg("Sky bindings unavailable");
}

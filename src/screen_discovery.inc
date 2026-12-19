namespace fs=std::filesystem;
using ScreenKey=std::array<BYTE,16>;
using ScreenIndex=std::map<ScreenKey,Info>;
static ScreenIndex screenIndex;
static std::mutex screenMutex;
static bool scanningScreens=true;
struct PendingScreen{ScreenKey key;Ref<ID3D11DeviceChild> pixel;};
static std::vector<PendingScreen> pendingScreens;

static void tagScreen(ID3D11DeviceChild* pixel,const ScreenKey& key,const Info& a){
 if(!namedPixel(a)&&a.skyControl[0]<0&&a.skyOffset<0&&!hasPlanes(a))return;
 bindContext(pixel);
 if(FAILED(pixel->SetPrivateData(tag,sizeof a,&a)))return;
 ++hits;
 char line[128];
 sprintf_s(line,"Auto ScreenBuffer=%d SceneDepthBuffer=%d SkyCube=%d shader=%02x%02x%02x%02x",a.slots[0],a.slots[1],a.slots[2],key[0],key[1],key[2],key[3]);
 logmsg(line);
}

// Reflection works for shaders that retain resource names, including memory-only packs.
static bool reflectedBuffers(const void* code,SIZE_T bytes,Info& a){
 std::string_view raw(static_cast<const char*>(code),bytes);
 if(raw.find("RDEF")==raw.npos)return false;
 Ref<ID3D11ShaderReflection> reflection;
 if(FAILED(D3DReflect(code,bytes,IID_PPV_ARGS(&reflection))))return false;
 D3D11_SHADER_DESC desc{};
 if(FAILED(reflection->GetDesc(&desc))||D3D11_SHVER_GET_TYPE(desc.Version)!=D3D11_SHVER_PIXEL_SHADER)return false;
 bool used[16]{};
 for(UINT i=0;i<desc.BoundResources;i++){
  D3D11_SHADER_INPUT_BIND_DESC b{};
  if(FAILED(reflection->GetResourceBindingDesc(i,&b))||!b.Name)continue;
  int j=bufferIndex(b.Name);
  if(j<0||b.Type!=D3D_SIT_TEXTURE)continue;
  auto dim=j==2?D3D_SRV_DIMENSION_TEXTURECUBE:D3D_SRV_DIMENSION_TEXTURE2D;
  if(b.Dimension!=dim||b.BindCount!=1||b.BindPoint>=16||used[b.BindPoint]||a.slots[j]>=0)return false;
  a.slots[j]=int(b.BindPoint);used[b.BindPoint]=true;
 }
 a.mask=(a.slots[0]>=0?1:0)|(a.slots[1]>=0?2:0);
 return namedPixel(a);
}
static void discoverShader(const void* code,SIZE_T bytes,ID3D11DeviceChild* shader){
 ScreenKey key;memcpy(key.data(),static_cast<const BYTE*>(code)+4,16);
 Info a{};
 if(!reflectedBuffers(code,bytes,a)){
  std::lock_guard guard(screenMutex);
  if(scanningScreens){
   pendingScreens.push_back({key,shader});
   return;
  }
  auto it=screenIndex.find(key);
  if(it==screenIndex.end())return;
  a=it->second;
 }
 tagScreen(shader,key,a);
}

// Stripped DXBC has no resource names. Read the enclosing bgfx pixel records
// and join them to live shaders by the checksum of the actual bytecode.
static void indexScreenFile(const fs::path& path,ScreenIndex& index,std::vector<BYTE>& data){
 FILE* f=nullptr;
 if(_wfopen_s(&f,path.c_str(),L"rb"))return;
 fseek(f,0,SEEK_END);long len=ftell(f);rewind(f);
 if(len<36||len>64*1024*1024){fclose(f);return;}
 data.resize(len);
 auto n=fread(data.data(),1,len,f);fclose(f);
 if(n!=data.size())return;
 std::string_view raw(reinterpret_cast<const char*>(data.data()),n);
 if(raw.find("ScreenBuffer")==raw.npos&&raw.find("SceneDepthBuffer")==raw.npos&&
    raw.find("NearFar")==raw.npos&&raw.find("SkyCube")==raw.npos&&raw.find("CB_SkyFace")==raw.npos)return;
 for(auto marker:{"FSH\x05","VSH\x05"})
 for(size_t i=raw.find(marker);i!=raw.npos;i=raw.find(marker,i+4)){
  Record rec{};const BYTE* code=nullptr;
  if(!parseBinding(data.data()+i,n-i,rec,&code))continue;
  auto add=[&](const BYTE* dxbc){
   ScreenKey key;memcpy(key.data(),dxbc+4,16);
   auto [it,added]=index.emplace(key,rec.info);
   if(!added&&(it->second.nearFar!=rec.info.nearFar||it->second.skyOffset!=rec.info.skyOffset||memcmp(it->second.planes,rec.info.planes,sizeof rec.info.planes)||memcmp(it->second.slots,rec.info.slots,sizeof rec.info.slots)||it->second.skyControl[0]!=rec.info.skyControl[0]||it->second.timeOffset!=rec.info.timeOffset))it->second=Info{};
  };
  add(code);
  // Some loaders discard reflection or debug chunks before CreatePixelShader.
  // Precompute the resulting exact IDs, never guess a binding from its slot.
  UINT len=readMaterialUint(code+24);
  std::string_view blob(reinterpret_cast<const char*>(code),len);
  if(blob.find("RDEF")==blob.npos&&blob.find("SDBG")==blob.npos&&blob.find("SPDB")==blob.npos)continue;
  constexpr UINT refl=D3DCOMPILER_STRIP_REFLECTION_DATA,debug=D3DCOMPILER_STRIP_DEBUG_INFO;
  for(UINT flags:{refl,debug,refl|debug}){
   Ref<ID3DBlob> stripped;
   if(SUCCEEDED(D3DStripShader(code,len,flags,&stripped))&&stripped->GetBufferSize()>=32)
    add(static_cast<const BYTE*>(stripped->GetBufferPointer()));
  }
 }
}
template<class F>static void screenEach(const fs::path& dir,F visit){
 std::error_code ec;
 for(fs::directory_iterator it(dir,ec),end;!ec&&it!=end;it.increment(ec))visit(*it);
}
static void scanScreenMaterials(){
 ScreenIndex index;std::vector<BYTE> data;
 auto folder=[&](const fs::path& dir){
  screenEach(dir,[&](const fs::directory_entry& file){
   auto name=file.path().filename().wstring();
   if(name.size()>=13&&!_wcsicmp(name.c_str()+name.size()-13,L".material.bin"))
    indexScreenFile(file.path(),index,data);
  });
 };
 auto packs=[&](const fs::path& dir){
  screenEach(dir,[&](const fs::directory_entry& pack){
   folder(pack.path()/L"renderer/materials");
   screenEach(pack.path()/L"subpacks",[&](const fs::directory_entry& sub){
    folder(sub.path()/L"renderer/materials");
   });
  });
 };
 auto storage=[&](const fs::path& root){
  folder(root/L"renderer/materials");
  packs(root/L"resource_packs");packs(root/L"development_resource_packs");
  screenEach(root/L"minecraftWorlds",[&](const fs::directory_entry& world){
   packs(world.path()/L"resource_packs");
  });
 };
 wchar_t buf[32768];
 auto n=GetModuleFileNameW(nullptr,buf,32768);
 if(n&&n<32768){
  auto game=fs::path(buf).parent_path();
  folder(game/L"data/renderer/materials");packs(game/L"data/resource_packs");
  folder(game/L"mods/CustomBuffers11/materials");
 }
 n=GetEnvironmentVariableW(L"APPDATA",buf,32768);
 if(n&&n<32768){
  auto root=fs::path(buf)/L"Minecraft Bedrock";
  folder(root/L"mods/CustomBuffers11/materials");
  packs(root/L"resource_packs");
  storage(root/L"games/com.mojang");
  screenEach(root/L"Users",[&](const fs::directory_entry& user){storage(user.path()/L"games/com.mojang");});
 }
 n=GetEnvironmentVariableW(L"LOCALAPPDATA",buf,32768);
 if(n&&n<32768)storage(fs::path(buf)/L"Packages/Microsoft.MinecraftUWP_8wekyb3d8bbwe/LocalState/games/com.mojang");
 {
  std::lock_guard guard(screenMutex);
  screenIndex.swap(index);
 }
}
// Finish on the render thread for single-threaded D3D11 devices.
static void finishScreenScan(){
 std::vector<PendingScreen> pending;
 {
  std::lock_guard guard(screenMutex);
  pending.swap(pendingScreens);scanningScreens=false;
 }
 for(auto& item:pending){
  auto it=screenIndex.find(item.key);
  if(it!=screenIndex.end())tagScreen(item.pixel.Get(),item.key,it->second);
 }
 size_t counts[3]{};
 for(const auto& pair:screenIndex)for(int j=0;j<3;j++)counts[j]+=pair.second.slots[j]>=0;
 char line[160];sprintf_s(line,"Buffer discovery complete: ScreenBuffer=%zu SceneDepthBuffer=%zu SkyCube=%zu candidate shaders",counts[0],counts[1],counts[2]);logmsg(line);
}

#include <cstdarg>
#include <cmath>
// Diagnostics are isolated from game resources. Never wait for GPU readback.
struct Diagnostics {
 struct Counts {
  UINT combined=0,solid=0,glass=0,miss=0,badPair=0,noTarget=0,water=0,reuse=0,failed=0;
  UINT targetChanges=0,layoutChanges=0,restoration=0,firstBatch=0,inst=0,visible=0;
  R* rt=nullptr;Z* ds=nullptr;int offset=-1;
  UINT width=0,height=0,firstVS=0,firstPS=0,vsLen=0,psLen=0;
 } f;
 UINT frame=1,lastSolid=0,lastTick=0,sampleFrame=0,atlasFrame=0;
 bool started=false,pending=false;
 Ref<B> packet,staging;
 char batch[32768]{};size_t used=0;
 wchar_t path[MAX_PATH]{};
 void flush(){
  if(!used)return;
  if(!path[0]){
   DWORD n=GetTempPathW(MAX_PATH,path);
   if(!n||n>=MAX_PATH-48){path[0]=0;used=0;return;}
#ifdef TEST
   wcscat_s(path,L"CustomBuffers11-test-frames.log");
#else
   wcscat_s(path,L"CustomBuffers11-frames.log");
#endif
  }
  HANDLE h=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(h!=INVALID_HANDLE_VALUE){
   LARGE_INTEGER size{};
   if(GetFileSizeEx(h,&size)&&size.QuadPart+used>4194304){
    CloseHandle(h);
    wchar_t prev[MAX_PATH];wcscpy_s(prev,path);wcscat_s(prev,L".previous");
    h=MoveFileExW(path,prev,MOVEFILE_REPLACE_EXISTING)?
      CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr):INVALID_HANDLE_VALUE;
   }
   if(h!=INVALID_HANDLE_VALUE){
    SetFilePointer(h,0,nullptr,FILE_END);DWORD written;
    WriteFile(h,batch,DWORD(used),&written,nullptr);CloseHandle(h);
   }
  }
  used=0;
 }
 void line(const char* fmt,...){
  if(used+1024>sizeof batch)flush();
  SYSTEMTIME t;GetLocalTime(&t);
  char msg[800];va_list args;va_start(args,fmt);_vsnprintf_s(msg,sizeof msg,_TRUNCATE,fmt,args);va_end(args);
  int n=sprintf_s(batch+used,sizeof(batch)-used,"%02u:%02u:%02u.%03u pid=%lu %s\r\n",
    t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentProcessId(),msg);
  if(n>0)used+=n;
 }
 void sample(D*d,ID3D11DeviceContext1*c,Stage&v,Stage&p,int vo,int po){
  if(pending||sampleFrame==frame||vo<48||po<0)return;
  D3D11_BUFFER_DESC desc{144,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  if(!packet&&FAILED(d->CreateBuffer(&desc,nullptr,&packet))){line("probe allocation failed");return;}
  desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  if(!staging&&FAILED(d->CreateBuffer(&desc,nullptr,&staging))){line("staging allocation failed");return;}
  auto part=[&](UINT at,B*src,UINT from,UINT bytes){
   D3D11_BOX box{from,0,0,from+bytes,1,1};
   c->CopySubresourceRegion1(packet.Get(),0,at,0,0,src,0,&box,0);
  };
  part(0,v.old.Get(),16*v.start+vo-48,64);
  part(64,v.visible.Get(),vo-48,64);
  part(128,p.visible.Get(),po,16);
  c->CopyResource(staging.Get(),packet.Get());pending=true;sampleFrame=frame;
 }
 void poll(ID3D11DeviceContext1*c){
  if(!pending)return;
  D3D11_MAPPED_SUBRESOURCE m{};
  HRESULT hr=c->Map(staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
  if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return;
  pending=false;
  if(FAILED(hr)){line("gpu frame=%u mapError=%08lx",sampleFrame,hr);return;}
  float x[36];memcpy(x,m.pData,sizeof x);c->Unmap(staging.Get(),0);
  bool bad=memcmp(x,x+16,12)!=0||x[28]!=0||x[32]!=0;
  for(int i:{0,1,2,8,16,17,18,20,21,22,24})bad|=!std::isfinite(x[i]);
  line("gpu frame=%u camera=%.8g,%.8g,%.8g previous=%.8g,%.8g,%.8g sun=%.7g usedSun=%.7g inputVS=%.8g visibleVS=%.8g visiblePS=%.8g bad=%d",
    sampleFrame,x[0],x[1],x[2],x[20],x[21],x[22],x[8],x[24],x[12],x[28],x[32],int(bad));
 }
 void end(bool shadows,bool swap,bool history,bool captured,UINT idle,int write){
  if(!started&&!f.visible&&!f.noTarget)return;
  UINT tick=GetTickCount();
  if(!started){line("start CB11 0.2.50 shadows=%d",int(shadows));started=true;}
  bool drop=lastSolid>=8&&f.solid<lastSolid/2;
  const char* action=!shadows?"off":swap?"swap":idle==2?"clear":"hold";
  if(frame<=3||frame%30==0||drop||f.restoration||f.failed)line("frame=%u ms=%u visible=%u solid=%u combined=%u glass=%u inst=%u firstBatch=%u skipped=%u pairMismatch=%u noTarget=%u targetsChanged=%u viewport=%ux%u layoutChanges=%u vsRange=%u+%u psRange=%u+%u restoreError=%u water=%u reused=%u captureFail=%u history=%d captured=%d write=%d action=%s drop=%d",
   frame,lastTick?tick-lastTick:0,f.visible,f.solid,f.combined,f.glass,f.inst,f.firstBatch,f.miss,f.badPair,f.noTarget,f.targetChanges,f.width,f.height,f.layoutChanges,f.firstVS,f.vsLen,f.firstPS,f.psLen,f.restoration,f.water,f.reuse,f.failed,int(history),int(captured),write,action,int(drop));
  if(frame==1||frame%120==0||drop||f.restoration)flush();
  lastSolid=f.solid;lastTick=tick;f={};++frame;
 }
};

// Pinned native UI adapters. These render hints only; no action dispatcher,
// cursor creation, item destruction, inventory edit or placement is called.
struct TransportText {const char* bytes;uint64_t length;uint64_t hash;};
TransportText transportText(const char* s) {
 if(!s)s="";
 return {s,std::strlen(s),nativeTextHash(s)};
}
template<class Fn> Fn transportUi(uintptr_t rva){return reinterpret_cast<Fn>(base+rva);}
struct TransportUiFrame {
 alignas(16) Byte data[0x30]{};
 TransportUiFrame(const char* id,bool horizontal,float gap) {
  const auto name=transportText(id);
  transportUi<void*(__fastcall*)(void*,const TransportText*,float)>(horizontal?0xa43530:0xa42d00)(data,&name,gap);
 }
 ~TransportUiFrame(){transportUi<void(__fastcall*)(void*)>(0xa46640)(data);}
};
struct TransportHint {alignas(16) Byte data[0x78]{};};
TransportHint transportHint(const char* caption,bool enabled) {
 TransportHint hint{};
 write<uint16_t>(hint.data,4,0x201);hint.data[6]=1;
 // Native disabled-state flag dims both the binding glyph and its caption.
 hint.data[0x28]=enabled?0:1;
 write<float>(hint.data,0x3c,1.0f);
 write<float>(hint.data,0x44,500.0f);
 write<float>(hint.data,0x54,24.0f);
 write(hint.data,0x58,transportText(caption));
 write<uint32_t>(hint.data,0x70,0xffffffffu);
 write<float>(hint.data,0x74,1.0f);
 return hint;
}
const char* transportCaption(const char* key) {
 return enshrouded::i18n::find(CarryOnTexts,key,language.load(std::memory_order_relaxed));
}
using TransportHints=void*(__fastcall*)(void*);
using TransportCursorHud=void(__fastcall*)(void*);
TransportHints originalTransportHints=nullptr;
using TransportFooterContent=void(__fastcall*)();
TransportFooterContent originalTransportFooterContent=nullptr;
thread_local bool transportFooterScope=false;
TransportCursorHud originalTransportCursorHud=nullptr;
using TransportPlacementPanel=void(__fastcall*)(void*,float*,float*);
using TransportHudItemLookup=const Byte*(__fastcall*)(uint32_t,void*);
using TransportPlacementHudAllowed=bool(__fastcall*)(const void*);
TransportPlacementPanel originalTransportPlacementPanel=nullptr;
TransportHudItemLookup originalTransportHudItemLookup=nullptr;
TransportPlacementHudAllowed originalTransportPlacementHudAllowed=nullptr;
// Set only around the native inventory-placement HUD, never around gameplay.
thread_local const Byte* transportPlacementHudItem=nullptr;
const Byte* __fastcall transportHudItemLookup(uint32_t id,void* registry) {
 // Another mod (including Lantern) may wrap this shared lookup. Its return
 // address then replaces the native caller's address. Scope by renderer and
 // item identity instead, without affecting lookups outside the placement HUD.
 if(transportPlacementHudItem&&id==hash(Item))return transportPlacementHudItem;
 return originalTransportHudItemLookup(id,registry);
}
bool __fastcall transportPlacementHudAllowed(const void* context) {
 // Native context copies keep the registry-owned ItemInfo at +0.
 if(context&&transportPlacementHudItem&&read<const Byte*>(context,0)==transportPlacementHudItem)return true;
 return originalTransportPlacementHudAllowed(context);
}
void __fastcall transportPlacementPanel(void* input,float* bounds,float* adjustmentBounds);
bool transportHudReady() {
 return transportModeActive()&&transportEligible.load(std::memory_order_relaxed);
}
using TransportZoneVisualState=const Byte*(__fastcall*)(void*);
TransportZoneVisualState originalTransportZoneVisualState=nullptr;
bool transportZoneBordersReady() {
 const auto updated=transportUpdated.load(std::memory_order_acquire),now=GetTickCount64();
 // Equipped pincer in gameplay; Tab controls actions, not zone visibility.
 return transport_time::fresh(now,updated,transport_time::SelectionFresh)&&transportEligible.load(std::memory_order_relaxed);
}
const Byte* __fastcall transportZoneVisualState(void* client) {
 const auto native=originalTransportZoneVisualState(client);
 if(!native||!transportZoneBordersReady())return native;
 // 0x3af230 is the pinned client's render-state getter. Its only native
 // caller (0x866737) reads byte 0 and the three vectors at +0x10..+0x3f.
 // Byte 0 enables the existing zone-border render flag (build 27063612).
 // Return a per-render-thread snapshot: never change the shared game state,
 // building permissions, cursor mode, zone geometry or native preview data.
 alignas(16) thread_local Byte visual[0x40];
 std::memcpy(visual,native,sizeof(visual));
 visual[0]=1;
 return visual;
}
void* __fastcall transportHints(void* result) {
 static std::atomic<bool> reached{false};
 if(!reached.exchange(true))log("CarryOn: native footer callback reached");
 struct Scope {
  bool previous;
  Scope():previous(transportFooterScope){transportFooterScope=transportHudReady();}
  ~Scope(){transportFooterScope=previous;}
 } scope;
 // Retain native anchors, safe-area spacing, visibility and optional size result.
 // Replace only the command content inside that hierarchy.
 return originalTransportHints(result);
}
template<class Draw> void transportFooterContent(Draw draw) {
 if(!transportFooterScope||!transportHudReady()){originalTransportFooterContent();return;}
 draw();
}
void __fastcall transportFooterCommands() {
 transportFooterContent([] {
  static std::atomic<bool> drawn{false};
  if(!drawn.exchange(true))log("CarryOn: transport commands drawn inside native footer");
  TransportUiFrame row("CarryOn.transport.commands",true,48.0f);
  const bool canGrab=!transportHolding.load()&&transportZoneKnown.load()&&transportInsideZone.load()&&transportHasTarget.load();
  const Byte actions[]={10,14,130};
  const char* keys[]={"transport.grab","transport.place","transport.finish"};
  const bool enabled[]={canGrab,transportHolding.load()&&transportPlaceReady.load(),true};
  for(size_t i=0;i<3;++i) {
   auto hint=transportHint(transportCaption(keys[i]),enabled[i]);
   transportUi<void(__fastcall*)(Byte,void*)>(0xbdecf0)(actions[i],hint.data);
  }
 });
}
bool transportInspectorText(char* output,size_t capacity) {
 if(!output||!capacity)return false;
 output[0]=0;
 if(!transportInspectObjects.load(std::memory_order_relaxed)||!transportHudReady())return false;
 TransportInspectedObject object;
 {std::lock_guard<std::mutex> lock(transportMutex);object=transportInspectedObject;}
 if(!object.id)return false;
 char model[33]{};
 if(object.model!=Guid{})for(size_t i=0;i<16;++i)sprintf_s(model+i*2,3,"%02x",unsigned(object.model[i]));
 else strcpy_s(model,"-");
 return _snprintf_s(output,capacity,_TRUNCATE,"%s%s%s: %llu (0x%llX / %u)\n%s: %s",
  object.name.data(),object.name[0]?"\n":"",
  transportCaption("inspect.target"),static_cast<unsigned long long>(object.id),
  static_cast<unsigned long long>(object.id),unsigned(object.kind),transportCaption("inspect.model"),model)>0;
}
void transportInspectorHud() {
 char text[640]{};if(!transportInspectorText(text,sizeof(text)))return;
 const auto context=read<const Byte*>(reinterpret_cast<void*>(base),0x287c4c8);if(!context)return;
 const auto viewport=transportUi<const float*(__fastcall*)(const void*)>(0xa51cf0)(context);
 if(!viewport||viewport[0]<=0||viewport[1]<=0)return;
 const float point[2]={viewport[0]*0.5f,viewport[1]*0.65f};
 alignas(16) Byte feedback[0xe0]{};
 write(feedback,0x48,transportText(text));
 TransportUiFrame overlay("CarryOn.transport.inspector",false,0);
 transportUi<Byte(__fastcall*)(void*,const float*)>(0xb43f70)(feedback,point);
}
void __fastcall transportCursorHud(void* arg) {
 static std::atomic<bool> reached{false};
 if(!reached.exchange(true))log("CarryOn: native cursor HUD callback reached");
 originalTransportCursorHud(arg);
 transportInspectorHud();
 if(!transportHudReady()||!transportZoneKnown.load()||transportInsideZone.load())return;
 const auto context=read<const Byte*>(reinterpret_cast<void*>(base),0x287c4c8);
 if(!context)return;
 const auto bundle=read<const Byte*>(context,0xc8);if(!bundle)return;
 // Same localisation tag and text renderer used by the hammer's zone refusal.
 const auto id=transportUi<uint32_t(__fastcall*)(const void*)>(0x433b50)(bundle+0x3af0);
 TransportText message{};
 transportUi<void*(__fastcall*)(void*,uint32_t)>(0xb04dd0)(&message,id);
 if(!message.length)return;
 const auto viewport=transportUi<const float*(__fastcall*)(const void*)>(0xa51cf0)(context);
 if(!viewport||viewport[0]<=0||viewport[1]<=0)return;
 const float point[2]={viewport[0]*0.5f,viewport[1]*0.5f};
 alignas(16) Byte feedback[0xe0]{};
 write(feedback,0x48,message);
 TransportUiFrame overlay("CarryOn.transport.zoneFeedback",false,0);
 transportUi<Byte(__fastcall*)(void*,const float*)>(0xb43f70)(feedback,point);
 const float invalidRect[4]={point[0]-10,point[1]-10,20,20};
 transportUi<void(__fastcall*)(const float*)>(0xb76590)(invalidRect);
}

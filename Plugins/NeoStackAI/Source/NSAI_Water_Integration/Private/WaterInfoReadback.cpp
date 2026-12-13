#ifndef WITH_NSAI_WATER_INTEGRATION
#define WITH_NSAI_WATER_INTEGRATION 0
#endif
#if WITH_NSAI_WATER_INTEGRATION
#include "WaterInfoReadback.h"
#include "WaterExtensionBinding.h"
#include "WaterZoneActor.h"
#include "Editor.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "TextureResource.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "DynamicRHI.h"
#include "Async/TaskGraphInterfaces.h"
#include "UObject/StrongObjectPtr.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
#include "WaterMutationValidation.h"
namespace NSAIWaterInfo
{
static bool FitsNativeStagingBudget(FIntPoint Extent,EPixelFormat Format)
{
 // D3D12 reads even a1x1 rectangle through a full-source staging allocation.
 // Avoid overflowing its uint32 size arithmetic before entering the RHI.
 constexpr uint64 Budget=64ull*1024*1024;
 if(Extent.X<=0||Extent.Y<=0)return false;
 const uint64 Row=(uint64(Extent.X)*(Format==PF_FloatRGBA?8ull:16ull)+255ull)&~255ull;
 return Row<=Budget&&uint64(Extent.Y)<=Budget/Row;
}
bool ReadPixels(UTextureRenderTarget2DArray* Texture,const TArray<FIntPoint>& Pixels,int32 Slice,FReadResult& Out)
{
 Out={};
 auto Fail=[&](const TCHAR* Why){Out.Error=Why;return false;};
 if(!IsInGameThread()||FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread)||FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread_Local))return Fail(TEXT("Readback requires a settled game-thread call outside named tasks"));
 if(!GIsRHIInitialized||GUsingNullRHI||!GDynamicRHI||FCString::Stricmp(GDynamicRHI->GetName(),TEXT("D3D12"))!=0)return Fail(TEXT("Water pixel diagnostics currently require initialized D3D12"));
 if(!IsValid(Texture)||Pixels.Num()<1||Pixels.Num()>8)return Fail(TEXT("A live texture and1..8 pixels are required"));
 TStrongObjectPtr<UTextureRenderTarget2DArray> Hold(Texture);
 const FIntPoint ExpectedExtent(Texture->SizeX,Texture->SizeY);const int32 ExpectedSlices=Texture->Slices;const EPixelFormat ExpectedFormat=Texture->GetFormat();
 if(ExpectedExtent.X<=0||ExpectedExtent.Y<=0||ExpectedSlices<=0||Slice<0||Slice>=ExpectedSlices)return Fail(TEXT("Invalid texture dimensions or slice"));
 if(ExpectedFormat!=PF_FloatRGBA&&ExpectedFormat!=PF_A32B32G32R32F)return Fail(TEXT("Only RGBA16f and RGBA32f are supported"));
 if(!FitsNativeStagingBudget(ExpectedExtent,ExpectedFormat))return Fail(TEXT("Native staging exceeds64MiB; reduce Water Info texture resolution"));
 for(const auto& Pixel:Pixels)if(Pixel.X<0||Pixel.Y<0||Pixel.X>=ExpectedExtent.X||Pixel.Y>=ExpectedExtent.Y)return Fail(TEXT("Pixel lies outside texture"));
 // The GT accessor permits passing/null-checking this pointer, not dereferencing it.
 auto* Resource=Texture->GameThread_GetRenderTargetResource();if(!Resource)return Fail(TEXT("Texture render resource is absent"));
 ENQUEUE_RENDER_COMMAND(NeoStackReadWaterPixels)([Resource,Pixels,Slice,ExpectedExtent,ExpectedSlices,ExpectedFormat,&Out](FRHICommandListImmediate& RHICmdList)
 {
  const FTextureRHIRef RHITexture=Resource->GetShaderResourceTexture();
  if(!RHITexture.IsValid()){Out.Error=TEXT("Texture RHI resource is not initialized");return;}
  const auto& Desc=RHITexture->GetDesc();
  if(Desc.Dimension!=ETextureDimension::Texture2DArray||Desc.NumSamples!=1||Desc.NumMips<1||Desc.Extent!=ExpectedExtent||Desc.ArraySize!=ExpectedSlices||Desc.Format!=ExpectedFormat){Out.Error=TEXT("Live texture descriptor differs from requested array allocation");return;}
  if(!FitsNativeStagingBudget(Desc.Extent,Desc.Format)){Out.Error=TEXT("Live texture staging exceeds64MiB; reduce resolution");return;}
  FReadSurfaceDataFlags Flags(RCM_MinMax);Flags.SetLinearToGamma(false);Flags.SetArrayIndex(Slice);Flags.SetMip(0);
  RHICmdList.Transition(FRHITransitionInfo(RHITexture,ERHIAccess::SRVMask,ERHIAccess::CopySrc));
  for(const auto& Pixel:Pixels)
  {
   TArray<FLinearColor> One;RHICmdList.ReadSurfaceData(RHITexture,FIntRect(Pixel,Pixel+FIntPoint(1,1)),One,Flags);
   if(One.Num()!=1){Out.Error=TEXT("Native readback returned an unexpected pixel count");break;}
   const auto& C=One[0];if(!FMath::IsFinite(C.R)||!FMath::IsFinite(C.G)||!FMath::IsFinite(C.B)||!FMath::IsFinite(C.A)){Out.Error=TEXT("Native readback contains non-finite values");break;}Out.Pixels.Add(C);
  }
  RHICmdList.Transition(FRHITransitionInfo(RHITexture,ERHIAccess::CopySrc,ERHIAccess::SRVMask));
 });
 // One outer synchronization; never invoke a helper that flushes inside RT.
 FlushRenderingCommands();
 if(Texture->GameThread_GetRenderTargetResource()!=Resource||Texture->SizeX!=ExpectedExtent.X||Texture->SizeY!=ExpectedExtent.Y||Texture->Slices!=ExpectedSlices||Texture->GetFormat()!=ExpectedFormat)Out.Error=TEXT("Texture changed during readback; retry after rendering settles");
 if(!Out.Error.IsEmpty()){Out.Pixels.Reset();return false;}
 if(Out.Pixels.Num()!=Pixels.Num())return Fail(TEXT("Render command did not complete the pixel batch"));
 return true;
}
void Bind(sol::state& Lua,FLuaSessionData& Session)
{
 Lua.set_function("water_info_sample",[&Session](const std::string& ZonePath,const sol::table& Params,sol::this_state S)->sol::object
 {
  sol::state_view L(S);auto Fail=[&](const FString& Why)->sol::object{Session.Log(TEXT("[FAIL] water_info_sample -> ")+Why);return sol::lua_nil;};
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 6
  return Fail(TEXT("Water capture-center validity requires UE5.6+; ordinary Water remains available"));
#else
  if(!IsInGameThread()||FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread)||FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread_Local))return Fail(TEXT("Readback requires settled game-thread execution outside named tasks"));
  FString Error;if(!NSAIWaterMutation::Keys(Params,{TEXT("world"),TEXT("samples")},Error))return Fail(Error);
  sol::object WorldOption=Params["world"],SampleOption=Params["samples"];
  if(!WorldOption.is<std::string>())return Fail(TEXT("Explicit world=editor|pie is required"));
  const std::string WorldName=WorldOption.as<std::string>();if(WorldName!="editor"&&WorldName!="pie")return Fail(TEXT("world must be editor or pie"));
  UWorld* World=GEditor?(WorldName=="pie"?GEditor->PlayWorld.Get():GEditor->GetEditorWorldContext().World()):nullptr;
  if(!World||(WorldName=="pie"&&World->WorldType!=EWorldType::PIE))return Fail(TEXT("Requested world is unavailable"));
  if(ZonePath.empty()||ZonePath[0]!='/')return Fail(TEXT("Exact loaded zone object path required"));
  auto* Zone=FindObject<AWaterZone>(nullptr,UTF8_TO_TCHAR(ZonePath.c_str()));
  if(!IsValid(Zone)||Zone->IsTemplate()||Zone->IsActorBeingDestroyed()||Zone->GetWorld()!=World||Zone->GetPathName()!=UTF8_TO_TCHAR(ZonePath.c_str()))return Fail(TEXT("Zone is not live in the selected world"));
  if(Zone->IsLocalOnlyTessellationEnabled())return Fail(TEXT("Sliding/local-only zones are unsupported"));
  auto* Texture=Zone->WaterInfoTextureArray.Get();if(!IsValid(Texture)||Texture->Slices!=1||Zone->WaterInfoTextureArrayNumSlices!=1)return Fail(TEXT("A single allocated Water Info slice is required"));
  // UE5.7 declares GetDynamicWaterInfoBounds but supplies no definition.
  // Compose the identical native bounds from its implemented center/extent APIs.
  auto CaptureBounds=[](const AWaterZone* Z,FBox& OutBounds)
  {
   FVector Center;if(!Z->GetDynamicWaterInfoCenter(0,Center))return false;
   const FVector HalfExtent=Z->GetDynamicWaterInfoExtent()/2.;
   OutBounds=FBox(Center-HalfExtent,Center+HalfExtent);return true;
  };
  FBox Bounds;if(!CaptureBounds(Zone,Bounds)||!Bounds.IsValid||Bounds.Min.ContainsNaN()||Bounds.Max.ContainsNaN()||Bounds.Max.X<=Bounds.Min.X||Bounds.Max.Y<=Bounds.Min.Y)return Fail(TEXT("Native Water capture center/bounds are unavailable"));
  const double SpanX=Bounds.Max.X-Bounds.Min.X,SpanY=Bounds.Max.Y-Bounds.Min.Y;
  if(!FMath::IsFinite(SpanX)||!FMath::IsFinite(SpanY))return Fail(TEXT("Capture XY spans must be finite"));
  const auto Heights=Zone->GetWaterHeightExtents();const double GroundMin=Zone->GetGroundZMin();
  const double WaterRange=double(Heights.Y)-double(Heights.X),GroundRange=double(Heights.Y)-GroundMin;
  if(!FMath::IsFinite(Heights.X)||!FMath::IsFinite(Heights.Y)||!FMath::IsFinite(GroundMin)||Heights.Y<Heights.X||Heights.Y<GroundMin||!FMath::IsFinite(WaterRange)||!FMath::IsFinite(GroundRange))return Fail(TEXT("Invalid native Water normalization bounds"));
  if(Texture->SizeX<=0||Texture->SizeY<=0||!SampleOption.is<sol::table>())return Fail(TEXT("A1..8 sample array and valid texture extent are required"));
  const auto Samples=SampleOption.as<sol::table>();const size_t Count=Samples.size();if(Count<1||Count>8)return Fail(TEXT("samples requires1..8 dense entries"));
  size_t Entries=0;for(const auto& Pair:Samples){if(!Pair.first.is<int>()||Pair.first.as<int>()<1||Pair.first.as<int>()>int32(Count))return Fail(TEXT("samples must be a dense array"));++Entries;}if(Entries!=Count)return Fail(TEXT("samples must be a dense array"));
  TArray<FVector2D> Requested;TArray<FIntPoint> Pixels;
  for(int32 I=1;I<=int32(Count);++I)
  {
   sol::object Entry=Samples[I];if(!Entry.is<sol::table>())return Fail(TEXT("Each sample requires x,y"));auto T=Entry.as<sol::table>();if(!NSAIWaterMutation::Keys(T,{TEXT("x"),TEXT("y")},Error))return Fail(Error);sol::object X=T["x"],Y=T["y"];if(!X.is<double>()||!Y.is<double>())return Fail(TEXT("Each sample requires numeric x,y"));const FVector2D P(X.as<double>(),Y.as<double>());
   if(!FMath::IsFinite(P.X)||!FMath::IsFinite(P.Y)||P.X<Bounds.Min.X||P.Y<Bounds.Min.Y||P.X>=Bounds.Max.X||P.Y>=Bounds.Max.Y)return Fail(TEXT("Sample must lie within capture XY bounds (maximum edge excluded)"));
   const FVector2D UV((P.X-Bounds.Min.X)/(Bounds.Max.X-Bounds.Min.X),(P.Y-Bounds.Min.Y)/(Bounds.Max.Y-Bounds.Min.Y));Pixels.Add(FIntPoint(FMath::FloorToInt(UV.X*Texture->SizeX),FMath::FloorToInt(UV.Y*Texture->SizeY)));Requested.Add(P);
  }
  TStrongObjectPtr<AWaterZone> ZoneHold(Zone);TStrongObjectPtr<UTextureRenderTarget2DArray> TextureHold(Texture);
  FReadResult Read;if(!ReadPixels(Texture,Pixels,0,Read))return Fail(Read.Error);
  UWorld* CurrentWorld=GEditor?(WorldName=="pie"?GEditor->PlayWorld.Get():GEditor->GetEditorWorldContext().World()):nullptr;
  if(CurrentWorld!=World||!IsValid(World)||(WorldName=="pie"&&World->WorldType!=EWorldType::PIE)||!IsValid(Zone)||Zone->IsActorBeingDestroyed()||Zone->GetWorld()!=World||Zone->GetPathName()!=UTF8_TO_TCHAR(ZonePath.c_str()))return Fail(TEXT("Selected world or zone changed during readback"));
  FBox CurrentBounds;const auto CurrentHeights=Zone->GetWaterHeightExtents();
  if(Zone->WaterInfoTextureArray.Get()!=Texture||Zone->IsLocalOnlyTessellationEnabled()||Zone->WaterInfoTextureArrayNumSlices!=1||!CaptureBounds(Zone,CurrentBounds)||CurrentBounds.Min!=Bounds.Min||CurrentBounds.Max!=Bounds.Max||CurrentHeights.X!=Heights.X||CurrentHeights.Y!=Heights.Y||Zone->GetGroundZMin()!=GroundMin)return Fail(TEXT("Zone capture/normalization metadata changed during readback; retry after rendering settles"));
  for(const auto& C:Read.Pixels)if(!FMath::IsFinite(double(C.A)*GroundRange+GroundMin)||!FMath::IsFinite(double(C.B)*WaterRange+double(Heights.X)))return Fail(TEXT("Decoded Water heights are non-finite"));
  auto XY=[&](double X,double Y){auto T=L.create_table();T["x"]=X;T["y"]=Y;return T;};
  auto R=L.create_table();R["world"]=WorldName;R["zone_path"]=ZonePath;R["texture_path"]=TCHAR_TO_UTF8(*Texture->GetPathName());R["width"]=Texture->SizeX;R["height"]=Texture->SizeY;R["slice_count"]=1;R["format"]=Texture->GetFormat()==PF_FloatRGBA?"RGBA16f":"RGBA32f";R["freshness"]="not established";R["sample_count"]=Pixels.Num();
  auto B=L.create_table();B["min"]=XY(Bounds.Min.X,Bounds.Min.Y);B["max"]=XY(Bounds.Max.X,Bounds.Max.Y);R["capture_bounds"]=B;R["water_height_min"]=Heights.X;R["water_height_max"]=Heights.Y;R["ground_height_min"]=GroundMin;
  auto Rows=L.create_table();for(int32 I=0;I<Pixels.Num();++I){auto Row=L.create_table();Row["requested"]=XY(Requested[I].X,Requested[I].Y);Row["pixel"]=XY(Pixels[I].X,Pixels[I].Y);Row["pixel_center"]=XY(Bounds.Min.X+(Pixels[I].X+.5)*(Bounds.Max.X-Bounds.Min.X)/Texture->SizeX,Bounds.Min.Y+(Pixels[I].Y+.5)*(Bounds.Max.Y-Bounds.Min.Y)/Texture->SizeY);const auto C=Read.Pixels[I];auto RGBA=L.create_table();RGBA["r"]=C.R;RGBA["g"]=C.G;RGBA["b"]=C.B;RGBA["a"]=C.A;Row["rgba"]=RGBA;Row["ground_height"]=double(C.A)*GroundRange+GroundMin;Row["water_height"]=double(C.B)*WaterRange+double(Heights.X);Rows[I+1]=Row;}R["samples"]=Rows;
  Session.Log(TEXT("[OK] water_info_sample -> raw Water Info pixels; freshness not established"));return R;
#endif
 });
}
}
#endif

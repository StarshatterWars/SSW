#ifndef WITH_NSAI_WATER_INTEGRATION
#define WITH_NSAI_WATER_INTEGRATION 0
#endif
#if WITH_NSAI_WATER_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "WaterInfoReadback.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
namespace NSAIWaterInfo
{
bool TestReadback(FAutomationTestBase& Test)
{
 if(!GDynamicRHI||FCString::Stricmp(GDynamicRHI->GetName(),TEXT("D3D12"))!=0){Test.AddWarning(TEXT("Water pixel readback not exercised: requires D3D12"));return true;}
 FReadResult Result;const TArray<FIntPoint> Points={FIntPoint(0,0),FIntPoint(3,2)};
 Test.TestFalse(TEXT("readback rejects null texture"),ReadPixels(nullptr,Points,0,Result));
 TStrongObjectPtr<UTextureRenderTarget2DArray> Empty(NewObject<UTextureRenderTarget2DArray>());
 Empty->SizeX=4;Empty->SizeY=3;Empty->Slices=1;Empty->OverrideFormat=PF_FloatRGBA;
 Test.TestFalse(TEXT("readback rejects absent render resource"),ReadPixels(Empty.Get(),Points,0,Result));
 Empty->SizeX=MAX_int32;Empty->SizeY=MAX_int32;
 Test.TestFalse(TEXT("staging overflow refuses before any allocation"),ReadPixels(Empty.Get(),Points,0,Result));Test.TestTrue(TEXT("staging rejection identifies budget"),Result.Error.Contains(TEXT("64MiB")));
 for(const auto Format:{PF_FloatRGBA,PF_A32B32G32R32F})
 {
  TStrongObjectPtr<UTextureRenderTarget2DArray> Texture(NewObject<UTextureRenderTarget2DArray>());
  ON_SCOPE_EXIT{Texture->ReleaseResource();FlushRenderingCommands();};
  const FLinearColor Expected(2.5f,-1.25f,.375f,.75f);Texture->ClearColor=Expected;Texture->Init(4,3,2,Format);Texture->UpdateResourceImmediate(true);
  if(!Test.TestTrue(TEXT("native float array pixel read succeeds"),ReadPixels(Texture.Get(),Points,0,Result))){Test.AddError(Result.Error);return false;}
  Test.TestEqual(TEXT("bounded read returns exact count"),Result.Pixels.Num(),2);
  for(const auto& C:Result.Pixels)Test.TestTrue(TEXT("float read preserves signed and above-one linear values"),C.Equals(Expected,.001f));
  Test.TestFalse(TEXT("array slice beyond allocation refuses"),ReadPixels(Texture.Get(),Points,2,Result));
  Test.TestFalse(TEXT("maximum edge pixel refuses"),ReadPixels(Texture.Get(),{FIntPoint(4,0)},0,Result));
  Test.TestFalse(TEXT("empty batch refuses"),ReadPixels(Texture.Get(),{},0,Result));
  TArray<FIntPoint> TooMany;TooMany.Init(FIntPoint::ZeroValue,9);Test.TestFalse(TEXT("nine pixel batch refuses"),ReadPixels(Texture.Get(),TooMany,0,Result));
 }
 Empty->SizeX=4;Empty->SizeY=3;Empty->OverrideFormat=PF_B8G8R8A8;
 Test.TestFalse(TEXT("unsupported normalized format refuses"),ReadPixels(Empty.Get(),Points,0,Result));Test.TestTrue(TEXT("unsupported format reason"),Result.Error.Contains(TEXT("RGBA16f")));
 return true;
}
}
#endif

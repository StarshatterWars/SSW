#pragma once
#include "CoreMinimal.h"
class UTextureRenderTarget2DArray;
struct FLuaSessionData;
namespace sol { class state; }
class FAutomationTestBase;
namespace NSAIWaterInfo
{
struct FReadResult { TArray<FLinearColor> Pixels; FString Error; };
// Synchronous diagnostic only; no UObject/resource mutation. RHI access stays on RT.
bool ReadPixels(UTextureRenderTarget2DArray* Texture,const TArray<FIntPoint>& Pixels,int32 Slice,FReadResult& Out);
void Bind(sol::state& Lua,FLuaSessionData& Session);
#if WITH_DEV_AUTOMATION_TESTS
bool TestReadback(FAutomationTestBase& Test);
#endif
}

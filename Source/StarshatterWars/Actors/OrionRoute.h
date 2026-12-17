#pragma once
#include "CoreMinimal.h"

namespace OrionRoute
{
    inline constexpr TCHAR Header[]=TEXT("Seconds,FeetX,FeetY,FeetZ,Facing,CameraX,CameraY,CameraZ,Roll,Pitch,Yaw,FOV");
    bool NameOK(const FString& Name);
    bool Patrol(const FString& Name, TArray<FVector>& Out);
}

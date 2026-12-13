#pragma once
#include "CoreMinimal.h"
class UTexture2D;
struct FShipDesign;

namespace ContactImages
{
    FString ShipPath(const FShipDesign* Design, const FString& RuntimeName = {}, int32 Facing = 0, bool bMap = true);
    FString ObjectPath(const FString& Type, const FString& Authored = {});
    FString NamedFacility(const FString& Name);
    FString FacilityPath(const FString& Profile);
    FString AuthoredMapPath(const FShipDesign& Design, int32 Facing);
    FString ListPath(const FString& MapPath);
    UTexture2D* Load(const FString& Path);
}

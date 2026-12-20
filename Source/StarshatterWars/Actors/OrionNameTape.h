#pragma once
#include "CoreMinimal.h"
class UMaterialInterface;

#if !UE_BUILD_SHIPPING
inline const FString& OrionMovieCallsign()
{
    static const FString Override = FParse::Param(FCommandLine::Get(), TEXT("OrionMovie")) &&
        FParse::Param(FCommandLine::Get(), TEXT("OrionQualification"))
        ? FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_ORION_MOVIE_CALLSIGN")).TrimStartAndEnd().Left(24).ToUpper()
        : FString();
    return Override;
}
#endif

// Bake once when fitting the garment. The skinned cloth carries the lettering.
UMaterialInterface* PrintOrionNameTape(UObject* Owner, UMaterialInterface* Material,
    const FString& Label, bool Plate=false, bool Black=false, bool Vinyl=false);

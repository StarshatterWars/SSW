#pragma once

#include "CoreMinimal.h"
#include "SSWPilotAppearanceState.generated.h"

struct FS_PlayerGameInfo;
class FConfigFile;

USTRUCT(BlueprintType)
struct STARSHATTERWARS_API FSSWPilotAppearanceState
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Appearance") uint8 SchemaVersion = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") FName BodyPreset;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") FName Sex;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") float Height = 1.f;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") float Build = 1.f;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") float IrisHue = -1.f;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") float SkinDetail = -1.f;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") float HairMelanin = -1.f;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") float HairRedness = -1.f;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") bool bShaved = false;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") bool bDutyUniform = false;
    UPROPERTY(BlueprintReadOnly, Category = "Appearance") FName Outfit;

    static FSSWPilotAppearanceState FromProfile(const FS_PlayerGameInfo& Profile);
    bool IsValid() const;
    bool ReadFromConfig(const FConfigFile& Config);
    void WriteToConfig(FConfigFile& Config) const;
    bool operator==(const FSSWPilotAppearanceState& Other) const = default;
};

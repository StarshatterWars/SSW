#include "SSWWeaponProjectileImportCommandlet.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "Engine/GameInstance.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
USSWWeaponProjectileImportCommandlet::USSWWeaponProjectileImportCommandlet(){IsClient=true;IsServer=false;IsEditor=true;LogToConsole=true;}
int32 USSWWeaponProjectileImportCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
    auto* Imported=NewObject<UDataTable>();Imported->RowStruct=FWeaponDesign::StaticStruct();
    const FString Directory = FPaths::ProjectContentDir() / TEXT("GameData/Weapons");
    const FString JsonPath = Directory / TEXT("wep.json");

    if (!UStarshatterWeaponDesignSubsystem::ImportJsonCatalog(*Imported, JsonPath)) return 1;
    auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_WeaponDesign.DT_WeaponDesign"));
    if(!Table)return 1;
    int32 Count=0;
    for(const auto& Pair:Imported->GetRowMap())
    {
        const auto& Source=*reinterpret_cast<const FWeaponDesign*>(Pair.Value);

        FWeaponDesign* Dest=nullptr;
        for(const auto& Target:Table->GetRowMap())
        {
            auto* Candidate=reinterpret_cast<FWeaponDesign*>(Target.Value);
            if(Candidate->Name==Source.Name){Dest=Candidate;break;}
        }
        if (Dest) *Dest = Source;
        else Table->AddRow(Pair.Key, Source);
        ++Count;
    }
    if(Count!=Imported->GetRowMap().Num() || Count==0)return 3;
    Table->MarkPackageDirty();
    const FString Filename=FPackageName::LongPackageNameToFilename(Table->GetOutermost()->GetName(),FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;Args.TopLevelFlags=RF_Public|RF_Standalone;Args.SaveFlags=SAVE_NoError;
    if(!UPackage::SavePackage(Table->GetOutermost(),Table,*Filename,Args))return 4;
    UE_LOG(LogTemp,Display,TEXT("Saved %d complete weapon designs from wep.json."),Count);
    return 0;
#else
    return 1;
#endif
}

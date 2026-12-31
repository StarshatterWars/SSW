#include "SSWDesignIngestionCommandlet.h"
#include "GalaxyJsonCatalog.h"
#include "JsonObjectConverter.h"
#include "OOBJsonCatalog.h"
#include "NativeSkinDefinition.h"

#if WITH_EDITOR
#include "Algo/Find.h"
#include "Engine/DataTable.h"
#include "DesignTableJson.h"
#include "ShipDesignRegistry.h"
#include "CargoCatalogSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "StarshatterShipDesignSubsystem.h"
#include "GameStructs_products.h"
#include "SkillsSubsystem.h"
#include "StarshatterSystemDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "UObject/SavePackage.h"
#include "SSWGameInstance.h"
#include "StarshatterGameDataSubsystem.h"
#include "CampaignJsonCatalog.h"
#include "MissionListJson.h"
#include "AwardsJsonCatalog.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "SSWCombatGroupSubsystem.h"
#include "ShipVisualCatalog.h"
#include "ShipActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "AssetCompilingManager.h"
#include "FreightManifest.h"
#include "Farcaster.h"
#include "FlightDeck.h"
#include "LandingGear.h"
#include "Weapon.h"

namespace
{
bool CheckTable(const UDataTable& Imported, const TCHAR* Name, bool bAllowEmpty)
{
    const FString ActivePath = FString::Printf(TEXT("/Game/Game/%s.%s"), Name, Name);
    const auto* Active = LoadObject<UDataTable>(nullptr, *ActivePath);
    if (!Active || Imported.GetRowStruct() != Active->GetRowStruct() || (!bAllowEmpty && Imported.GetRowMap().IsEmpty()))
    {
        UE_LOG(LogTemp, Error, TEXT("Cannot validate staged table %s."), Name);
        return false;
    }

    int32 ImportedOnly = 0;
    int32 ActiveOnly = 0;
    int32 Changed = 0;
    for (const auto& Row : Imported.GetRowMap())
    {
        const uint8* const* Existing = Active->GetRowMap().Find(Row.Key);
        if (!Existing)
            ++ImportedOnly;
        else if (!Imported.GetRowStruct()->CompareScriptStruct(Row.Value, *Existing, 0))
            ++Changed;
    }
    for (const auto& Row : Active->GetRowMap())
        if (!Imported.GetRowMap().Contains(Row.Key))
            ++ActiveOnly;

    UE_LOG(LogTemp, Display, TEXT("%s: %d imported, %d active, %d new, %d active-only, %d changed."),
        Name, Imported.GetRowMap().Num(), Active->GetRowMap().Num(), ImportedOnly, ActiveOnly, Changed);
    if (Imported.GetRowStruct() == FS_OOBForce::StaticStruct())
    {
        for (const auto& Pair : Imported.GetRowMap())
        {
            const auto& NewForce = *reinterpret_cast<const FS_OOBForce*>(Pair.Value);
            for (const auto& Candidate : Active->GetRowMap())
            {
                const auto& OldForce = *reinterpret_cast<const FS_OOBForce*>(Candidate.Value);
                if (OldForce.Iff != NewForce.Iff || OldForce.Empire != NewForce.Empire) continue;
                UE_LOG(LogTemp, Display, TEXT("OOB %s -> %s (id %d -> %d): fleets %d -> %d; battalions %d -> %d; civilian %d -> %d; transport %d -> %d; infrastructure %d -> %d; payload identical=%d."),
                    *Candidate.Key.ToString(), *Pair.Key.ToString(), OldForce.Id, NewForce.Id,
                    OldForce.Fleet.Num(), NewForce.Fleet.Num(), OldForce.Battalion.Num(), NewForce.Battalion.Num(),
                    OldForce.Civilian.Num(), NewForce.Civilian.Num(), OldForce.Transport.Num(), NewForce.Transport.Num(),
                    OldForce.Infrastructure.Num(), NewForce.Infrastructure.Num(),
                    FS_OOBForce::StaticStruct()->CompareScriptStruct(Candidate.Value, Pair.Value, 0));
                break;
            }
        }
    }
    return true;
}

bool ImportProductionRecipes(UDataTable& Table)
{
    const FString Path = FPaths::ProjectContentDir() / TEXT("GameData/Cargo/recipes.json");
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Path))
    {
        UE_LOG(LogTemp, Error, TEXT("Could not read production recipes from %s"), *Path);
        return false;
    }
    Table.RowStruct = FSSWProductionRecipe::StaticStruct();
    const TArray<FString> Problems = Table.CreateTableFromJSONString(Json);
    for (const FString& Problem : Problems)
        UE_LOG(LogTemp, Error, TEXT("%s: %s"), *Path, *Problem);
    if (!Problems.IsEmpty() || Table.GetRowMap().IsEmpty()) return false;

    auto* SkillContext=NewObject<UGameInstance>();
    auto* Skills=NewObject<USkillsSubsystem>(SkillContext);
    if (!Skills->LoadCatalog())return false;
    for (const auto& Row : Table.GetRowMap())
    {
        const auto& Recipe = *reinterpret_cast<const FSSWProductionRecipe*>(Row.Value);
        for (const auto& Requirement:Recipe.RequiredSkillLevels)
        {
            const auto* Skill=Skills->GetCatalog().Find(Requirement.Key);
            if (!Skill || Requirement.Value<1 || Requirement.Value>Skill->MaximumLevel)
            { UE_LOG(LogTemp,Error,TEXT("Recipe %s references unavailable skill %s"),*Row.Key.ToString(),*Requirement.Key.ToString());return false; }
        }
        if ((Recipe.Minerals.IsEmpty() && Recipe.Inputs.IsEmpty()) || Recipe.Minerals.Contains(ESSWMineral::None) ||
            !FMath::IsFinite(Recipe.InputTonnes) || !FMath::IsFinite(Recipe.OutputTonnes) ||
            !FMath::IsFinite(Recipe.SecondsPerBatch) || !Recipe.HasValidSkillRequirements() ||
            !Recipe.CanStart(Recipe.InputTonnes, Recipe.OutputTonnes))
        {
            UE_LOG(LogTemp, Error, TEXT("Invalid production recipe %s in %s"), *Row.Key.ToString(), *Path);
            return false;
        }
    }
    for (const auto& Pair : Table.GetRowMap())
    {
        const auto& Recipe = *reinterpret_cast<const FSSWProductionRecipe*>(Pair.Value);
        TSet<FName> Seen; double Mass = 0;
        for (const auto& Input : Recipe.Inputs)
        {
            if (Input.Item.IsNone() || Seen.Contains(Input.Item) || !FMath::IsFinite(Input.Quantity) ||
                !FMath::IsFinite(Input.UnitTonnes) || Input.Quantity <= 0 || Input.UnitTonnes <= 0) return false;
            Seen.Add(Input.Item); Mass += Input.Quantity * Input.UnitTonnes;
        }
        if (!Recipe.Inputs.IsEmpty() && !FMath::IsNearlyEqual(Mass, Recipe.InputTonnes, 1.e-6)) return false;
    }
    UE_LOG(LogTemp, Display, TEXT("Imported %d production recipes from %s"), Table.GetRowMap().Num(), *Path);
    return true;
}

bool SaveOutputTable(UDataTable& Imported, const TCHAR* Name, bool bStaged = true)
{
    FString BaseName(Name);
    BaseName.RemoveFromStart(TEXT("DT_"));
    const FString TestName = bStaged ? TEXT("DT_Test_") + BaseName : FString(Name);
    const FString PackageName = (bStaged ? TEXT("/Game/Editor/GeneratedDesigns/") : TEXT("/Game/Game/")) + TestName;
    const FString ObjectPath = PackageName + TEXT(".") + TestName;
    auto* Package = CreatePackage(*PackageName);
    auto* Staged = LoadObject<UDataTable>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
    if (!Staged)
        Staged = NewObject<UDataTable>(Package, FName(*TestName), RF_Public | RF_Standalone);
    if (Staged->GetOutermost() != Package)
        return false;

    if (Staged->GetRowStruct())
        Staged->EmptyTable();
    Staged->RowStruct = Imported.RowStruct;
    for (const auto& Row : Imported.GetRowMap())
        Staged->AddRow(Row.Key, *reinterpret_cast<const FTableRowBase*>(Row.Value));

    const FString Filename = FPackageName::LongPackageNameToFilename(PackageName,
        FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    return UPackage::SavePackage(Package, Staged, *Filename, Args);
}


bool MeasureShipHullBounds()
{
    const FString Path=FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json");
    FString Source;
    TArray<TSharedPtr<FJsonValue>> Objects;
    if(!FFileHelper::LoadFileToString(Source,*Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source),Objects)) return false;
    auto* Table=NewObject<UDataTable>();
    if(!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Table,Path)) return false;
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    if(!World || !GEngine) return false;
    GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    TArray<TSharedPtr<FJsonValue>> Report;
    int32 Measured=0,Unmodeled=0;
    for(const auto& Value:Objects)
    {
        const auto Object=Value->AsObject();
        const FString Key=Object->GetStringField(TEXT("Row"));
        auto* Row=Table->FindRow<FShipDesign>(FName(*Key),TEXT("Hull measurement"),false);
        if(!Row) return false;
        const auto Record=MakeShared<FJsonObject>(); Record->SetStringField(TEXT("design"),Key);
        auto* Class=ShipVisualCatalog::Resolve(Key,Row->Model);
        auto* Actor=Class?World->SpawnActor<AShipActor>(Class):nullptr;
        if(Actor && (Key.Equals(TEXT("Asteroid Base")) || Key.Equals(TEXT("Mining Station")))) Actor->SetActorScale3D(FVector(Row->Scale));
        FAssetCompilingManager::Get().FinishAllCompilation();
        if(!Actor || !Actor->HullMesh || !Actor->HullMesh->GetStaticMesh())
        {
            Record->SetStringField(TEXT("status"),TEXT("No authored hull mesh; no measurement invented"));
            Record->SetStringField(TEXT("model"),Row->Model); ++Unmodeled;
            Row->CollisionRadius=0; Object->SetNumberField(TEXT("CollisionRadius"),0);
        }
        else
        {
            const FTransform FlightFrame(Actor->GetActorQuat(),Actor->GetActorLocation(),FVector::OneVector);
            const FTransform HullFrame=Actor->HullMesh->GetComponentTransform().GetRelativeTransform(FlightFrame);
            const auto Bounds=Actor->HullMesh->CalcBounds(HullFrame);
            const double Radius=Bounds.Origin.Size()+Bounds.SphereRadius;
            if(!FMath::IsFinite(Radius) || Radius<=0) return false;
            Row->CollisionRadius=static_cast<float>(Radius); Object->SetNumberField(TEXT("CollisionRadius"),Row->CollisionRadius);
            Record->SetStringField(TEXT("status"),TEXT("Measured"));
            Record->SetStringField(TEXT("class"),Class->GetPathName());
            Record->SetStringField(TEXT("mesh"),Actor->HullMesh->GetStaticMesh()->GetPathName());
            Record->SetNumberField(TEXT("radiusMetres"),Row->CollisionRadius);
            Record->SetStringField(TEXT("center"),Bounds.Origin.ToString());
            Record->SetStringField(TEXT("extent"),Bounds.BoxExtent.ToString()); ++Measured;
        }
        Report.Add(MakeShared<FJsonValueObject>(Record));
        if(Actor) Actor->Destroy();
    }
    FString ReportJson,Updated;
    const FString ReportPath=FPaths::ProjectSavedDir()/TEXT("Analysis/Phase5MeasuredHullBounds.json");
    if(!FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&ReportJson)) ||
       !FFileHelper::SaveStringToFile(ReportJson,*ReportPath,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
       !FJsonSerializer::Serialize(Objects,TJsonWriterFactory<>::Create(&Updated))) return false;
    if(!FFileHelper::SaveStringToFile(Source,*(FPaths::ProjectSavedDir()/TEXT("Analysis/Phase5PreMeasurementShips.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
       !FFileHelper::SaveStringToFile(Updated,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return false;
    if(!SaveOutputTable(*Table,TEXT("DT_ShipDesign"),false)) return false;
    UE_LOG(LogTemp,Display,TEXT("[HullMeasurement] %d measured, %d without authored mesh; %d total. Report: %s"),Measured,Unmodeled,Objects.Num(),*ReportPath);
    return true;
}

bool WriteShipAndWeaponJsonTables()
{
    auto* Ships = NewObject<UDataTable>();
    auto* Weapons = NewObject<UDataTable>();
    const FString GameData = FPaths::ProjectContentDir() / TEXT("GameData");
    if (!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Ships, GameData / TEXT("Ships/ships.json")) ||
        !UStarshatterWeaponDesignSubsystem::ImportJsonCatalog(*Weapons, GameData / TEXT("Weapons/wep.json")))
        return false;
    if (!SaveOutputTable(*Ships, TEXT("DT_ShipDesign"), false) ||
        !SaveOutputTable(*Weapons, TEXT("DT_WeaponDesign"), false))
        return false;

    UE_LOG(LogTemp, Display, TEXT("Saved %d JSON ship rows and %d JSON weapon rows to the active DataTables"),
        Ships->GetRowMap().Num(), Weapons->GetRowMap().Num());
    return true;
}


}


#endif

USSWDesignIngestionCommandlet::USSWDesignIngestionCommandlet()
{
    IsEditor = true;
    IsClient = false;
    IsServer = false;
    LogToConsole = true;
}

int32 USSWDesignIngestionCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
    if(FParse::Param(*Params,TEXT("MeasureShipHullBounds"))) return MeasureShipHullBounds()?0:1;
    if(FParse::Param(*Params,TEXT("WriteShipJsonTable")))
    {
        auto* Table=NewObject<UDataTable>();
        if(!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Table,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json")))return 1;
        return SaveOutputTable(*Table,TEXT("DT_ShipDesign"),false)?0:1;
    }


    if (FParse::Param(*Params, TEXT("WriteFlightSchool")))
    {
        auto* Data=NewObject<UStarshatterGameDataSubsystem>(NewObject<USSWGameInstance>());
        if (!Data->RebuildCampaignOneTrainingMissions()) return 90;
        auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_Campaign.DT_Campaign"));
        if (!Table) return 91;
        const FString File=FPackageName::LongPackageNameToFilename(TEXT("/Game/Game/DT_Campaign"),FPackageName::GetAssetPackageExtension());
        FSavePackageArgs Args;
        Args.TopLevelFlags=RF_Public | RF_Standalone;
        if (!UPackage::SavePackage(Table->GetOutermost(),Table,*File,Args)) return 92;
        if (!FParse::Param(*Params,TEXT("WriteOOBJsonTables"))) return 0;
    }
    if (FParse::Param(*Params, TEXT("WriteOOBJsonTables")))
    {
        const FString Directory = FPaths::ProjectContentDir() / TEXT("GameData/Campaigns/OOB");
        auto* Combined = NewObject<UDataTable>();
        FString Error;
        if (!OOBJsonCatalog::ImportDirectory(*Combined, Directory, Error))
        {
            UE_LOG(LogTemp, Error, TEXT("[OOBJson] %s"), *Error);
            return 54;
        }
        return SaveOutputTable(*Combined, TEXT("DT_CombatGroup"), false) ? 0 : 55;
    }
    if(FParse::Param(*Params,TEXT("WriteCampaignJsonTables")))
    {
        auto* Context=NewObject<USSWGameInstance>();
        auto* Data=NewObject<UStarshatterGameDataSubsystem>(Context);
        Data->CampaignDataTable=NewObject<UDataTable>(Context);Data->CampaignDataTable->RowStruct=FS_Campaign::StaticStruct();
        Data->CampaignActionDataTable=NewObject<UDataTable>(Context);Data->CampaignActionDataTable->RowStruct=FS_CampaignAction::StaticStruct();
        Data->ZonesDataTable=NewObject<UDataTable>(Context);Data->ZonesDataTable->RowStruct=FS_CampaignZone::StaticStruct();
        int32 Campaigns=0,Actions=0,Zones=0;
        for(int32 I=1;I<=5;++I)
        {
            const FString Directory=FPaths::ProjectContentDir()/FString::Printf(TEXT("GameData/Campaigns/%02d"),I);
            const FTCHARToUTF8 Path(*(Directory/TEXT("campaign.json")));
            Data->LoadCampaignData(Path.Get(), true);
            FS_Campaign* Row=nullptr;
            for(const auto& Pair:Data->CampaignDataTable->GetRowMap())
                if(reinterpret_cast<FS_Campaign*>(Pair.Value)->Index==I-1)Row=reinterpret_cast<FS_Campaign*>(Pair.Value);
            if(!Row)return 30;

            ++Campaigns;Actions+=Row->Action.Num();Zones+=Row->Zone.Num();
        }
        UE_LOG(LogTemp,Display,TEXT("[CampaignJson] %d campaigns, %d actions, %d zones"),Campaigns,Actions,Zones);
        return SaveOutputTable(*Data->CampaignDataTable,TEXT("DT_Campaign"),false) &&
            SaveOutputTable(*Data->CampaignActionDataTable,TEXT("DT_CampaignAction"),false) &&
            SaveOutputTable(*Data->ZonesDataTable,TEXT("DT_CampaignZone"),false)?0:35;
    }


    if(FParse::Param(*Params,TEXT("PreparePropulsionMeshes")))
    {
        auto* Catalog=NewObject<UDataTable>();
        if(!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Catalog,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json")))return 1;
        TMap<UStaticMesh*,bool> Required;int32 Updated=0,Retained=0;
        for(const auto& Entry:ShipVisualCatalog::Entries())
        {
            auto* Class=ShipVisualCatalog::Resolve(Entry.Definition,Entry.Model);
            auto* Actor=Class?Cast<AShipActor>(Class->GetDefaultObject()):nullptr;
            UStaticMesh* Mesh=Actor && Actor->HullMesh?Actor->HullMesh->GetStaticMesh():nullptr;
            if(!Mesh || !Mesh->GetOutermost()->GetName().StartsWith(TEXT("/Game/")))continue;
            const auto* Row=Catalog->FindRow<FShipDesign>(FName(Entry.Definition),TEXT("Propulsion CPU geometry"),false);
            if(!Row)Row=Catalog->FindRow<FShipDesign>(FName(Entry.Design),TEXT("Propulsion CPU geometry"),false);
            const bool Needed=Row && ((Actor->bEnableMainEngineEmitters && Row->Drive.ContainsByPredicate([](const auto& Drive){return !Drive.Ports.IsEmpty();})) ||
                (Actor->bEnableThrusterEmitters && Row->Thruster.ContainsByPredicate([](const auto& Thruster){return !Thruster.Ports.IsEmpty();})));
            Required.FindOrAdd(Mesh)|=Needed;
        }
        for(const auto& Pair:Required)
        {
            UStaticMesh* Mesh=Pair.Key;const bool Needed=Pair.Value;if(Needed)++Retained;
            if(Mesh->bAllowCPUAccess==Needed)continue;
            const FString Filename=FPackageName::LongPackageNameToFilename(Mesh->GetOutermost()->GetName(),FPackageName::GetAssetPackageExtension());
            const FString Backup=FPaths::ProjectDir()/TEXT("Backup/FleetHullPortCPU")/(Mesh->GetOutermost()->GetName().RightChop(6)+FPackageName::GetAssetPackageExtension());
            // Restore only flags changed by this migration; preserve pre-existing CPU readers.
            if(!Needed && !IFileManager::Get().FileExists(*Backup))continue;
            IFileManager::Get().MakeDirectory(*FPaths::GetPath(Backup),true);
            if(!IFileManager::Get().FileExists(*Backup) && IFileManager::Get().Copy(*Backup,*Filename)!=COPY_OK)return 1;
            Mesh->Modify();Mesh->bAllowCPUAccess=Needed;Mesh->PostEditChange();FAssetCompilingManager::Get().FinishAllCompilation();Mesh->GetOutermost()->MarkPackageDirty();
            FSavePackageArgs Args;Args.TopLevelFlags=RF_Public|RF_Standalone;Args.SaveFlags=SAVE_NoError;
            if(!UPackage::SavePackage(Mesh->GetOutermost(),Mesh,*Filename,Args))return 1;
            ++Updated;
        }
        UE_LOG(LogTemp,Display,TEXT("Propulsion mesh preparation: %d powered hull meshes retained, %d flags saved"),Retained,Updated);return 0;
    }


    if (FParse::Param(*Params, TEXT("WriteShipAndWeaponJsonTables")))
        return WriteShipAndWeaponJsonTables() ? 0 : 1;

    if (FParse::Param(*Params, TEXT("WriteSingleMissions")))
    {
        auto* Context = NewObject<USSWGameInstance>();
        auto* Data = NewObject<UStarshatterGameDataSubsystem>(Context);
        Data->SingleMissionsDataTable = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_SingleMissions.DT_SingleMissions"));
        if (!Data->SingleMissionsDataTable) return 1;
        Data->SingleMissionsDataTable = DuplicateObject<UDataTable>(Data->SingleMissionsDataTable, GetTransientPackage());
        Data->LoadSingleMissions();
        if (Data->GetSingleMissionScenarios().IsEmpty()) return 1;
        Data->SingleMissionsDataTable->EmptyTable();
        for(const auto& Row:Data->GetSingleMissionScenarios())Data->SingleMissionsDataTable->AddRow(Row.RowName,Row);
        return SaveOutputTable(*Data->SingleMissionsDataTable, TEXT("DT_SingleMissions"), false) ? 0 : 1;
    }

    if (FParse::Param(*Params, TEXT("WriteCargoCatalog")))
    {
        auto* Table = NewObject<UDataTable>();
        return UCargoCatalogSubsystem::ImportDefinitions(*Table) &&
            SaveOutputTable(*Table, TEXT("DT_CargoCatalog"), false) ? 0 : 1;
    }

    if (FParse::Param(*Params, TEXT("WriteSystemDesign")))
    {
        auto* Table = NewObject<UDataTable>();
        return UStarshatterSystemDesignSubsystem::ImportDefinitions(*Table) &&
            SaveOutputTable(*Table, TEXT("DT_SystemDesign"), false) ? 0 : 1;
    }


    if (FParse::Param(*Params, TEXT("WriteProductionFacilities")))
    {
        FString Json;
        if (!FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() /
            TEXT("GameData/Production/facilities.json")))) return 1;
        auto* Table = NewObject<UDataTable>();
        Table->RowStruct = FSSWProductionFacility::StaticStruct();
        const TArray<FString> Problems = Table->CreateTableFromJSONString(Json);
        for (const FString& Problem : Problems)
            UE_LOG(LogTemp, Error, TEXT("%s"), *Problem);
        if (!Problems.IsEmpty() || Table->GetRowMap().IsEmpty()) return 1;
        UE_LOG(LogTemp, Display, TEXT("Imported %d production facilities"), Table->GetRowMap().Num());
        return SaveOutputTable(*Table, TEXT("DT_ProductionFacilities"), false) ? 0 : 1;
    }

    if (FParse::Param(*Params, TEXT("WriteProductionRecipes")))
    {
        auto* Table = NewObject<UDataTable>();
        return ImportProductionRecipes(*Table) &&
            SaveOutputTable(*Table, TEXT("DT_ProductionRecipes"), false) ? 0 : 1;
    }

    if(FParse::Param(*Params,TEXT("ExportGalaxyJson")))
    {
        auto* Context=NewObject<USSWGameInstance>();
        auto* Environment=NewObject<UStarshatterEnvironmentSubsystem>(Context);Environment->SSWInstance=Context;
        if (!Environment->LoadGalaxyMap()) return 1;
        TArray<FRegion> Regions;
        if(!Environment->RegionsDataTable)return 1;
        for(const FName Key:Environment->RegionsDataTable->GetRowNames())
            if(const auto* Row=Environment->RegionsDataTable->FindRow<FRegion>(Key,TEXT("Galaxy export")))Regions.Add(*Row);
        FString Error;const FString Path=FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/galaxy.json");
        if(!GalaxyJsonCatalog::Save(Path,Environment->GalaxyDataArray,Regions,Error))
        {UE_LOG(LogTemp,Error,TEXT("%s"),*Error);return 1;}
        UE_LOG(LogTemp,Display,TEXT("Exported validated galaxy JSON: %d systems, %d regions"),Environment->GalaxyDataArray.Num(),Regions.Num());return 0;
    }

    if (FParse::Param(*Params, TEXT("WriteJanusProduction")))
    {
        auto* Table = NewObject<UDataTable>();
        if (!ImportProductionRecipes(*Table)) return 2;
        auto* ImportedShips = NewObject<UDataTable>();
        if (!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*ImportedShips,
            FPaths::ProjectContentDir() / TEXT("GameData/Ships/ships.json"))) return 2;
        const auto* ActiveShips = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
        if (!ActiveShips || ActiveShips->GetRowStruct() != FShipDesign::StaticStruct()) return 2;
        auto* UpdatedShips = DuplicateObject<UDataTable>(ActiveShips, GetTransientPackage());
        for (const TCHAR* Name : {TEXT("ProcessingFacility"), TEXT("AsteroidBase"), TEXT("MiningStation")})
        {
            const FName Key(Name);
            const auto* Row = ImportedShips->FindRow<FShipDesign>(Key, TEXT("Write Janus production"));
            if (!Row) return 2;
            UpdatedShips->AddRow(Key, *Row);
        }
        if (!SaveOutputTable(*UpdatedShips, TEXT("DT_ShipDesign"), false)) return 2;

        auto* Context = NewObject<USSWGameInstance>();
        auto* Environment = NewObject<UStarshatterEnvironmentSubsystem>(Context);
        Environment->SSWInstance = Context;
        Environment->GalaxyDataTable = NewObject<UDataTable>(Context);
        Environment->GalaxyDataTable->RowStruct = FS_Galaxy::StaticStruct();
        Environment->RegionsDataTable = NewObject<UDataTable>(Context);
        Environment->RegionsDataTable->RowStruct = FRegion::StaticStruct();
        if (!Environment->LoadGalaxyMap()) return 1;
        auto* LiveGalaxy = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_GalaxyMap.DT_GalaxyMap"));
        if (!LiveGalaxy || LiveGalaxy->GetRowStruct() != FS_Galaxy::StaticStruct()) return 2;
        auto* Updated = DuplicateObject<UDataTable>(LiveGalaxy, GetTransientPackage());
        for (const FName Name : Updated->GetRowNames())
        {
            auto* Row = Updated->FindRow<FS_Galaxy>(Name, TEXT("Production import"));
            const auto* Authored = Environment->GalaxyDataTable->FindRow<FS_Galaxy>(Name, TEXT("Production import"), false);
            if (Row && Authored) Row->ProductionSites = Authored->ProductionSites;
        }
        auto* LiveRegions = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_Region.DT_Region"));
        if (!LiveRegions || LiveRegions->GetRowStruct() != FRegion::StaticStruct()) return 2;
        auto* UpdatedRegions = DuplicateObject<UDataTable>(LiveRegions, GetTransientPackage());
        const auto* Kalon = Environment->RegionsDataTable->FindRow<FRegion>(TEXT("Kalon"), TEXT("Production import"));
        if (!Kalon) return 2;
        UpdatedRegions->AddRow(TEXT("Kalon"), *Kalon);
        return SaveOutputTable(*UpdatedRegions, TEXT("DT_Region"), false) &&
            SaveOutputTable(*Table, TEXT("DT_ProductionRecipes"), false) &&
            SaveOutputTable(*Updated, TEXT("DT_GalaxyMap"), false) ? 0 : 2;
    }


    auto* Context = NewObject<USSWGameInstance>();

    const bool bVerifyWorldTables = FParse::Param(*Params, TEXT("VerifyWorldTables"));
    if (bVerifyWorldTables || FParse::Param(*Params, TEXT("WriteWorldTables")))
    {
        auto* Environment = NewObject<UStarshatterEnvironmentSubsystem>(Context);
        Environment->SSWInstance = Context;
        Environment->GalaxyDataTable = NewObject<UDataTable>(Context);
        Environment->GalaxyDataTable->RowStruct = FS_Galaxy::StaticStruct();
        Environment->RegionsDataTable = NewObject<UDataTable>(Context);
        Environment->RegionsDataTable->RowStruct = FRegion::StaticStruct();
        if (!Environment->LoadGalaxyMap()) return 1;
        // Keep stable row keys for existing asset references. The JSON catalog
        // owns the entire row, including nested moons and non-city installations.
        const auto SaveWorlds = [bVerifyWorldTables](const auto& Authored, const TCHAR* Name, const auto& RowType)
        {
            using FBody = typename TDecay<decltype(RowType)>::Type;
            const FString Path = FString::Printf(TEXT("/Game/Game/%s.%s"), Name, Name);
            auto* Active = LoadObject<UDataTable>(nullptr, *Path);
            if (!Active || Active->GetRowStruct() != FBody::StaticStruct() || Authored.IsEmpty()) return false;
            auto* Updated = DuplicateObject<UDataTable>(Active, GetTransientPackage());
            TSet<FString> Applied;
            int32 Changed = 0;
            for (const auto& Pair : Updated->GetRowMap())
            {
                auto& Row = *reinterpret_cast<FBody*>(Pair.Value);
                const FString Key = Row.Name.TrimStartAndEnd();
                const FBody* Source = Authored.Find(Key);
                if (!Source || Applied.Contains(Key))
                {
                    UE_LOG(LogTemp,Error,TEXT("%s unmatched or duplicate row %s"),Name,*Key);
                    return false;
                }
                if (!FBody::StaticStruct()->CompareScriptStruct(&Row, Source, 0))
                {
                    ++Changed;
                    Row = *Source;
                }
                Applied.Add(Key);
            }
            for (const auto& Pair : Authored)
            {
                if (Applied.Contains(Pair.Key)) continue;
                if (Updated->GetRowMap().Contains(FName(*Pair.Key))) return false;
                Updated->AddRow(FName(*Pair.Key), Pair.Value);
                ++Changed;
            }
            UE_LOG(LogTemp,Display,TEXT("[WorldTables] %s rows=%d differences=%d"),Name,Authored.Num(),Changed);
            if (Updated->GetRowMap().Num()!=Authored.Num()) return false;
            if (Changed==0) return true;
            return !bVerifyWorldTables && SaveOutputTable(*Updated, Name, false);
        };
        return SaveWorlds(Environment->PlanetMapByName, TEXT("DT_Planets"), FPlanet{})
            && SaveWorlds(Environment->MoonMapByName, TEXT("DT_Moons"), FMoon{}) ? 0 : 2;
    }

    auto* Weapons = NewObject<UStarshatterWeaponDesignSubsystem>(Context);
    auto* Ships = NewObject<UStarshatterShipDesignSubsystem>(Context);

    auto* SystemTable = NewObject<UDataTable>();
    auto* WeaponTable = NewObject<UDataTable>();
    auto* ShipTable = NewObject<UDataTable>();
    SystemTable->RowStruct = FSystemDesign::StaticStruct();
    WeaponTable->RowStruct = FWeaponDesign::StaticStruct();
    ShipTable->RowStruct = FShipDesign::StaticStruct();
    Weapons->WeaponDesignDataTable = WeaponTable;
    Ships->ShipDesignDataTable = ShipTable;

    if (!UStarshatterSystemDesignSubsystem::ImportDefinitions(*SystemTable)) return 1;
    const FString GameData = FPaths::ProjectContentDir() / TEXT("GameData");
    if (!UStarshatterWeaponDesignSubsystem::ImportJsonCatalog(*WeaponTable, GameData / TEXT("Weapons/wep.json")) ||
        !UStarshatterShipDesignSubsystem::ImportJsonCatalog(*ShipTable, GameData / TEXT("Ships/ships.json"))) return 1;
    Weapons->ReadWeaponDesignData();

    struct FTableOutput { UDataTable* Table; const TCHAR* Name; bool bAllowEmpty = false; };
    TArray<FTableOutput> Tables = {
        {SystemTable, TEXT("DT_SystemDesign")},
        {WeaponTable, TEXT("DT_WeaponDesign")},
        {ShipTable, TEXT("DT_ShipDesign")}
    };
    const auto Stage = [&Tables](const TCHAR* Name, bool bPreserveAuthoredRows = false, bool bAllowEmpty = false)
    {
        const FString Path = FString::Printf(TEXT("/Game/Game/%s.%s"), Name, Name);
        const auto* Active = LoadObject<UDataTable>(nullptr, *Path);
        if (!Active || !Active->RowStruct)
        {
            UE_LOG(LogTemp, Error, TEXT("Missing table schema: %s"), *Path);
            return static_cast<UDataTable*>(nullptr);
        }
        auto* Table = NewObject<UDataTable>();
        Table->RowStruct = Active->RowStruct;
        if (bPreserveAuthoredRows)
            for (const auto& Row : Active->GetRowMap())
                Table->AddRow(Row.Key, *reinterpret_cast<const FTableRowBase*>(Row.Value));
        Tables.Add({Table, Name, bAllowEmpty});
        return Table;
    };

    auto* Campaign = NewObject<UStarshatterGameDataSubsystem>(Context);
    Campaign->CampaignDataTable = Stage(TEXT("DT_Campaign"));
    Campaign->CampaignActionDataTable = Stage(TEXT("DT_CampaignAction"));
    Campaign->ZonesDataTable = Stage(TEXT("DT_CampaignZone"));
    Campaign->CutsceneDataTable = Stage(TEXT("DT_Cutscene"));
    Campaign->SingleMissionsDataTable = Stage(TEXT("DT_SingleMissions"));
    UDataTable* StoryMissions = Stage(TEXT("DT_StoryMissions"), true, true);
    if (!StoryMissions || StoryMissions->GetRowStruct() != FS_CampaignMission::StaticStruct())
    {
        UE_LOG(LogTemp, Error, TEXT("DT_StoryMissions must use FS_CampaignMission rows."));
        return 1;
    }
    if (!Campaign->ImportStoryMissions(*StoryMissions))
    {
        UE_LOG(LogTemp, Error, TEXT("Story mission JSON validation failed."));
        return 1;
    }
    Campaign->MultiplayerMissionsDataTable = Stage(TEXT("DT_MultiplayerMissions"));
    Campaign->OrderOfBattleDataTable = Stage(TEXT("DT_OrderOfBattle"), true);
    if (!Campaign->CampaignDataTable || !Campaign->CampaignActionDataTable || !Campaign->ZonesDataTable ||
        !Campaign->CutsceneDataTable || !Campaign->SingleMissionsDataTable || !Campaign->MultiplayerMissionsDataTable ||
        !Campaign->OrderOfBattleDataTable)
        return 1;
    Campaign->InitializeCampaignData();
    Campaign->LoadSingleMissions();
    for(const auto& Row:Campaign->GetSingleMissionScenarios())Campaign->SingleMissionsDataTable->AddRow(Row.RowName,Row);
    Campaign->LoadMultiplayerMissions();

    Campaign->LoadAwardsJson();

    auto* Roster = NewObject<USSWCombatGroupSubsystem>(Context);
    Roster->CombatGroupDataTable = Stage(TEXT("DT_CombatGroup"));
    if (!Roster->CombatGroupDataTable) return 1;
    Roster->InitializeCombatRoster();

    auto* Environment = NewObject<UStarshatterEnvironmentSubsystem>(Context);
    Environment->SSWInstance = Context;
    Environment->GalaxyDataTable = Stage(TEXT("DT_GalaxyMap"));
    Environment->RegionsDataTable = Stage(TEXT("DT_Region"));
    if (!Environment->GalaxyDataTable || !Environment->RegionsDataTable) return 1;
    if (!Environment->LoadGalaxyMap()) return 1;

    if (Campaign->CampaignDataTable->GetRowMap().Num() != 5)
    {
        UE_LOG(LogTemp, Error, TEXT("Expected five campaign definitions."));
        return 1;
    }

    bool bWithinLimits = true;
    TSet<FName> UnresolvedSystemKeys;
    for (const auto& Pair : ShipTable->GetRowMap())
    {
        const auto& Row = *reinterpret_cast<const FShipDesign*>(Pair.Value);
        const auto Limit = [&](int32 Count, int32 Max, const TCHAR* Field)
        {
            if (Count <= Max) return;
            UE_LOG(LogTemp, Error, TEXT("%s: %s has %d entries, limit is %d."), *Pair.Key.ToString(), Field, Count, Max);
            bWithinLimits = false;
        };
        const auto CheckSystemKey = [&](const FString& Name)
        {
            const FName Key(*Name.TrimStartAndEnd());
            if (!Key.IsNone() && !SystemTable->GetRowMap().Contains(Key))
                UnresolvedSystemKeys.Add(Key);
        };
        for (const auto& Power : Row.Power) CheckSystemKey(Power.DesignName);
        for (const auto& Drive : Row.Drive) CheckSystemKey(Drive.DesignName);
        for (const auto& Thruster : Row.Thruster) CheckSystemKey(Thruster.DesignName);
        for (const auto& Shield : Row.Shield) CheckSystemKey(Shield.DesignName);
        for (const auto& Computer : Row.Computer) CheckSystemKey(Computer.DesignName);
        for (const auto& Gun : Row.Weapon) CheckSystemKey(Gun.DesignName);
        for (const auto& Caster : Row.Farcaster)
            Limit(Caster.ApproachPoints.Num(), Farcaster::NUM_APPROACH_PTS, TEXT("farcaster approach"));
        for (const auto& Gear : Row.LandingGear)
            Limit(Gear.GearItems.Num(), LandingGear::MAX_GEAR, TEXT("landing gear"));
        for (const auto& Deck : Row.FlightDeck)
            Limit(Deck.ApproachPoints.Num(), FlightDeck::NUM_APPROACH_PTS, TEXT("flight deck approach"));
        for (const auto& Gun : Row.Weapon)
            Limit(Gun.Muzzles.Num(), Weapon::MAX_BARRELS, TEXT("weapon muzzles"));
    }
    TArray<FName> MissingKeys = UnresolvedSystemKeys.Array();
    MissingKeys.Sort(FNameLexicalLess());
    for (const FName Key : MissingKeys)
        UE_LOG(LogTemp, Warning, TEXT("No sys.json component template for design key '%s'."), *Key.ToString());

    bool bAliasesValid = true;
    for (const auto& Entry : ShipVisualCatalog::Entries())
    {
        if (ShipVisualCatalog::DefinitionName(Entry.Design, Entry.Model) == Entry.Definition) continue;
        UE_LOG(LogTemp, Error, TEXT("Catalog alias %s / %s failed to resolve %s."), Entry.Design, Entry.Model, Entry.Definition);
        bAliasesValid = false;
    }
    if (!bWithinLimits || !bAliasesValid) return 1;

    for (const auto& Table : Tables)
        if (!CheckTable(*Table.Table, Table.Name, Table.bAllowEmpty))
            return 1;


    if (FParse::Param(*Params, TEXT("WriteUpdatedMissionTables")))
    {
        const TSet<FString> Requested={TEXT("DT_Campaign"),TEXT("DT_Cutscene"),TEXT("DT_SingleMissions"),TEXT("DT_StoryMissions"),TEXT("DT_MultiplayerMissions"),TEXT("DT_ShipDesign")};
        for (const auto& Table:Tables)
            if (Requested.Contains(Table.Name) && !SaveOutputTable(*Table.Table,Table.Name,false)) return 2;
    }
    if (FParse::Param(*Params, TEXT("WriteStaged")))
    {
        for (const auto& Table : Tables)
            if (!SaveOutputTable(*Table.Table, Table.Name))
                return 2;
    }
    if (FParse::Param(*Params, TEXT("WriteStoryMissions")) &&
        !SaveOutputTable(*StoryMissions, TEXT("DT_StoryMissions"), false)) return 2;
    return 0;
#else
    return 1;
#endif
}



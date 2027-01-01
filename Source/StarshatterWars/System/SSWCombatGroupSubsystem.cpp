/*=============================================================================
    Project:        Starshatter Wars
    Studio:         Fractal Dev Studios
    Copyright:      (C) 2025-2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC

    SUBSYSTEM:      Combat Group Data
    FILE:           SSWCombatGroupSubsystem.cpp
    AUTHOR:         Carlos Bott

    OVERVIEW
    ========
    Static combat-group ingestion and DataTable read subsystem.

    PHASE 1:
    Copy the old GameData combat-group methods first with minimal changes.
=============================================================================*/

#include "SSWCombatGroupSubsystem.h"
#include "SessionCatalog.h"
#include "OOBJsonCatalog.h"

#include "StarshatterAssetRegistrySubsystem.h"
#include "SSWGameInstance.h"
#include "GameStructs.h"

#include "Engine/DataTable.h"
#include "FormattingUtils.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

#include "Logging/LogMacros.h"
#include "CombatGroupRegistry.h"


// -----------------------------------------------------------------------------
// Local helpers
// -----------------------------------------------------------------------------

template<typename TEnum>
static bool SSWStringToEnum(const FString& InText, TEnum& OutValue, bool bLogFailure = false)
{
    const UEnum* EnumObj = StaticEnum<TEnum>();
    if (!EnumObj)
    {
        return false;
    }

    FString Candidate = InText;
    Candidate.TrimStartAndEndInline();

    for (int32 Index = 0; Index < EnumObj->NumEnums(); ++Index)
    {
        const FString ShortName = EnumObj->GetNameStringByIndex(Index);
        if (ShortName.Equals(Candidate, ESearchCase::IgnoreCase))
        {
            OutValue = static_cast<TEnum>(EnumObj->GetValueByIndex(Index));
            return true;
        }
    }

    for (int32 Index = 0; Index < EnumObj->NumEnums(); ++Index)
    {
        const FString FullName = EnumObj->GetNameByIndex(Index).ToString();
        if (FullName.Equals(Candidate, ESearchCase::IgnoreCase))
        {
            OutValue = static_cast<TEnum>(EnumObj->GetValueByIndex(Index));
            return true;
        }
    }

    if (bLogFailure)
    {
        UE_LOG(LogTemp, Warning, TEXT("[CombatGroupSubsystem] Failed enum parse '%s'"), *InText);
    }

    return false;
}

static FString NormalizeCombatGroupTypeToken(FString InToken)
{
    InToken.TrimStartAndEndInline();
    InToken.ReplaceInline(TEXT("-"), TEXT("_"));
    InToken.ReplaceInline(TEXT(" "), TEXT("_"));
    InToken = InToken.ToUpper();

    if (InToken == TEXT("CARRIERGROUP"))
    {
        return TEXT("CARRIER_GROUP");
    }
    else if (InToken == TEXT("BATTLEGROUP"))
    {
        return TEXT("BATTLE_GROUP");
    }
    else if (InToken == TEXT("DESTROYERSQUADRON"))
    {
        return TEXT("DESTROYER_SQUADRON");
    }
    else if (InToken == TEXT("FIGHTERSQUADRON"))
    {
        return TEXT("FIGHTER_SQUADRON");
    }

    return InToken;
}

// -----------------------------------------------------------------------------
// Subsystem lifecycle
// -----------------------------------------------------------------------------

void USSWCombatGroupSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    UGameInstance* GI = GetGameInstance();
    if (!GI)
    {
        UE_LOG(LogTemp, Error, TEXT("[CombatGroupSubsystem] Initialize: GameInstance is null"));
        return;
    }

    GetSSWInstance();
    SetProjectPath();
}

void USSWCombatGroupSubsystem::Deinitialize()
{
    ClearCombatGroupData();
    Super::Deinitialize();
}

void USSWCombatGroupSubsystem::GetSSWInstance()
{
    if (UGameInstance* GI = GetGameInstance())
    {
        SSWInstance = Cast<USSWGameInstance>(GI);
    }
}

bool USSWCombatGroupSubsystem::ResolveCombatGroupDataTable()
{
    if (CombatGroupDataTable)
    {
        return true;
    }

    UGameInstance* GI = GetGameInstance();
    if (!GI)
    {
        UE_LOG(LogTemp, Error, TEXT("[CombatGroupSubsystem] ResolveCombatGroupDataTable: GameInstance is null"));
        return false;
    }

    UStarshatterAssetRegistrySubsystem* AssetRegistry =
        GI->GetSubsystem<UStarshatterAssetRegistrySubsystem>();

    if (!AssetRegistry)
    {
        UE_LOG(LogTemp, Error, TEXT("[CombatGroupSubsystem] ResolveCombatGroupDataTable: AssetRegistry subsystem missing"));
        return false;
    }

    UE_LOG(LogTemp, Log,
        TEXT("[CombatGroupSubsystem] Requesting DataTable key: Data.CombatGroupTable"));

    CombatGroupDataTable = AssetRegistry->GetDataTable(TEXT("Data.CombatGroupTable"), true);

    if (!CombatGroupDataTable)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[CombatGroupSubsystem] ResolveCombatGroupDataTable: Data.CombatGroupTable not found"));
        return false;
    }

    UE_LOG(LogTemp, Log,
        TEXT("[CombatGroupSubsystem] ResolveCombatGroupDataTable: %s"),
        *GetNameSafe(CombatGroupDataTable));

    return true;
}

void USSWCombatGroupSubsystem::LoadAll(bool bFull)
{
    TMap<FName,FS_CombatGroup> Rows;FString Error;
    if(!OOBJsonCatalog::LoadDirectory(Rows,SSWSessionCatalog::Root()/TEXT("Campaigns/OOB"),Error))
    {UE_LOG(LogTemp,Error,TEXT("[OOBJson] %s; previous native roster retained"),*Error);return;}
    CombatRosterData.Reset();CombatGroupMapByRow.Reset();CombatGroupRowByName.Reset();CombatGroupRowByKey.Reset();
    CombatGroupRegistry::Clear();
    TArray<FName> Keys;Rows.GetKeys(Keys);Keys.Sort(FNameLexicalLess());
    for(FName Key:Keys)
    {
        auto Group=Rows[Key];if(Group.DisplayName.IsEmpty())Group.DisplayName=Key.ToString();
        for(auto& Unit:Group.Unit)if(Unit.UnitDesign.Equals(TEXT("Blockade Mine"),ESearchCase::IgnoreCase))Unit.UnitDesign=TEXT("BlockadeMine");
        CombatRosterData.Add(Group);CombatGroupMapByRow.Add(Key,Group);
        CombatGroupRowByName.Add(Group.Name.ToLower(),Key);
        CombatGroupRowByKey.Add(FSSWCombatGroupKey(Group.EmpireId,Group.Type,Group.Id),Key);
        CombatGroupRegistry::RegisterGroup(Key,Group);
    }
    BuildIndexes();UE_LOG(LogTemp,Display,TEXT("[OOBJson] Loaded %d groups directly from JSON; no DataTable"),Rows.Num());
}

// -----------------------------------------------------------------------------
// Paths
// -----------------------------------------------------------------------------

void USSWCombatGroupSubsystem::SetProjectPath()
{
    ProjectPath = FPaths::ProjectDir();
    ProjectPath.Append(TEXT("GameData/"));

    UE_LOG(LogTemp, Log, TEXT("Setting Game Data Directory %s"), *ProjectPath);
}

FString USSWCombatGroupSubsystem::GetProjectPath()
{
    return ProjectPath;
}

// -----------------------------------------------------------------------------
// Phase 1 combat-group ingestion
// -----------------------------------------------------------------------------

void USSWCombatGroupSubsystem::InitializeCombatRoster()
{
    UE_LOG(LogTemp, Log, TEXT("USSWCombatGroupSubsystem::InitializeCombatRoster()"));

    if (!ResolveCombatGroupDataTable())
    {
        UE_LOG(LogTemp, Error, TEXT("[CombatGroupSubsystem] InitializeCombatRoster: CombatGroupDataTable unresolved"));
        return;
    }

    const FString JsonDirectory = SSWSessionCatalog::Root()/TEXT("Campaigns/OOB");
    FString Error;
    if (!OOBJsonCatalog::ImportDirectory(*CombatGroupDataTable, JsonDirectory, Error))
        UE_LOG(LogTemp, Error, TEXT("[OOBJson] %s"), *Error);

}


// -----------------------------------------------------------------------------
// Readback
// -----------------------------------------------------------------------------

void USSWCombatGroupSubsystem::ReadCombatRosterData() { LoadAll(false); }

// -----------------------------------------------------------------------------
// Queries
// -----------------------------------------------------------------------------

const FS_CombatGroup* USSWCombatGroupSubsystem::FindCombatGroupByRowName(FName RowName) const
{
    return CombatGroupMapByRow.Find(RowName);
}

const FS_CombatGroup* USSWCombatGroupSubsystem::FindCombatGroupByKey(
    EEMPIRE_NAME EmpireId,
    ECOMBATGROUP_TYPE Type,
    int32 Id) const
{
    const FName* FoundRow =
        CombatGroupRowByKey.Find(FSSWCombatGroupKey(EmpireId, Type, Id));

    return FoundRow ? CombatGroupMapByRow.Find(*FoundRow) : nullptr;
}

const FS_CombatGroup* USSWCombatGroupSubsystem::FindCombatGroupByName(const FString& GroupName) const
{
    const FName* FoundRow = CombatGroupRowByName.Find(GroupName.ToLower());
    return FoundRow ? CombatGroupMapByRow.Find(*FoundRow) : nullptr;
}

// -----------------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------------

void USSWCombatGroupSubsystem::BuildIndexes()
{
    // Keep phase 1 light.
    // Add parent/child indexes here later if needed.
}

void USSWCombatGroupSubsystem::ClearCombatGroupData()
{
    CombatRosterData.Reset();
    CombatGroupMapByRow.Reset();
    CombatGroupRowByName.Reset();
    CombatGroupRowByKey.Reset();
}
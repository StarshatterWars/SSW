/*=============================================================================
    Project:        Starshatter Wars (Unreal Engine Port)
    Studio:         Fractal Dev Studios
    Copyright:      (C) 2025-2026. All Rights Reserved.

    SUBSYSTEM:      Asset Registry
    FILE:           StarshatterAssetRegistrySubsystem.cpp
    AUTHOR:         Carlos Bott

    OVERVIEW
    ========
    UStarshatterAssetRegistrySubsystem

    Centralized runtime asset binding and resolution layer.

    Responsibilities:
      - Read config-backed bindings from UStarshatterAssetRegistrySettings
      - Cache AssetId -> Soft reference mappings in memory
      - Validate required assets during BootAssets()
      - Resolve assets on demand (optional synchronous load)

    NOTES
    =====
    - No hard-coded paths outside of the settings layer.
    - Widget references should use generated class paths (..._C) so they load as UClass.
    - This subsystem owns no gameplay state. It is a pure lookup/resolution service.

=============================================================================*/

#include "StarshatterAssetRegistrySubsystem.h"

#include "StarshatterAssetRegistrySettings.h"

#include "Engine/DataTable.h"
#include "Engine/Texture2D.h"
#include "Blueprint/UserWidget.h"

DEFINE_LOG_CATEGORY(LogStarshatterAssetRegistry);

void UStarshatterAssetRegistrySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    Cache.Reset();
    bReady = false;

    InitRegistry();
    UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Initialize()"));
}

void UStarshatterAssetRegistrySubsystem::Deinitialize()
{
    UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Deinitialize()"));

    Cache.Reset();
    bReady = false;

    Super::Deinitialize();
}

UObject* UStarshatterAssetRegistrySubsystem::GetAsset(FName AssetId, bool bLoadNow)
{
    if (!bReady)
    {
        UE_LOG(LogStarshatterAssetRegistry, Warning,
            TEXT("[ASSETS] GetAsset: Registry not ready (%s) - attempting InitRegistry()"),
            *AssetId.ToString());

        if (!InitRegistry())
        {
            UE_LOG(LogStarshatterAssetRegistry, Error,
                TEXT("[ASSETS] GetAsset: InitRegistry failed; cannot resolve %s"),
                *AssetId.ToString());
            return nullptr;
        }
    }

    const TSoftObjectPtr<UObject>* Found = Cache.Find(AssetId);
    if (!Found)
    {
        UE_LOG(LogStarshatterAssetRegistry, Error,
            TEXT("[ASSETS] GetAsset: Missing AssetId=%s"),
            *AssetId.ToString());
        return nullptr;
    }

    return ResolveSoftObject(*Found, AssetId, bLoadNow);
}

bool UStarshatterAssetRegistrySubsystem::InitRegistry()
{
    Cache.Reset();
    bReady = false;

    const UStarshatterAssetRegistrySettings* Settings = GetDefault<UStarshatterAssetRegistrySettings>();
    if (!Settings)
    {
        UE_LOG(LogStarshatterAssetRegistry, Error, TEXT("[ASSETS] InitRegistry: Settings missing"));
        return false;
    }

    // 1) Copy generic map (AssetId -> SoftObject)
    Cache = Settings->Assets;

    // ------------------------------------------------------------------
    // 2) Inject typed design tables (do not overwrite explicit map entries)
    // ------------------------------------------------------------------

    // Data.WeaponDesignTable
    if (!Cache.Contains(TEXT("Data.WeaponDesignTable")))
    {
        if (!Settings->WeaponDesignTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->WeaponDesignTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.WeaponDesignTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.WeaponDesignTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] WeaponDesignTable is not set in Project Settings"));
        }
    }

    // Data.ShipDesignTable
    if (!Cache.Contains(TEXT("Data.ShipDesignTable")))
    {
        if (!Settings->ShipDesignTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->ShipDesignTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.ShipDesignTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.ShipDesignTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ShipDesignTable is not set in Project Settings"));
        }
    }

    // Data.SystemDesignTable
    if (!Cache.Contains(TEXT("Data.SystemDesignTable")))
    {
        if (!Settings->SystemDesignTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->SystemDesignTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.SystemDesignTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.SystemDesignTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] SystemDesignTable is not set in Project Settings"));
        }
    }

    // Data.CampaignTable
    if (!Cache.Contains(TEXT("Data.CampaignTable")))
    {
        if (!Settings->CampaignTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.CampaignTable"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.CampaignTable -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] CampaignTable is not set in Project Settings"));
        }
    }

    // Data.CampaignActionTable
    if (!Cache.Contains(TEXT("Data.CampaignActionTable")))
    {
        if (!Settings->CampaignActionTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignActionTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.CampaignActionTable"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.CampaignActionTable -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] CampaignActionTable is not set in Project Settings"));
        }
    }
    // Data.CampaignOOBTable
    if (!Cache.Contains(TEXT("Data.CampaignOOBTable")))
    {
        if (!Settings->CampaignOOBTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignOOBTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.CampaignOOBTable"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.CampaignOOBTable -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] CampaignOOBTable is not set in Project Settings"));
        }
    }

    // Data.CombatGroupTable
    if (!Cache.Contains(TEXT("Data.CombatGroupTable")))
    {
        if (!Settings->CombatGroupTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->CombatGroupTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.CombatGroupTable"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.CombatGroupTable -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] CombatGroupTable is not set in Project Settings"));
        }
    }

    // Data.GalaxyMapTable
    if (!Cache.Contains(TEXT("Data.GalaxyMapTable")))
    {
        if (!Settings->GalaxyMapTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->GalaxyMapTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.GalaxyMapTable"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.GalaxyMapTable -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] GalaxyMapTable is not set in Project Settings"));
        }
    }

    // Data.SystemMapTable
    if (!Cache.Contains(TEXT("Data.SystemMapTable")))
    {
        if (!Settings->SystemMapTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->SystemMapTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.SystemMapTable"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.SystemMapTable -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] SystemMapTable is not set in Project Settings"));
        }
    }

    // Data.OrderOfBattleTable
    if (!Cache.Contains(TEXT("Data.OrderOfBattleTable")))
    {
        if (!Settings->OrderOfBattleTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->OrderOfBattleTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.OrderOfBattleTable"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind Data.OrderOfBattleTable -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] OrderOfBattleTable is not set in Project Settings"));
        }
    }

    // Data.RegionsTable
    if (!Cache.Contains(TEXT("Data.RegionsTable")))
    {
        if (!Settings->RegionsDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->RegionsDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.RegionsTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.RegionsTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] RegionsDataTable is not set in Project Settings"));
        }
    }

    // Data.ZonesTable
    if (!Cache.Contains(TEXT("Data.ZonesTable")))
    {
        if (!Settings->ZonesDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->ZonesDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.ZonesTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.ZonesTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ZonesDataTable is not set in Project Settings"));
        }
    }

    // Data.CutsceneDataTable
    if (!Cache.Contains(TEXT("Data.CutsceneTable")))
    {
        if (!Settings->CutsceneDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->CutsceneDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.CutsceneTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.CutsceneTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CutsceneDataTable is not set in Project Settings"));
        }
    }

    // Data.SingleMissionTable
    if (!Cache.Contains(TEXT("Data.SingleMissionTable")))
    {
        if (!Settings->SingleMissionDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->SingleMissionDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.SingleMissionTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.SingleMissionTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] SingleMissioTable is not set in Project Settings"));
        }
    }

    // Data.MultiplayerMissionTable
    if (!Cache.Contains(TEXT("Data.MultiplayerMissionTable")))
    {
        if (!Settings->MultiplayerMissionDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->MultiplayerMissionDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.MultiplayerMissionTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.MultiplayerMissionTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MultiplayerMissionTable is not set in Project Settings"));
        }
    }

    // Data.CustomMissionTable
    if (!Cache.Contains(TEXT("Data.CustomMissionTable")))
    {
        if (!Settings->CustomMissionDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->CustomMissionDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.CustomMissionTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.CustomMissionTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CustomMissionTable is not set in Project Settings"));
        }
    }

    // Data.StoryMissionTable
    if (!Cache.Contains(TEXT("Data.StoryMissionTable")))
    {
        if (!Settings->StoryMissionDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->StoryMissionDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.StoryMissionTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.StoryMissionTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] StoryMissionTable is not set in Project Settings"));
        }
    }

    // Data.Cargoable
    if (!Cache.Contains(TEXT("Data.CargoTable")))
    {
        if (!Settings->CargoDataTable.IsNull())
        {
            const FSoftObjectPath Path = Settings->CargoDataTable.ToSoftObjectPath();
            Cache.Add(TEXT("Data.CargoTable"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log,
                TEXT("[ASSETS] Bind Data.CargoTable -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CargoTable is not set in Project Settings"));
        }
    }

    // ------------------------------------------------------------------
    // 3) Inject typed UI widget classes (do not overwrite explicit map entries)
    //    NOTE: We store them in the generic Cache as UObject soft refs so the
    //    existing GetWidgetClass() path works unchanged.
    // ------------------------------------------------------------------

    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.MenuScreenClass")))
    {
        if (!Settings->MenuScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MenuScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MenuScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MenuScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MenuScreenClass is not set in Project Settings"));
        }
    }

    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.CampaignScreenClass")))
    {
        if (!Settings->CampaignScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CampaignScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CampaignScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CampaignScreenClass is not set in Project Settings"));
        }
    }

    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.CampaignSceneClass")))
    {
        if (!Settings->CampaignSceneClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignSceneClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CampaignSceneClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CampaignScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CampaignScreenClass is not set in Project Settings"));
        }
    }

    // UI.CampaignSelectScreenClass
    if (!Cache.Contains(TEXT("UI.CampaignSelectScreenClass")))
    {
        if (!Settings->CampaignSelectScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignSelectScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CampaignSelectScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CampaignSelectScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CampaignSelectScreenClass is not set in Project Settings"));
        }
    }

    // UI.CampaignSelectScreenClass
    if (!Cache.Contains(TEXT("UI.OperationsScreenClass")))
    {
        if (!Settings->OperationsScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->OperationsScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.OperationsScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.OperationsScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MissionSelectScreenClass is not set in Project Settings"));
        }
    }

    // UI.CampaignSelectScreenClass
    if (!Cache.Contains(TEXT("UI.MissionScreenClass")))
    {
        if (!Settings->MissionScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MissionScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MissionScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MissionScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MissionScreenClass is not set in Project Settings"));
        }
    }
    // UI.CampaignSelectScreenClass
    if (!Cache.Contains(TEXT("UI.MissionSelectScreenClass")))
    {
        if (!Settings->MissionSelectScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MissionSelectScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MissionSelectScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MissionSelectScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MissionSelectScreenClass is not set in Project Settings"));
        }
    }

    // UI.OptionsScreenClass
    if (!Cache.Contains(TEXT("UI.OptionsScreenClass")))
    {
        if (!Settings->OptionsScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->OptionsScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.OptionsScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.OptionsScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] OptionsScreenClass is not set in Project Settings"));
        }
    }

    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.PlayerLogbookScreenClass")))
    {
        if (!Settings->PlayerLogbookScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->PlayerLogbookScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.PlayerLogbookScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.PlayerLogbookScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] PlayerLogbookScreenClass is not set in Project Settings"));
        }
    }
    if (!Cache.Contains(TEXT("UI.PlatformSignInClass")) && !Settings->PlatformSignInScreenClass.IsNull())
    {
        Cache.Add(TEXT("UI.PlatformSignInClass"),
            TSoftObjectPtr<UObject>(Settings->PlatformSignInScreenClass.ToSoftObjectPath()));
    }

    // UI.FirstRunDlgClass (property name: FirstRunScreenClass)
    if (!Cache.Contains(TEXT("UI.FirstTimeDlgClass")))
    {
        if (!Settings->FirstTimeScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->FirstTimeScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.FirstTimeDlgClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.FirstTimeDlgClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] FirstTimeScreenClass is not set in Project Settings"));
        }
    }

    // UI.ExitDlgClass
    if (!Cache.Contains(TEXT("UI.ExitDlgClass")))
    {
        if (!Settings->ExitDlgClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ExitDlgClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ExitDlgClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ExitDlgClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ExitDlgClass is not set in Project Settings"));
        }
    }

    // UI.TacticalPopupClass
    if (!Cache.Contains(TEXT("UI.TacticalPopupClass")))
    {
        if (!Settings->TacticalPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->TacticalPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.TacticalPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.TacticalPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] TacticalPopupClass is not set in Project Settings"));
        }
    }
    // UI.TacRefScreenClass
    if (!Cache.Contains(TEXT("UI.TacRefScreenClass")))
    {
        if (!Settings->TacRefScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->TacRefScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.TacRefScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.TacRefScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] TacRefScreenClass is not set in Project Settings"));
        }
    }

    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.CmdMessageDlgClass")))
    {
        if (!Settings->CmdMessageDialogClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CmdMessageDialogClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CmdMessageDlgClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CmdMessageDlgClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CmdMessageDlgClass is not set in Project Settings"));
        }
    }

    // UI.OptionsScreenClass
    if (!Cache.Contains(TEXT("UI.CampaignLoadClass")))
    {
        if (!Settings->CampaignLoadScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignLoadScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CampaignLoadClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CampaignLoadClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CampaignLoadClass is not set in Project Settings"));
        }
    }


    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.QuitMenuClass")))
    {
        if (!Settings->QuitMenuClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->QuitMenuClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.QuitMenuClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.QuitMenuClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] QuitMenuClass is not set in Project Settings"));
        }
    }

    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.SingleMissionClass")))
    {
        if (!Settings->SingleMissionScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->SingleMissionScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.SingleMissionClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.SingleMissionClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] SingleMissionClass is not set in Project Settings"));
        }
    }

    // UI.MenuScreenClass
    if (!Cache.Contains(TEXT("UI.MultiplayerMissionClass")))
    {
        if (!Settings->MultiplayerMissionScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MultiplayerMissionScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MultiplayerMissionClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MultiplayerMissionClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MultiplayerMissionClass is not set in Project Settings"));
        }
    }

	// UI.OptionsPopupClass
    if (!Cache.Contains(TEXT("UI.OptionsPopupClass")))
    {
        if (!Settings->OptionsPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->OptionsPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.OptionsPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.OptionsPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] OptionsPopupClass is not set in Project Settings"));
        }
    }

    // UI.CargoManifestPopupClass
    if (!Cache.Contains(TEXT("UI.CargoManifestPopupClass")))
    {
        if (!Settings->CargoManifestPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CargoManifestPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CargoManifestPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CargoManifestPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CargoManifestPopupClass is not set in Project Settings"));
        }
    }

    // UI.MarketplacePopupClass
    if (!Cache.Contains(TEXT("UI.MarketplacePopupClass")))
    {
        if (!Settings->MarketplacePopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MarketplacePopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MarketplacePopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MarketplacePopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MarketplacePopupClass is not set in Project Settings"));
        }
    }

    // UI.ProductionPopupClass
    if (!Cache.Contains(TEXT("UI.ProductionPopupClass")))
    {
        if (!Settings->ProductionPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ProductionPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ProductionPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ProductionPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ProductionPopupClass is not set in Project Settings"));
        }
    }

    // UI.ShipStorePopupClass
    if (!Cache.Contains(TEXT("UI.ShipStorePopupClass")))
    {
        if (!Settings->ShipStorePopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ShipStorePopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ShipStorePopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ShipStorePopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ShipStorePopupClass is not set in Project Settings"));
        }
    }

    // UI.ContractsPopupClass
    if (!Cache.Contains(TEXT("UI.ContractsPopupClass")))
    {
        if (!Settings->ContractsPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ContractsPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ContractsPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ContractsPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ContractsPopupClass is not set in Project Settings"));
        }
    }

    if (!Cache.Contains(TEXT("UI.PlayersPopupClass")) && !Settings->PlayersPopupClass.IsNull())
        Cache.Add(TEXT("UI.PlayersPopupClass"), TSoftObjectPtr<UObject>(Settings->PlayersPopupClass.ToSoftObjectPath()));

    // UI.AgentsPopupClass
    if (!Cache.Contains(TEXT("UI.AgentsPopupClass")))
    {
        if (!Settings->AgentsPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->AgentsPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.AgentsPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.AgentsPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] AgentsPopupClass is not set in Project Settings"));
        }
    }

    // UI.PlayersPopupClass
    if (!Cache.Contains(TEXT("UI.PlayersPopupClass")))
    {
        if (!Settings->PlayersPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->PlayersPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.PlayersPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.PlayersPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] PlayersPopupClass is not set in Project Settings"));
        }
    }

    // UI.HangarPopupClass
    if (!Cache.Contains(TEXT("UI.HangarPopupClass")))
    {
        if (!Settings->HangarPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->HangarPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.HangarPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.HangarPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.HangarPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.HangarDlg"))));
        }
    }

    // UI.InsurancePopupClass
    if (!Cache.Contains(TEXT("UI.InsurancePopupClass")))
    {
        if (!Settings->InsurancePopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->InsurancePopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.InsurancePopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.InsurancePopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.InsurancePopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.InsuranceDlg"))));
        }
    }

    // UI.ShipFitPopupClass
    if (!Cache.Contains(TEXT("UI.ShipFitPopupClass")))
    {
        if (!Settings->ShipFitPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ShipFitPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ShipFitPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ShipFitPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.ShipFitPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.ShipFitDlg"))));
        }
    }

    // UI.SkillsPopupClass
    if (!Cache.Contains(TEXT("UI.SkillsPopupClass")))
    {
        if (!Settings->SkillsPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->SkillsPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.SkillsPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.SkillsPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.SkillsPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.SkillsDlg"))));
        }
    }

    // UI.ModEditorClass
    if (!Cache.Contains(TEXT("UI.ModEditorClass")))
    {
        if (!Settings->ModEditorClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ModEditorClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ModEditorClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ModEditorClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.ModEditorClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.ModEditorDlg"))));
        }
    }


    if (!Cache.Contains(TEXT("UI.MiningDronesPopupClass")))
        Cache.Add(TEXT("UI.MiningDronesPopupClass"),TSoftObjectPtr<UObject>(Settings->MiningDronesPopupClass.IsNull()
            ? FSoftObjectPath(TEXT("/Script/StarshatterWars.MiningDronesDlg")) : Settings->MiningDronesPopupClass.ToSoftObjectPath()));
    if (!Cache.Contains(TEXT("UI.GuildsPopupClass")))
        Cache.Add(TEXT("UI.GuildsPopupClass"),TSoftObjectPtr<UObject>(Settings->GuildsPopupClass.IsNull()
            ? FSoftObjectPath(TEXT("/Script/StarshatterWars.GuildsDlg")) : Settings->GuildsPopupClass.ToSoftObjectPath()));

    // UI.TransactionPopupClass
    if (!Cache.Contains(TEXT("UI.TransactionPopupClass")))
    {
        if (!Settings->TransactionPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->TransactionPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.TransactionPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.TransactionPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.TransactionPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.TransactionDlg"))));
        }
    }

    // UI.StationServicesPopupClass
    if (!Cache.Contains(TEXT("UI.StationServicesPopupClass")))
    {
        if (!Settings->StationServicesPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->StationServicesPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.StationServicesPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.StationServicesPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.StationServicesPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.StationServicesDlg"))));
        }
    }

    // UI.ShipSkinPopupClass
    if (!Cache.Contains(TEXT("UI.ShipSkinPopupClass")))
    {
        if (!Settings->ShipSkinPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ShipSkinPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ShipSkinPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ShipSkinPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.ShipSkinPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.ShipSkinDlg"))));
        }
    }

    // UI.OpsSystemMapPopupClass
    if (!Cache.Contains(TEXT("UI.OpsSystemMapPopupClass")))
    {
        if (!Settings->OpsSystemMapPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->OpsSystemMapPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.OpsSystemMapPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.OpsSystemMapPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.OpsSystemMapPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.OpsSystemMapDlg"))));
        }
    }

    // UI.OpsSectorMapPopupClass
    if (!Cache.Contains(TEXT("UI.OpsSectorMapPopupClass")))
    {
        if (!Settings->OpsSectorMapPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->OpsSectorMapPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.OpsSectorMapPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.OpsSectorMapPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.OpsSectorMapPopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.OpsSectorMapDlg"))));
        }
    }

    // UI.OpsPilotSortiePopupClass
    if (!Cache.Contains(TEXT("UI.OpsPilotSortiePopupClass")))
    {
        if (!Settings->OpsPilotSortiePopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->OpsPilotSortiePopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.OpsPilotSortiePopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.OpsPilotSortiePopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            Cache.Add(TEXT("UI.OpsPilotSortiePopupClass"), TSoftObjectPtr<UObject>(
                FSoftObjectPath(TEXT("/Script/StarshatterWars.OpsSortieDlg"))));
        }
    }

    if (!Cache.Contains(TEXT("UI.OpsRegionOOBPopupClass")))
    {
        const FSoftObjectPath Path = Settings->OpsRegionOOBPopupClass.IsNull()
            ? FSoftObjectPath(TEXT("/Script/StarshatterWars.OpsRegionOOBDlg"))
            : Settings->OpsRegionOOBPopupClass.ToSoftObjectPath();
        Cache.Add(TEXT("UI.OpsRegionOOBPopupClass"), TSoftObjectPtr<UObject>(Path));
    }

    if (!Cache.Contains(TEXT("UI.OpsLoadoutPopupClass")))
    {
        const FSoftObjectPath Path = Settings->OpsLoadoutPopupClass.IsNull()
            ? FSoftObjectPath(TEXT("/Script/StarshatterWars.OpsLoadoutDlg"))
            : Settings->OpsLoadoutPopupClass.ToSoftObjectPath();
        Cache.Add(TEXT("UI.OpsLoadoutPopupClass"), TSoftObjectPtr<UObject>(Path));
    }

    if (!Cache.Contains(TEXT("UI.OpsMissionPopupClass")))
    {
        const FSoftObjectPath Path = Settings->OpsMissionPopupClass.IsNull()
            ? FSoftObjectPath(TEXT("/Script/StarshatterWars.OpsMissionDlg"))
            : Settings->OpsMissionPopupClass.ToSoftObjectPath();
        Cache.Add(TEXT("UI.OpsMissionPopupClass"), TSoftObjectPtr<UObject>(Path));
    }

    // UI.CustomMissionScreenClass
    if (!Cache.Contains(TEXT("UI.CustomMissionScreenClass")))
    {
        if (!Settings->CustomMissionScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CustomMissionScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CustomMissionScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CustomMissionScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CustomMissionScreenClass is not set in Project Settings"));
        }
    }

    // UI.CampaignMissionScreenClass
    if (!Cache.Contains(TEXT("UI.CampaignMissionScreenClass")))
    {
        if (!Settings->CampaignMissionScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->CampaignMissionScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.CampaignMissionScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.CampaignMissionScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] CampaignMissionScreenClass is not set in Project Settings"));
        }
    }

    // UI.EngineeringScreenClass
    if (!Cache.Contains(TEXT("UI.EngineeringScreenClass")))
    {
        if (!Settings->EngineeringScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->EngineeringScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.EngineeringScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.EngineeringScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] EngineeringScreenClass is not set in Project Settings"));
        }
    }

    // UI.WeaponsScreenClass
    if (!Cache.Contains(TEXT("UI.WeaponsScreenClass")))
    {
        if (!Settings->WeaponsScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->WeaponsScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.WeaponsScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.WeaponsScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] EngineeringScreenClass is not set in Project Settings"));
        }
    }

    // UI.NavigationScreenClass
    if (!Cache.Contains(TEXT("UI.NavigationScreenClass")))
    {
        if (!Settings->NavigationScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->NavigationScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.NavigationScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.NavigationScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] NavigationScreenClass is not set in Project Settings"));
        }
    }

    // UI.ObjectivesScreenClass
    if (!Cache.Contains(TEXT("UI.ObjectivesScreenClass")))
    {
        if (!Settings->ObjectivesScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ObjectivesScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ObjectivesScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ObjectivesScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ObjectivesScreenClass is not set in Project Settings"));
        }
    }

    // UI.MissionDebriefClass
    if (!Cache.Contains(TEXT("UI.MissionDebriefClass")))
    {
        if (!Settings->MissionDebriefClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MissionDebriefClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MissionDebriefClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MissionDebriefClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MissionDebriefClass is not set in Project Settings"));
        }
    }

    // UI.MissionEditorClass
    if (!Cache.Contains(TEXT("UI.MissionEditorClass")))
    {
        if (!Settings->MissionEditorClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MissionEditorClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MissionEditorClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MissionEditorClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MissionEditorClass is not set in Project Settings"));
        }
    }

    // UI.MissionsPanelClass
    if (!Cache.Contains(TEXT("UI.MissionsPanelClass")))
    {
        if (!Settings->MissionsPanelClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->MissionsPanelClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.MissionsPanelClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.MissionsPanelClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] MissionsPanelClass is not set in Project Settings"));
        }
    }

    // UI.DynamicMissionClass
    if (!Cache.Contains(TEXT("UI.DynamicMissionClass")))
    {
        if (!Settings->DynamicMissionsPanelClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->DynamicMissionsPanelClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.DynamicMissionClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.DynamicMissionClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] DynamicMissionsPanelClass is not set in Project Settings"));
        }
    }

    // UI.FlightOpsScreenClass
    if (!Cache.Contains(TEXT("UI.FlightOpsScreenClass")))
    {
        if (!Settings->FlightOpsScreenClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->FlightOpsScreenClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.FlightOpsScreenClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.FlightOpsScreenClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] FlightOpsScreenClass is not set in Project Settings"));
        }
    }

    // UI.ContactListClass
    if (!Cache.Contains(TEXT("UI.ContactListClass")))
    {
        if (!Settings->ContactListClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->ContactListClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.ContactListClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.ContactListClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] ContactListClass is not set in Project Settings"));
        }
    }

    // UI.AwardPopupClass
    if (!Cache.Contains(TEXT("UI.AwardPopupClass")))
    {
        if (!Settings->AwardPopupClass.IsNull())
        {
            const FSoftObjectPath Path = Settings->AwardPopupClass.ToSoftObjectPath();
            Cache.Add(TEXT("UI.AwardPopupClass"), TSoftObjectPtr<UObject>(Path));

            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.AwardPopupClass -> %s"),
                *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning,
                TEXT("[ASSETS] AwardPopupClass is not set in Project Settings"));
        }
    }
    // ------------------------------------------------------------------
    // 4) Inject typed UI Theme assets (do not overwrite explicit map entries)
    // ------------------------------------------------------------------

    if (!Cache.Contains(TEXT("UI.Theme.MenuButton.Normal")))
    {
        if (!Settings->MenuButton_Normal.IsNull())
        {
            const FSoftObjectPath Path = Settings->MenuButton_Normal.ToSoftObjectPath();
            Cache.Add(TEXT("UI.Theme.MenuButton.Normal"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.Theme.MenuButton.Normal -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] MenuButton_Normal is not set in Project Settings"));
        }
    }

    if (!Cache.Contains(TEXT("UI.Theme.MenuButton.Hover")))
    {
        if (!Settings->MenuButton_Hover.IsNull())
        {
            const FSoftObjectPath Path = Settings->MenuButton_Hover.ToSoftObjectPath();
            Cache.Add(TEXT("UI.Theme.MenuButton.Hover"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.Theme.MenuButton.Hover -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] MenuButton_Hover is not set in Project Settings"));
        }
    }

    if (!Cache.Contains(TEXT("UI.Theme.MenuButton.Pressed")))
    {
        if (!Settings->MenuButton_Pressed.IsNull())
        {
            const FSoftObjectPath Path = Settings->MenuButton_Pressed.ToSoftObjectPath();
            Cache.Add(TEXT("UI.Theme.MenuButton.Pressed"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.Theme.MenuButton.Pressed -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] MenuButton_Pressed is not set in Project Settings"));
        }
    }

    if (!Cache.Contains(TEXT("UI.Theme.MenuButton.Disabled")))
    {
        if (!Settings->MenuButton_Disabled.IsNull())
        {
            const FSoftObjectPath Path = Settings->MenuButton_Disabled.ToSoftObjectPath();
            Cache.Add(TEXT("UI.Theme.MenuButton.Disabled"), TSoftObjectPtr<UObject>(Path));
            UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] Bind UI.Theme.MenuButton.Disabled -> %s"), *Path.ToString());
        }
        else
        {
            UE_LOG(LogStarshatterAssetRegistry, Warning, TEXT("[ASSETS] MenuButton_Disabled is not set in Project Settings"));
        }
    }

    UE_LOG(LogStarshatterAssetRegistry, Log, TEXT("[ASSETS] InitRegistry: Loaded %d entries"), Cache.Num());

    bReady = true;
    return true;
}

bool UStarshatterAssetRegistrySubsystem::ValidateRequired(const TArray<FName>& RequiredIds, bool bLoadNow)
{
    if (!bReady)
    {
        UE_LOG(LogStarshatterAssetRegistry, Error, TEXT("[ASSETS] ValidateRequired: Registry not ready"));
        return false;
    }

    const UStarshatterAssetRegistrySettings* Settings = GetDefault<UStarshatterAssetRegistrySettings>();
    const bool bFailHard = Settings ? Settings->bFailOnMissingRequired : true;

    bool bAllOk = true;

    for (const FName& Id : RequiredIds)
    {
        const TSoftObjectPtr<UObject>* Found = Cache.Find(Id);
        if (!Found)
        {
            UE_LOG(LogStarshatterAssetRegistry, Error, TEXT("[ASSETS] Missing required AssetId: %s"), *Id.ToString());
            bAllOk = false;
            if (bFailHard)
                return false;
            continue;
        }

        if (bLoadNow)
        {
            UObject* Obj = ResolveSoftObject(*Found, Id, true);
            if (!Obj)
            {
                UE_LOG(LogStarshatterAssetRegistry, Error, TEXT("[ASSETS] Failed to load required AssetId: %s"), *Id.ToString());
                bAllOk = false;
                if (bFailHard)
                    return false;
            }
        }
    }

    return bAllOk;
}

UObject* UStarshatterAssetRegistrySubsystem::ResolveSoftObject(const TSoftObjectPtr<UObject>& SoftPtr, FName AssetId, bool bLoadNow)
{
    if (SoftPtr.IsNull())
    {
        UE_LOG(LogStarshatterAssetRegistry, Error, TEXT("[ASSETS] ResolveSoftObject: Null soft reference for %s"),
            *AssetId.ToString());
        return nullptr;
    }

    if (bLoadNow)
    {
        UObject* Loaded = SoftPtr.LoadSynchronous();
        if (!Loaded)
        {
            UE_LOG(LogStarshatterAssetRegistry, Error, TEXT("[ASSETS] ResolveSoftObject: Load failed for %s (%s)"),
                *AssetId.ToString(), *SoftPtr.ToSoftObjectPath().ToString());
        }
        return Loaded;
    }

    return SoftPtr.Get();
}

UDataTable* UStarshatterAssetRegistrySubsystem::GetDataTable(FName AssetId, bool bLoadNow)
{
    return Cast<UDataTable>(GetAsset(AssetId, bLoadNow));
}

TSubclassOf<UUserWidget> UStarshatterAssetRegistrySubsystem::GetWidgetClass(FName AssetId, bool bLoadNow)
{
    UObject* Obj = GetAsset(AssetId, bLoadNow);
    if (!Obj)
        return nullptr;

    UClass* AsClass = Cast<UClass>(Obj);
    if (!AsClass)
    {
        UE_LOG(LogStarshatterAssetRegistry, Error,
            TEXT("[ASSETS] GetWidgetClass: %s resolved to object '%s' of type '%s'. Bind the generated class (..._C)."),
            *AssetId.ToString(),
            *GetNameSafe(Obj),
            Obj ? *Obj->GetClass()->GetName() : TEXT("NULL"));
        return nullptr;
    }

    if (!AsClass->IsChildOf(UUserWidget::StaticClass()))
    {
        UE_LOG(LogStarshatterAssetRegistry, Error,
            TEXT("[ASSETS] GetWidgetClass: %s is not a UUserWidget subclass (%s)"),
            *AssetId.ToString(), *AsClass->GetName());
        return nullptr;
    }

    return AsClass;
}

UTexture2D* UStarshatterAssetRegistrySubsystem::GetTexture2D(FName AssetId, bool bLoadNow)
{
    return Cast<UTexture2D>(GetAsset(AssetId, bLoadNow));
}

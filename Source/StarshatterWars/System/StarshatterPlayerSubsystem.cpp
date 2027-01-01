#include "StarshatterPlayerSubsystem.h"
#include "TrainingCompletion.h"
#include "../Actors/OrionArmorVariants.h"
#include "GuildCareerProgression.h"
#include "StarterCraftOwnership.h"
#include "LocalGameStateSubsystem.h"
#include "EconomyOwnership.h"
#include "PlayerCharacter.h"
#include "PlayerProgressSaveTransaction.h"
#include "OwnedHullCondition.h"
#include "TransactionAI.h"
#include "SSWGameInstance.h"
#include "../StarshatterWarsCharacter.h"
#include "../Actors/OrionShipActor.h"
#include "Ship.h"
#include "Sim.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogStarshatterPlayerSubsystem, Log, All);

namespace
{
    void CaptureOrionWalkPosition(UGameInstance* Game, FS_PlayerGameInfo& Profile)
    {
        if (!Game || !Game->GetWorld() || Game->GetWorld()->GetNetMode() != NM_Standalone)
            return;
        const APlayerController* Controller = Game->GetFirstLocalPlayerController();
        const auto* Pilot = Controller ? Cast<AStarshatterWarsCharacter>(Controller->GetPawn()) : nullptr;
        if (!Pilot || !Pilot->ActorHasTag(TEXT("OrionReadyingPawn"))
            || !Pilot->GetActivePoseAction().IsNone() || !Pilot->GetCharacterMovement()->IsMovingOnGround())
            return;

        Sim* Simulation = Sim::GetSim();
        const Ship* Fighter = Simulation ? Simulation->GetPlayerShip() : nullptr;
        const Ship* Carrier = Fighter ? Fighter->GetCarrier() : nullptr;
        const auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
        const auto* Base = Cast<UPrimitiveComponent>(Pilot->GetMovementBaseObject());
        // A stopped lift still moves between decks. Save only while standing on the carrier's fixed geometry.
        if (!Orion || !Base || !Orion->IsFixedWalkSurface(Base->GetOwner()))
            return;

        const FTransform ShipTransform = Orion->GetActorTransform();
        Profile.OrionSavedWalkShip = FName(UTF8_TO_TCHAR(Carrier->GetObserverName()));
        Profile.OrionSavedWalkPosition = ShipTransform.InverseTransformPositionNoScale(Pilot->GetActorLocation());
        Profile.OrionSavedWalkFacing = ShipTransform.InverseTransformRotation(Controller->GetControlRotation().Quaternion()).Rotator();
    }

    class FPlayerSlotIO final : public IPlayerProgressSlotIO
    {
    public:
        explicit FPlayerSlotIO(int32 InUser) : User(InUser) {}
        bool Exists(const FString& Slot) override { return UGameplayStatics::DoesSaveGameExist(Slot, User); }
        bool Read(const FString& Slot, TArray<uint8>& Data) override { return UGameplayStatics::LoadDataFromSlot(Data, Slot, User); }
        bool Write(const FString& Slot, const TArray<uint8>& Data) override { return UGameplayStatics::SaveDataToSlot(Data, Slot, User); }
        bool Remove(const FString& Slot) override { return UGameplayStatics::DeleteGameInSlot(Slot, User); }
    private:
        int32 User;
    };

    void FillDefaultChatMacros(FS_PlayerGameInfo& Pilot)
    {
        const TCHAR* const Defaults[] = {
            TEXT("Check six."),
            TEXT("Break now, if you can."),
            TEXT("You're in my sights."),
            TEXT("Good lock. Let's see you hold it."),
            TEXT("Nice pass. Come around again."),
            TEXT("Where's your wingman?"),
            TEXT("Tell control you're coming home early."),
            TEXT("I've got the next pass."),
            TEXT("Last chance to punch out."),
            TEXT("Good fight, pilot.")
        };
        Pilot.ChatMacros.SetNum(UE_ARRAY_COUNT(Defaults));
        for (int32 Index = 0; Index < Pilot.ChatMacros.Num(); ++Index)
        {
            if (Pilot.ChatMacros[Index].IsEmpty()) Pilot.ChatMacros[Index] = Defaults[Index];
        }
    }
}

void UStarshatterPlayerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    bLoaded = false;
    bDirty = false;
    bHadExistingSave = false;

    PlayerInfo = FS_PlayerGameInfo();
    OrionArmorVariants::IssueUniforms(PlayerInfo);
    FillDefaultChatMacros(PlayerInfo);

    UE_LOG(LogStarshatterPlayerSubsystem, Log, TEXT("[PlayerSubsystem] Initialize. Slot=%s UserIndex=%d"),
        *SlotName, UserIndex);
}

void UStarshatterPlayerSubsystem::Deinitialize()
{
    UE_LOG(LogStarshatterPlayerSubsystem, Log, TEXT("[PlayerSubsystem] Deinitialize."));
    Super::Deinitialize();
}

void UStarshatterPlayerSubsystem::SetSaveSlot(const FString& InSlotName, int32 InUserIndex)
{
    SlotName = InSlotName;
    UserIndex = InUserIndex;

    UE_LOG(LogStarshatterPlayerSubsystem, Log, TEXT("[PlayerSubsystem] SetSaveSlot. Slot=%s UserIndex=%d"),
        *SlotName, UserIndex);
}

bool UStarshatterPlayerSubsystem::LoadFromBoot()
{
    const bool bOk = LoadPlayer();
    OnPlayerSaveLoaded.Broadcast(bOk);
    return bOk;
}

bool UStarshatterPlayerSubsystem::DoesSaveExistNow() const
{
    return UGameplayStatics::DoesSaveGameExist(SlotName, UserIndex);
}

void UStarshatterPlayerSubsystem::ResetToDefaults()
{
    PlayerInfo = FS_PlayerGameInfo();
    OrionArmorVariants::IssueUniforms(PlayerInfo);
    // Only explicit creation/reset of a new career receives the starting allowance.
    // Loading a profile and migrating an old insurance balance never top up funds.
    auto& Economy=PlayerInfo.Economy;
    Economy.bLegacyWalletMigrated=true;
    TransactionAI::ReconcileExternalBalance(Economy,FEconomyLedger::Pilot(),5000,
        TEXT("Career starting allowance"),TEXT("Career office"),EWalletTransactionCategory::OpeningBalance);
    Economy.InitializedMarkets.Add(TEXT("Career starting grant"));
    if (auto* Game = Cast<USSWGameInstance>(GetGameInstance())) Game->GetPersistentTrainingAgent().RestoreJournal(TEXT(""));
    FillDefaultChatMacros(PlayerInfo);
    PlayerInfo.CreateTime = FDateTime::UtcNow().ToUnixTimestamp();
    bDirty = true;

    UE_LOG(LogStarshatterPlayerSubsystem, Log, TEXT("[PlayerSubsystem] ResetToDefaults (in-memory only)."));
}

const FS_PlayerGameInfo& UStarshatterPlayerSubsystem::GetPlayerInfo() const
{
    return PlayerInfo;
}

FS_PlayerGameInfo& UStarshatterPlayerSubsystem::GetMutablePlayerInfo()
{
    bDirty = true;
    return PlayerInfo;
}

FEconomyState& UStarshatterPlayerSubsystem::GetEconomy()
{
    auto& State = GetMutablePlayerInfo().Economy;
    if (!State.bLegacyWalletMigrated)
    {
        const int64 Existing=FMath::Max(0LL,State.Wallets.FindRef(FEconomyLedger::Pilot()));
        TransactionAI::ReconcileExternalBalance(State,FEconomyLedger::Pilot(),Existing+FMath::Min(MAX_int64-Existing,FMath::Max(0LL,PlayerInfo.InsuranceCredits)),
            TEXT("Opening career balance"),TEXT("Legacy career balance"),EWalletTransactionCategory::OpeningBalance);
        PlayerInfo.InsuranceCredits = 0;
        State.bLegacyWalletMigrated = true;
    }
    return State;
}

bool UStarshatterPlayerSubsystem::RecoverPlayerProgress() const
{
    FPlayerSlotIO IO(UserIndex);
    if (PlayerProgressSaveTransaction::Recover(IO, SlotName)) return true;
    UE_LOG(LogStarshatterPlayerSubsystem, Error, TEXT("Player progress recovery pending or invalid; load/save blocked. Slot=%s"), *SlotName);
    return false;
}

bool UStarshatterPlayerSubsystem::LoadPlayer()
{
    if (!RecoverPlayerProgress()) { bLoaded = false; return false; }
    bHadExistingSave = UGameplayStatics::DoesSaveGameExist(SlotName, UserIndex);

    UE_LOG(LogStarshatterPlayerSubsystem, Log, TEXT("[PlayerSubsystem] LoadPlayer. Slot=%s UserIndex=%d Exists=%s"),
        *SlotName, UserIndex, bHadExistingSave ? TEXT("YES") : TEXT("NO"));

    if (bHadExistingSave)
    {
        FS_PlayerGameInfo LoadedPlayerInfo;
        int32 LoadedSaveVersion = 0;

        if (!LoadGameInternal(SlotName, UserIndex, LoadedPlayerInfo, LoadedSaveVersion))
        {
            UE_LOG(LogStarshatterPlayerSubsystem, Error,
                TEXT("[PlayerSubsystem] LoadGameInternal FAILED. Slot=%s UserIndex=%d"),
                *SlotName, UserIndex);

            bLoaded = false;
            return false;
        }

        if (LoadedSaveVersion < CURRENT_SAVE_VERSION)
        {
            UE_LOG(LogStarshatterPlayerSubsystem, Warning,
                TEXT("[PlayerSubsystem] Migrating save from v%d to v%d..."),
                LoadedSaveVersion, CURRENT_SAVE_VERSION);

            if (!MigratePlayerSave(LoadedSaveVersion, CURRENT_SAVE_VERSION, LoadedPlayerInfo))
            {
                UE_LOG(LogStarshatterPlayerSubsystem, Error,
                    TEXT("[PlayerSubsystem] Migration FAILED. From=%d To=%d"),
                    LoadedSaveVersion, CURRENT_SAVE_VERSION);

                bLoaded = false;
                return false;
            }

            PlayerInfo = LoadedPlayerInfo;
            bLoaded = true;
            bDirty = true;

            const bool bRepaired = SavePlayer(true);

            UE_LOG(LogStarshatterPlayerSubsystem, Log,
                TEXT("[PlayerSubsystem] Migration complete. Slot repaired=%s"),
                bRepaired ? TEXT("YES") : TEXT("NO"));
        }
        else
        {
            PlayerInfo = LoadedPlayerInfo;
            bLoaded = true;
            bDirty = false;
        }

        if(auto* State=GetGameInstance()->GetSubsystem<ULocalGameStateSubsystem>())State->RestoreAccount(PlayerInfo,GetActiveSavedPlayerSlot().IsEmpty()?GetSlotName():GetActiveSavedPlayerSlot());
        if(TrainingCompletion::Normalize(PlayerInfo))bDirty=true;
    if(StarterCraftOwnership::Normalize(PlayerInfo))bDirty=true;
    if(OrionArmorVariants::IssueUniforms(PlayerInfo))bDirty=true;
        if (auto* Game = Cast<USSWGameInstance>(GetGameInstance())) Game->GetPersistentTrainingAgent().RestoreJournal(PlayerInfo.AgentJournalJson);
        PlayerCharacter::Initialize();
        PlayerCharacter::SetWorldContext(GetGameInstance());
        PlayerCharacter::GetCurrentPlayer()->FromPlayerInfo(PlayerInfo);

        UE_LOG(LogStarshatterPlayerSubsystem, Log,
            TEXT("[PlayerSubsystem] Player loaded: Name='%s' Callsign='%s' Empire=%d Rank=%d (SaveVersion=%d)"),
            *PlayerInfo.Name, *PlayerInfo.Callsign, PlayerInfo.Empire, PlayerInfo.Rank, LoadedSaveVersion);

        return true;
    }

    // No save exists: keep defaults; FirstRun expected to write
    FillDefaultChatMacros(PlayerInfo);
    bLoaded = true;
    bDirty = true;

    UE_LOG(LogStarshatterPlayerSubsystem, Log,
        TEXT("[PlayerSubsystem] No player save found. FirstRun required. Slot=%s UserIndex=%d"),
        *SlotName, UserIndex);

    return true;
}

bool UStarshatterPlayerSubsystem::SavePlayer(bool bForce)
{
    if (!RecoverPlayerProgress()) return false;
    if(TrainingCompletion::Normalize(PlayerInfo))bDirty=true;
    if(StarterCraftOwnership::Normalize(PlayerInfo))bDirty=true;
    if(OrionArmorVariants::IssueUniforms(PlayerInfo))bDirty=true;
    if (auto* Game = Cast<USSWGameInstance>(GetGameInstance())) PlayerInfo.AgentJournalJson = Game->GetPersistentTrainingAgent().SaveJournal();
    if (!bForce && !bDirty)
        return true;

    CaptureOrionWalkPosition(GetGameInstance(), PlayerInfo);
    auto CandidateInfo=PlayerInfo;CandidateInfo.LocalStateRevision=FMath::Min(PlayerInfo.LocalStateRevision,MAX_int64-1)+1;
    const bool bOk = SaveGameInternal(SlotName, UserIndex, CandidateInfo, CURRENT_SAVE_VERSION);
    if (bOk)
    {
        PlayerInfo.LocalStateRevision=CandidateInfo.LocalStateRevision;
        bHadExistingSave = true;
        bLoaded = true;
        bDirty = false;

        UE_LOG(LogStarshatterPlayerSubsystem, Log,
            TEXT("[PlayerSubsystem] SavePlayer OK. Slot=%s UserIndex=%d Version=%d Name='%s' Callsign='%s'"),
            *SlotName, UserIndex, CURRENT_SAVE_VERSION, *PlayerInfo.Name, *PlayerInfo.Callsign);
    }
    else
    {
        UE_LOG(LogStarshatterPlayerSubsystem, Error,
            TEXT("[PlayerSubsystem] SavePlayer FAILED. Slot=%s UserIndex=%d Version=%d"),
            *SlotName, UserIndex, CURRENT_SAVE_VERSION);
    }

    return bOk;
}

bool UStarshatterPlayerSubsystem::SaveActivePlayerProgressWithGuildExperience(EGuildCareer Career, int32 Experience)
{
    const auto Before = GetPlayerInfo().Guilds.CareerExperience;
    const bool bAwarded = HasLoaded() && GuildCareerProgression::Award(GetMutablePlayerInfo(), Career, Experience);
    if (SaveActivePlayerProgress())
        return true;
    if (bAwarded)
        GetMutablePlayerInfo().Guilds.CareerExperience = Before;
    return false;
}

bool UStarshatterPlayerSubsystem::SaveActivePlayerProgress()
{
    if (!RecoverPlayerProgress()) return false;
    if(TrainingCompletion::Normalize(PlayerInfo))bDirty=true;
    if(StarterCraftOwnership::Normalize(PlayerInfo))bDirty=true;
    if(OrionArmorVariants::IssueUniforms(PlayerInfo))bDirty=true;
    FOwnedHullCondition::CaptureActive(PlayerInfo);
    CaptureOrionWalkPosition(GetGameInstance(), PlayerInfo);
    // Preserve ownership: autosave only the active mutable profile, never SV_ snapshots.
    auto* Index = ReadPlayerIndex(false);
    if (!Index) return false;
    const FString ActiveSlot = Index->ActiveSlot;
    if (ActiveSlot.IsEmpty() || (ActiveSlot.StartsWith(TEXT("SV_")) && IsManagedPlayerSlot(ActiveSlot)))
        return SavePlayer(true);
    if (!PlayerProgressSaveTransaction::IsMutableProfile(SlotName, ActiveSlot) ||
        !Index->Players.ContainsByPredicate([&](const auto& Entry) { return Entry.Slot == ActiveSlot; })) return false;
    if (auto* Game = Cast<USSWGameInstance>(GetGameInstance())) PlayerInfo.AgentJournalJson = Game->GetPersistentTrainingAgent().SaveJournal();
    auto* Save = NewObject<UPlayerSaveGame>();
    Save->SaveVersion = CURRENT_SAVE_VERSION;
    Save->PlayerInfo = PlayerInfo;
    SSWEconomyOwnership::RemoveRemoteSnapshot(Save->PlayerInfo.Economy);
    if(!Save->PlayerInfo.Economy.NpcAuthorityWorldId.IsEmpty()) Save->PlayerInfo.Traffic={};
    Save->PlayerInfo.LocalStateRevision=FMath::Min(PlayerInfo.LocalStateRevision,MAX_int64-1)+1;
    TArray<uint8> Candidate;
    if (!UGameplayStatics::SaveGameToMemory(Save, Candidate)) return false;
    FPlayerSlotIO IO(UserIndex);
    if (!PlayerProgressSaveTransaction::Save(IO, SlotName, ActiveSlot, Candidate))
    {
        bDirty = true;
        return false;
    }
    PlayerInfo.LocalStateRevision=Save->PlayerInfo.LocalStateRevision;
    bHadExistingSave = true;
    bLoaded = true;
    bDirty = false;
    return true;
}

bool UStarshatterPlayerSubsystem::SaveGameInternal(
    const FString& InSlotName, int32 InUserIndex,
    const FS_PlayerGameInfo& InPlayerData, int32 InSaveVersion)
{
    UPlayerSaveGame* SaveObject =
        Cast<UPlayerSaveGame>(UGameplayStatics::CreateSaveGameObject(UPlayerSaveGame::StaticClass()));

    if (!SaveObject)
    {
        UE_LOG(LogStarshatterPlayerSubsystem, Error,
            TEXT("[PlayerSubsystem] CreateSaveGameObject FAILED. Slot=%s UserIndex=%d"),
            *InSlotName, InUserIndex);
        return false;
    }

    if (&InPlayerData == &PlayerInfo) FOwnedHullCondition::CaptureActive(PlayerInfo);
    SaveObject->SaveVersion = InSaveVersion;
    SaveObject->PlayerInfo = InPlayerData;
    SSWEconomyOwnership::RemoveRemoteSnapshot(SaveObject->PlayerInfo.Economy);
    if(!SaveObject->PlayerInfo.Economy.NpcAuthorityWorldId.IsEmpty()) SaveObject->PlayerInfo.Traffic={};
    if (&InPlayerData == &PlayerInfo)
        if (const auto* Game = Cast<USSWGameInstance>(GetGameInstance()))
            SaveObject->PlayerInfo.AgentJournalJson = const_cast<USSWGameInstance*>(Game)->GetPersistentTrainingAgent().SaveJournal();

    const bool bOk = UGameplayStatics::SaveGameToSlot(SaveObject, InSlotName, InUserIndex);
    if (!bOk)
    {
        UE_LOG(LogStarshatterPlayerSubsystem, Error,
            TEXT("[PlayerSubsystem] SaveGameToSlot FAILED. Slot=%s UserIndex=%d"),
            *InSlotName, InUserIndex);
    }

    return bOk;
}

bool UStarshatterPlayerSubsystem::LoadGameInternal(
    const FString& InSlotName, int32 InUserIndex,
    FS_PlayerGameInfo& OutPlayerData, int32& OutSaveVersion)
{
    USaveGame* LoadedSaveGameBase = UGameplayStatics::LoadGameFromSlot(InSlotName, InUserIndex);
    UPlayerSaveGame* LoadedSaveObject = Cast<UPlayerSaveGame>(LoadedSaveGameBase);

    if (!LoadedSaveObject)
    {
        UE_LOG(LogStarshatterPlayerSubsystem, Error,
            TEXT("[PlayerSubsystem] LoadGameFromSlot returned null or wrong class. Slot=%s UserIndex=%d"),
            *InSlotName, InUserIndex);
        return false;
    }

    OutSaveVersion = LoadedSaveObject->SaveVersion;
    OutPlayerData = LoadedSaveObject->PlayerInfo;
    return true;
}

bool UStarshatterPlayerSubsystem::MigratePlayerSave(
    int32 FromVersion, int32 ToVersion, FS_PlayerGameInfo& InOutPlayerInfo)
{
    if (FromVersion <= 0)
        FromVersion = 1;

    while (FromVersion < ToVersion)
    {
        switch (FromVersion)
        {
        case 1:
            FillDefaultChatMacros(InOutPlayerInfo);
            FromVersion = 2;
            break;

        default:
            UE_LOG(LogStarshatterPlayerSubsystem, Error,
                TEXT("[PlayerSubsystem] No migration path from v%d to v%d."),
                FromVersion, ToVersion);
            return false;
        }
    }

    return true;
}

void UStarshatterPlayerSubsystem::DebugDump(const FString& Tag) const
{
    UE_LOG(LogStarshatterPlayerSubsystem, Warning,
        TEXT("[PlayerSubsystem][DUMP]%s Slot='%s' User=%d Loaded=%s Dirty=%s HadSaveOnLoad=%s ExistsNow=%s  Name='%s' Callsign='%s' Empire=%d Rank=%d CreateTime=%lld"),
        *Tag,
        *SlotName,
        UserIndex,
        bLoaded ? TEXT("YES") : TEXT("NO"),
        bDirty ? TEXT("YES") : TEXT("NO"),
        bHadExistingSave ? TEXT("YES") : TEXT("NO"),
        UGameplayStatics::DoesSaveGameExist(SlotName, UserIndex) ? TEXT("YES") : TEXT("NO"),
        *PlayerInfo.Name,
        *PlayerInfo.Callsign,
        PlayerInfo.Empire,
        PlayerInfo.Rank,
        (long long)PlayerInfo.CreateTime);
}

bool UStarshatterPlayerSubsystem::IsManagedPlayerSlot(const FString& SavedSlot) const
{
    const FString Prefix=SlotName+TEXT("_Profile_");
    if (SavedSlot.StartsWith(TEXT("SV_"), ESearchCase::CaseSensitive))
    {
        const FString Timestamp = SavedSlot.Mid(3);
        if (Timestamp.Len() != 17) return false;
        for (TCHAR Character : Timestamp)
            if (Character < '0' || Character > '9') return false;
        return true;
    }
    if(!SavedSlot.StartsWith(Prefix)) return false;
    FGuid Id;return FGuid::ParseExact(SavedSlot.Mid(Prefix.Len()),EGuidFormats::Digits,Id);
}
UPlayerSaveIndexGame* UStarshatterPlayerSubsystem::ReadPlayerIndex(bool bImportLegacy) const
{
    if(UGameplayStatics::DoesSaveGameExist(GetPlayerIndexSlot(),UserIndex))
    {
        auto* Index=Cast<UPlayerSaveIndexGame>(UGameplayStatics::LoadGameFromSlot(GetPlayerIndexSlot(),UserIndex));
        // A damaged or newer index must never be overwritten with an empty list.
        return Index && Index->Version==1?Index:nullptr;
    }
    auto* Index=NewObject<UPlayerSaveIndexGame>();
    if(bImportLegacy && UGameplayStatics::DoesSaveGameExist(SlotName,UserIndex))
    {
        auto* Legacy=Cast<UPlayerSaveGame>(UGameplayStatics::LoadGameFromSlot(SlotName,UserIndex));
        if(!Legacy || Legacy->SaveVersion>CURRENT_SAVE_VERSION) return nullptr;
        FPlayerSaveSlotInfo Entry;
        Entry.Slot=SlotName+TEXT("_Profile_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
        Entry.DisplayName=Legacy->PlayerInfo.Name.IsEmpty()?TEXT("Pilot"):Legacy->PlayerInfo.Name;
        Entry.SavedAt=FDateTime::UtcNow();Index->Players.Add(Entry);Index->ActiveSlot=Entry.Slot;
        // Import as a separate named save. The existing authoritative save is preserved.
        SSWEconomyOwnership::RemoveRemoteSnapshot(Legacy->PlayerInfo.Economy);
        if(!Legacy->PlayerInfo.Economy.NpcAuthorityWorldId.IsEmpty()) Legacy->PlayerInfo.Traffic={};
        if(!UGameplayStatics::SaveGameToSlot(Legacy,Entry.Slot,UserIndex)) return nullptr;
        if(!WritePlayerIndex(Index)) {UGameplayStatics::DeleteGameInSlot(Entry.Slot,UserIndex);return nullptr;}
    }
    return Index;
}
bool UStarshatterPlayerSubsystem::WritePlayerIndex(UPlayerSaveIndexGame* Index) const
{
    return Index && UGameplayStatics::SaveGameToSlot(Index,GetPlayerIndexSlot(),UserIndex);
}
TArray<FPlayerSaveSlotInfo> UStarshatterPlayerSubsystem::GetSavedPlayers() const
{
    if (!RecoverPlayerProgress()) return {};
    if(auto* Index=ReadPlayerIndex(true)) return Index->Players;
    return {};
}
FString UStarshatterPlayerSubsystem::GetActiveSavedPlayerSlot() const
{
    if (!RecoverPlayerProgress()) return FString();
    if(auto* Index=ReadPlayerIndex(false)) return Index->ActiveSlot;
    return FString();
}
bool UStarshatterPlayerSubsystem::SavePlayerAs(const FString& DisplayName,const FString& ExistingSlot, bool bTimestampedSnapshot)
{
    if (!RecoverPlayerProgress()) return false;
    const FString Name=DisplayName.TrimStartAndEnd();if(Name.IsEmpty()) return false;
    auto* Index=ReadPlayerIndex(false);if(!Index) return false;
    int32 Position=INDEX_NONE;
    if(!bTimestampedSnapshot && !ExistingSlot.IsEmpty())
    {
        if(!IsManagedPlayerSlot(ExistingSlot)) return false;
        Position=Index->Players.IndexOfByPredicate([&](const auto& Entry){return Entry.Slot==ExistingSlot;});
        if(Position==INDEX_NONE) return false;
    }
    for(int32 I=0;I<Index->Players.Num();++I)
        if(!bTimestampedSnapshot && I!=Position && Index->Players[I].DisplayName.Equals(Name,ESearchCase::IgnoreCase)) return false;
    if(!SavePlayer(true)) return false;
    const bool bNew=Position==INDEX_NONE;
    FPlayerSaveSlotInfo Entry=bNew?FPlayerSaveSlotInfo():Index->Players[Position];
    Entry.DisplayName = Name;
    Entry.SavedAt = FDateTime::UtcNow();
    if (bTimestampedSnapshot)
    {
        FDateTime SlotTime = Entry.SavedAt;
        for (;;)
        {
            Entry.Slot = FString::Printf(TEXT("SV_%s%03d"),
                *SlotTime.ToString(TEXT("%Y%m%d%H%M%S")), SlotTime.GetMillisecond());
            if (!UGameplayStatics::DoesSaveGameExist(Entry.Slot, UserIndex))
                break;
            SlotTime += FTimespan::FromMilliseconds(1);
        }
    }
    else if (bNew)
    {
        Entry.Slot = SlotName + TEXT("_Profile_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    }
    if(!SaveGameInternal(Entry.Slot,UserIndex,PlayerInfo,CURRENT_SAVE_VERSION)) return false;
    if(bNew) Index->Players.Add(Entry);else Index->Players[Position]=Entry;
    Index->ActiveSlot=Entry.Slot;
    if(!WritePlayerIndex(Index))
    {
        if(bNew) UGameplayStatics::DeleteGameInSlot(Entry.Slot,UserIndex);
        return false;
    }
    return true;
}
bool UStarshatterPlayerSubsystem::LoadSavedPlayer(const FString& SavedSlot)
{
    if (!RecoverPlayerProgress()) return false;
    auto* Index=ReadPlayerIndex(false);
    if(!Index || !IsManagedPlayerSlot(SavedSlot) || !Index->Players.ContainsByPredicate([&](const auto& Entry){return Entry.Slot==SavedSlot;})) return false;
    FS_PlayerGameInfo Loaded;int32 Version=0;
    if(!LoadGameInternal(SavedSlot,UserIndex,Loaded,Version) || Version>CURRENT_SAVE_VERSION) return false;
    if(Version<CURRENT_SAVE_VERSION && !MigratePlayerSave(Version,CURRENT_SAVE_VERSION,Loaded)) return false;
    // Commit only a successfully decoded profile. A missing/corrupt selection leaves the pilot intact.
    if(!SaveGameInternal(SlotName,UserIndex,Loaded,CURRENT_SAVE_VERSION)) return false;
    PlayerInfo=MoveTemp(Loaded);bLoaded=true;bDirty=false;bHadExistingSave=true;
    if(PlayerProgressSaveTransaction::IsMutableProfile(SlotName,SavedSlot))if(auto* State=GetGameInstance()->GetSubsystem<ULocalGameStateSubsystem>())State->RestoreAccount(PlayerInfo,SavedSlot);
    if(TrainingCompletion::Normalize(PlayerInfo))bDirty=true;
    if(StarterCraftOwnership::Normalize(PlayerInfo))bDirty=true;
    if(OrionArmorVariants::IssueUniforms(PlayerInfo))bDirty=true;
    if (auto* Game = Cast<USSWGameInstance>(GetGameInstance())) Game->GetPersistentTrainingAgent().RestoreJournal(PlayerInfo.AgentJournalJson);
    Index->ActiveSlot=SavedSlot;
    if(!WritePlayerIndex(Index)) UE_LOG(LogStarshatterPlayerSubsystem,Warning,TEXT("Player loaded, but active-save selection could not be recorded."));
    OnPlayerSaveLoaded.Broadcast(true);return true;
}
bool UStarshatterPlayerSubsystem::DeleteSavedPlayer(const FString& SavedSlot)
{
    if (!RecoverPlayerProgress()) return false;
    auto* Index=ReadPlayerIndex(false);if(!Index || !IsManagedPlayerSlot(SavedSlot)) return false;
    const int32 Position=Index->Players.IndexOfByPredicate([&](const auto& Entry){return Entry.Slot==SavedSlot;});
    if(Position==INDEX_NONE) return false;
    const auto OldEntries=Index->Players;const FString OldActive=Index->ActiveSlot;
    Index->Players.RemoveAt(Position);if(Index->ActiveSlot==SavedSlot) Index->ActiveSlot.Reset();
    if(!WritePlayerIndex(Index)) return false;
    if(UGameplayStatics::DoesSaveGameExist(SavedSlot,UserIndex) && !UGameplayStatics::DeleteGameInSlot(SavedSlot,UserIndex))
    {Index->Players=OldEntries;Index->ActiveSlot=OldActive;WritePlayerIndex(Index);return false;}
    return true;
}

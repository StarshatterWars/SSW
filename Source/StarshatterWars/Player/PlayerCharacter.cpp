/*
    Project:        Starshatter Wars (nGenEx Unreal Port)
    Studio:         Fractal Dev Games
    Copyright:      (C) 2024–2026. All Rights Reserved.

    FILE:           PlayerCharacter.cpp
    AUTHOR:         Carlos Bott
*/

#include "PlayerCharacter.h"
#include "TrainingLessons.h"
#include "TrainingCompletion.h"
#include <map>
#include <string>

#include "AwardInfoRegistry.h"
#include "AwardCreditAI.h"
#include "MedalEligibility.h"
#include "Campaign.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Game.h"
#include "Kismet/GameplayStatics.h"
#include "SimEvent.h"
#include "GameStructs.h"
#include "StarshatterPlayerSubsystem.h"
#include "PlayerData.h"

namespace
{
void GrantEarnedCredit(UObject* Context,PlayerCharacter* Pilot,bool Rank,int32 Id)
{
    if(!IsValid(Context) || Pilot!=PlayerCharacter::GetCurrentPlayer())return;
    auto* World=Context->GetWorld();auto* GI=World?World->GetGameInstance():nullptr;
    auto* Players=GI?GI->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
    if(Players && Players->HasLoaded())AwardCreditAI::Get().Grant(Players->GetEconomy(),Rank,Id);
}
}

// ------------------------------------------------------------------
// Static globals (legacy style)
// ------------------------------------------------------------------

static List<PlayerCharacter>  GPlayerRoster;
static PlayerCharacter* GSelectedPlayer = nullptr;

UObject* PlayerCharacter::GWorldContextForSave = nullptr;

// ------------------------------------------------------------------
// Ctors
// ------------------------------------------------------------------

PlayerCharacter::PlayerCharacter()
{
    ChatMacros.SetNum(10);
    for (int32 i = 0; i < ChatMacros.Num(); ++i)
        ChatMacros[i] = TEXT("");

    // legacy uses 3 MFDs in many places
    MfdModes.SetNum(3);
    for (int32 i = 0; i < MfdModes.Num(); ++i)
        MfdModes[i] = -1;
}

PlayerCharacter::PlayerCharacter(const FString& InPlayerName)
    : PlayerCharacter()
{
    PlayerName = InPlayerName;
}

PlayerCharacter::~PlayerCharacter()
{
}

// ------------------------------------------------------------------
// Accessors
// ------------------------------------------------------------------

void PlayerCharacter::SetEmpire(EEMPIRE_NAME InEmpire)
{
    if (PlayerEmpire != InEmpire)
    {
        PlayerEmpire = InEmpire;
        bDirty = true;
    }
}

void PlayerCharacter::SetCallsign(const FString& InCallsign)
{
    const FString Trimmed = InCallsign.TrimStartAndEnd();

    if (!PlayerCallsign.Equals(Trimmed, ESearchCase::CaseSensitive))
    {
        PlayerCallsign = Trimmed;
        bDirty = true;
    }
}

const FString& PlayerCharacter::ChatMacro(int32 Index) const
{
    if (ChatMacros.IsValidIndex(Index))
        return ChatMacros[Index];

    static const FString Empty = TEXT("");
    return Empty;
}

FString FS_PlayerGameInfo::GetRankedDisplayName() const
{
    if (Name.IsEmpty() || Name.Equals(TEXT("NEW PILOT"), ESearchCase::IgnoreCase))
        return Name;

    const bool bEnsignFloor = bStartedAsEnsign || TrainingLessons::Passed(*this);
    const int32 DisplayRank = bEnsignFloor
        ? FMath::Max(Rank, UAwardInfoRegistry::RankFromName(TEXT("Ensign"))) : Rank;
    return FString::Printf(TEXT("%s %s"), UAwardInfoRegistry::RankName(DisplayRank, static_cast<EEMPIRE_NAME>(Empire)), *(PilotLastName.IsEmpty() ? Name : PilotLastName));
}

int32 PlayerCharacter::GetRank() const
{
    if (bSchoolCadet && !bTrainingGraduate && !bStartedAsEnsign) return 0;
    const int32 PointsRank=UAwardInfoRegistry::RankForPoints(PlayerPoints, CachedRankId);
    return (bTrainingGraduate || bStartedAsEnsign) ? FMath::Max(PointsRank,UAwardInfoRegistry::RankFromName(TEXT("Ensign"))) : PointsRank;
}

int32 PlayerCharacter::Medal(int32 N) const
{
    if (N < 0)
        return 0;

    // legacy enumerated medals by scanning high->low 16 bits
    for (int32 i = 0; i < 16; ++i)
    {
        const int32 Selector = 1 << (15 - i);
        if (MedalsMask & Selector)
        {
            if (N == 0)
                return Selector;
            --N;
        }
    }

    return 0;
}

// ------------------------------------------------------------------
// Awards (registry-backed presentation)
// ------------------------------------------------------------------

FString PlayerCharacter::AwardName() const
{
    if (PendingAwardId == 0)
        return FString();

    const TCHAR* T = bPendingAwardIsRank
        ? UAwardInfoRegistry::RankName(PendingAwardId, GetEmpire())
        : UAwardInfoRegistry::MedalName(PendingAwardId, GetEmpire());

    return FString(T ? T : TEXT(""));
}

FString PlayerCharacter::AwardDesc() const
{
    if (PendingAwardId == 0)
        return FString();

    if (bPendingAwardIsRank)
    {
        if (const FRankInfo* Row = UAwardInfoRegistry::FindRank(PendingAwardId, GetEmpire()); Row && !Row->AwardText.IsEmpty())
            return Row->AwardText;
    }
    else if (const FMedalInfo* Row = UAwardInfoRegistry::FindMedal(PendingAwardId, GetEmpire()); Row && !Row->AwardText.IsEmpty())
        return Row->AwardText;

    const TCHAR* T = bPendingAwardIsRank
        ? UAwardInfoRegistry::RankDescription(PendingAwardId, GetEmpire())
        : UAwardInfoRegistry::MedalDescription(PendingAwardId, GetEmpire());

    return FString(T ? T : TEXT(""));
}

USound* PlayerCharacter::AwardSound() const
{
    return nullptr;
}

bool
PlayerCharacter::CanCommand(int32 ship_class)
{
    if (ship_class <= (int) CLASSIFICATION::ATTACK)
        return true;

    //for (int i = rank_table.size() - 1; i >= 0; i--) {
     //   AwardInfo* award = rank_table[i];
     //   if (GetPoints() > award->total_points) {
     //       return (ship_class & award->granted_ship_classes) != 0;
     //   }
    //}

    return false;
}

bool PlayerCharacter::ShowAward() const
{
    return PendingAwardId != 0;
}

void PlayerCharacter::ClearShowAward()
{
    PendingAwardId = 0;
    bPendingAwardIsRank = false;
}

// ------------------------------------------------------------------
// Mutators (UE-backed)
// ------------------------------------------------------------------

void PlayerCharacter::SetName(const char* InNameAnsi)
{
    SetName(InNameAnsi ? UTF8_TO_TCHAR(InNameAnsi) : TEXT(""));
}

void PlayerCharacter::SetName(const FString& InName)
{
    const FString Trimmed = InName.TrimStartAndEnd();
    if (!Trimmed.IsEmpty())
    {
        PlayerName = Trimmed;
        bDirty = true;
    }
}

void PlayerCharacter::SetPassword(const char* InPassAnsi)
{
    SetPassword(InPassAnsi ? UTF8_TO_TCHAR(InPassAnsi) : TEXT(""));
}

void PlayerCharacter::SetPassword(const FString& InPass)
{
    PlayerPassword = InPass.Left(16);
    bDirty = true;
}

void PlayerCharacter::SetSquadron(const char* InSquadAnsi)
{
    SetSquadron(InSquadAnsi ? UTF8_TO_TCHAR(InSquadAnsi) : TEXT(""));
}

void PlayerCharacter::SetSquadron(const FString& InSquad)
{
    PlayerSquadron = InSquad;
    bDirty = true;
}

void PlayerCharacter::SetSignature(const char* InSigAnsi)
{
    SetSignature(InSigAnsi ? UTF8_TO_TCHAR(InSigAnsi) : TEXT(""));
}

void PlayerCharacter::SetSignature(const FString& InSig)
{
    PlayerSignature = InSig;
    bDirty = true;
}

void PlayerCharacter::SetChatMacro(int32 Index, const char* InMacroAnsi)
{
    SetChatMacro(Index, InMacroAnsi ? UTF8_TO_TCHAR(InMacroAnsi) : TEXT(""));
}

void PlayerCharacter::SetChatMacro(int32 Index, const FString& InMacro)
{
    if (ChatMacros.IsValidIndex(Index))
    {
        ChatMacros[Index] = InMacro;
        bDirty = true;
    }
}

void PlayerCharacter::SetCreateDate(int32 InUtcSeconds)
{
    CreateDateUtc = FMath::Max(0, InUtcSeconds);
    bDirty = true;
}

void PlayerCharacter::CompleteFlightTraining()
{
    if (bTrainingGraduate) return;
    bTrainingGraduate = true;
    bDirty = true;
    Rank = GetRank();
    const int32 EnsignRank = UAwardInfoRegistry::RankFromName(TEXT("Ensign"));
    if (EnsignRank > 0 && Rank == EnsignRank)
    {
        GrantEarnedCredit(GWorldContextForSave,this,true,EnsignRank);
        PendingAwardId = EnsignRank;
        bPendingAwardIsRank = true;
    }
}

void PlayerCharacter::SetRank(int32 RankId)
{
    CachedRankId = FMath::Max(0, RankId);
    if (const FRankInfo* Row = UAwardInfoRegistry::FindRank(CachedRankId))
        PlayerPoints = FMath::Max(0, Row->TotalPoints);
    bDirty = true;
}

void PlayerCharacter::SetPoints(int32 InPoints)
{
    PlayerPoints = FMath::Max(0, InPoints);
    bDirty = true;
}

bool PlayerCharacter::GrantBasicFlightTrainingRibbon(FS_PlayerGameInfo& State)
{
    if (!TrainingCompletion::Record(State))
        return false;
    SetCampaigns(State.CampaignCompleteMask);
    constexpr int32 Flag = TrainingCompletion::RibbonFlag;
    if ((GetMedals() & Flag) || (State.MedalsMask & Flag))
    {
        State.MedalsMask |= Flag;
        if (!(GetMedals() & Flag))
            SetMedals(GetMedals() | Flag);
        return false;
    }
    const FMedalInfo* Medal = UAwardInfoRegistry::FindMedal(Flag);
    if (!Medal)
        return false;

    AddMedal(Flag);
    State.MedalsMask |= Flag;
    if (Medal->bCeremony && PendingAwardId == 0)
    {
        PendingAwardId = Flag;
        bPendingAwardIsRank = false;
    }
    return true;
}

void PlayerCharacter::SetMedals(int32 InMask)
{
    MedalsMask = InMask;
    bDirty = true;
}

void PlayerCharacter::SetCampaigns(int64 InMask)
{
    CampaignCompleteMask = InMask;
    bDirty = true;
}

void PlayerCharacter::SetTrained(int32 InHighestTrainingMission)
{
    HighestTrainingMission = FMath::Max(0, InHighestTrainingMission);
    if (HighestTrainingMission > 0 && HighestTrainingMission <= 64)
        TrainingMask |= (int64(1) << (HighestTrainingMission - 1));

    bDirty = true;
}

void PlayerCharacter::SetFlightTime(int32 InSeconds)
{
    FlightTimeSeconds = FMath::Max(0, InSeconds);
    bDirty = true;
}

void PlayerCharacter::SetMissions(int32 InCount)
{
    MissionCount = FMath::Max(0, InCount);
    bDirty = true;
}

void PlayerCharacter::SetKills(int32 InCount)
{
    KillCount = FMath::Max(0, InCount);
    bDirty = true;
}

void PlayerCharacter::SetDeaths(int32 InCount)
{
    DeathCount = FMath::Max(0, InCount);
    bDirty = true;
}

void PlayerCharacter::SetLosses(int32 InCount)
{
    LossCount = FMath::Max(0, InCount);
    bDirty = true;
}

// Accumulators
void PlayerCharacter::AddFlightTime(int32 InSeconds)
{
    if (InSeconds > 0)
    {
        FlightTimeSeconds += InSeconds;
        bDirty = true;
    }
}

void PlayerCharacter::AddPoints(int32 InPoints)
{
    // NOTE: legacy typically only adds positive points
    if (InPoints != 0)
    {
        const int32 PreviousRank = GetRank();
        PlayerPoints = int32(FMath::Clamp(int64(PlayerPoints) + InPoints, int64(0), int64(MAX_int32)));
        Rank = GetRank();
        if (Rank > PreviousRank)
        {
            for(int32 Earned=PreviousRank+1;Earned<=Rank;++Earned)GrantEarnedCredit(GWorldContextForSave,this,true,Earned);
            PendingAwardId = Rank;
            bPendingAwardIsRank = true;
        }
        bDirty = true;
    }
}

void PlayerCharacter::AddMedal(int32 MedalBit)
{
    if (MedalBit != 0)
    {
        const uint32 NewBits=uint32(MedalBit)&~uint32(MedalsMask);
        for(uint32 Bit=1;Bit && Bit<=0x40000000u;Bit<<=1)if(NewBits&Bit)GrantEarnedCredit(GWorldContextForSave,this,false,int32(Bit));
        MedalsMask |= MedalBit;
        bDirty = true;
    }
}

void PlayerCharacter::AddMissions(int32 InCount)
{
    if (InCount > 0)
    {
        MissionCount += InCount;
        bDirty = true;
    }
}

void PlayerCharacter::AddKills(int32 InCount)
{
    if (InCount > 0)
    {
        KillCount += InCount;
        bDirty = true;
    }
}

void PlayerCharacter::AddDeaths(int32 InCount)
{
    if (InCount > 0)
    {
        DeathCount += InCount;
        bDirty = true;
    }
}

void PlayerCharacter::AddLosses(int32 InCount)
{
    if (InCount > 0)
    {
        LossCount += InCount;
        bDirty = true;
    }
}

// ------------------------------------------------------------------
// Campaign/training helpers
// ------------------------------------------------------------------

bool PlayerCharacter::HasTrained(int32 MissionId1Based) const
{
    if (MissionId1Based <= 0 || MissionId1Based > 64)
        return false;

    const int64 Bit = (int64(1) << (MissionId1Based - 1));
    return (TrainingMask & Bit) != 0;
}

bool PlayerCharacter::HasCompletedCampaign(int32 CampaignId) const
{
    if (CampaignId < 0 || CampaignId >= 64)
        return false;

    const int64 Bit = (int64(1) << CampaignId);
    return (CampaignCompleteMask & Bit) != 0;
}

void PlayerCharacter::SetCampaignComplete(int32 CampaignId)
{
    if (CampaignId < 0 || CampaignId >= 64)
        return;

    CampaignCompleteMask |= (int64(1) << CampaignId);
    if (CampaignId == 2 && GetEmpire() == EEMPIRE_NAME::Dantari)
        SetEmpire(EEMPIRE_NAME::Terellian);
    bDirty = true;

    Save(); // legacy behavior
}

// ------------------------------------------------------------------
// Options
// ------------------------------------------------------------------

void PlayerCharacter::SetFlightModel(int32 InMode) { FlightModelMode = InMode; bDirty = true; }
void PlayerCharacter::SetFlyingStart(int32 InOnOff) { bFlyingStart = (InOnOff != 0); bDirty = true; }
void PlayerCharacter::SetLandingModel(int32 InMode) { LandingMode = InMode; bDirty = true; }
void PlayerCharacter::SetAILevel(int32 InLevel) { AiDifficulty = InLevel; bDirty = true; }
void PlayerCharacter::SetHUDMode(int32 InMode) { HudMode = InMode; bDirty = true; }
void PlayerCharacter::SetHUDColor(int32 InColorIndex) { HudColor = InColorIndex; bDirty = true; }
void PlayerCharacter::SetFriendlyFire(int32 InLevel) { ForceFeedbackLevel = InLevel; bDirty = true; }
void PlayerCharacter::SetGridMode(int32 InOnOff) { bGridMode = (InOnOff != 0); bDirty = true; }
void PlayerCharacter::SetGunsight(int32 InOnOff) { bGunSight = (InOnOff != 0); bDirty = true; }

// ------------------------------------------------------------------
// Legacy static rank/medal helpers (compile-safe stubs)
// ------------------------------------------------------------------

namespace
{
EEMPIRE_NAME AwardDisplayEmpire()
{
    const PlayerCharacter* Player = PlayerCharacter::GetCurrentPlayer();
    return Player ? Player->GetEmpire() : EEMPIRE_NAME::Terellian;
}

const char* AwardText(int Kind, int Id, const TCHAR* Text)
{
    static std::map<std::pair<int, int>, std::string> Cache;
    const int FactionKind = AwardDisplayEmpire() == EEMPIRE_NAME::Marakan ? Kind + 5 : Kind;
    auto& Value = Cache[{FactionKind, Id}];
    const std::string NewValue = TCHAR_TO_UTF8(Text ? Text : TEXT(""));
    if (Value != NewValue)
        Value = NewValue;
    return Value.c_str();
}
}
const char* PlayerCharacter::RankName(int32 Id) {return AwardText(0,Id,UAwardInfoRegistry::RankName(Id, AwardDisplayEmpire()));}
const char* PlayerCharacter::RankAbrv(int32 Id) {return AwardText(1,Id,UAwardInfoRegistry::RankAbrv(Id, AwardDisplayEmpire()));}

int32 PlayerCharacter::RankFromName(const char* InNameAnsi)
{
    return RankFromName(InNameAnsi ? FString(UTF8_TO_TCHAR(InNameAnsi)) : FString());
}

int32 PlayerCharacter::RankFromName(const FString& InName)
{
    return UAwardInfoRegistry::RankFromName(InName);
}

const char* PlayerCharacter::RankDescription(int32 Id) {return AwardText(2,Id,UAwardInfoRegistry::RankDescription(Id, AwardDisplayEmpire()));}
const char* PlayerCharacter::MedalName(int32 Id) {return AwardText(3,Id,UAwardInfoRegistry::MedalName(Id, AwardDisplayEmpire()));}
const char* PlayerCharacter::MedalDescription(int32 Id) {return AwardText(4,Id,UAwardInfoRegistry::MedalDescription(Id, AwardDisplayEmpire()));}


int32 PlayerCharacter::HullRankRequired(int32 Mask,const FString& Design)
{
    const bool TrainingHull=Design.Equals(TEXT("Falcon"),ESearchCase::IgnoreCase) || Design.Equals(TEXT("Stormhawk"),ESearchCase::IgnoreCase);
    return FMath::Max(CommandRankRequired(Mask),TrainingHull?0:FMath::Max(1,RankFromName(TEXT("Ensign"))));
}

int32 PlayerCharacter::CommandRankRequired(int32 Mask)
{
    switch (Mask)
    {
    case (int32)CLASSIFICATION::FIGHTER:
        return 0;

    case (int32)CLASSIFICATION::ATTACK:
        return 1;

    case (int32)CLASSIFICATION::LCA:
        return 1;

    case (int32)CLASSIFICATION::FRIGATE:
        return FMath::Max(3, UAwardInfoRegistry::RankFromName(TEXT("Lt. Commander")));

    case (int32)CLASSIFICATION::DESTROYER:
        return 2;

    case (int32)CLASSIFICATION::CRUISER:
        return 3;

    case (int32)CLASSIFICATION::CARRIER:
        return 3;

    default:
        return 0;
    }
}

// ------------------------------------------------------------------
// Roster
// ------------------------------------------------------------------

List<PlayerCharacter>& PlayerCharacter::GetRoster()
{
    return GPlayerRoster;
}

PlayerCharacter* PlayerCharacter::GetCurrentPlayer()
{
    return GSelectedPlayer;
}

void PlayerCharacter::SetCurrentPlayer(PlayerCharacter* InPlayer)
{
    if (GSelectedPlayer == InPlayer)
        return;

    GSelectedPlayer = InPlayer;
}

void PlayerCharacter::SelectPlayer(PlayerCharacter* InPlayer)
{
    if (!InPlayer)
        return;

    if (GPlayerRoster.contains(InPlayer))
    {
        GSelectedPlayer = InPlayer;
        Save();
    }
}

PlayerCharacter* PlayerCharacter::Find(const char* InNameAnsi)
{
    if (!InNameAnsi || !*InNameAnsi)
        return nullptr;

    const FString Desired = UTF8_TO_TCHAR(InNameAnsi);

    for (int32 i = 0; i < GPlayerRoster.size(); ++i)
    {
        PlayerCharacter* P = GPlayerRoster.at(i);
        if (P && P->GetName().Equals(Desired, ESearchCase::IgnoreCase))
            return P;
    }

    return nullptr;
}

PlayerCharacter* PlayerCharacter::Create(const char* InNameAnsi)
{
    if (!InNameAnsi || !*InNameAnsi)
        return nullptr;

    if (Find(InNameAnsi))
        return nullptr;

    PlayerCharacter* NewPlayer = new PlayerCharacter(FString(UTF8_TO_TCHAR(InNameAnsi)));
    GPlayerRoster.append(NewPlayer);
    NewPlayer->CreateUniqueID();

    return NewPlayer;
}

void PlayerCharacter::Destroy(PlayerCharacter* InPlayer)
{
    if (!InPlayer)
        return;

    GPlayerRoster.remove(InPlayer);

    if (InPlayer == GSelectedPlayer)
        GSelectedPlayer = (GPlayerRoster.size() > 0) ? GPlayerRoster.at(0) : nullptr;

    delete InPlayer;
    Save();
}

PlayerCharacter* PlayerCharacter::CreateDefault()
{
    PlayerCharacter* P = new PlayerCharacter(TEXT("NEW PILOT"));
    P->CreateUniqueID();
    return P;
}

void PlayerCharacter::AddToRoster(PlayerCharacter* InPlayer)
{
    if (!InPlayer)
        return;

    if (!GPlayerRoster.contains(InPlayer))
    {
        GPlayerRoster.append(InPlayer);
        InPlayer->CreateUniqueID();
        Save();
    }
}

void PlayerCharacter::RemoveFromRoster(PlayerCharacter* InPlayer)
{
    if (!InPlayer)
        return;

    GPlayerRoster.remove(InPlayer);

    if (InPlayer == GSelectedPlayer)
        GSelectedPlayer = (GPlayerRoster.size() > 0) ? GPlayerRoster.at(0) : nullptr;

    delete InPlayer;
    Save();
}

// ------------------------------------------------------------------
// World context + lifecycle
// ------------------------------------------------------------------

void PlayerCharacter::SetWorldContext(UObject* WorldContext)
{
    GWorldContextForSave = WorldContext;
}

void PlayerCharacter::Initialize()
{
    // Safe default: ensure there is at least one player in memory.
    if (!GSelectedPlayer)
    {
        if (!GPlayerRoster.size())
        {
            PlayerCharacter* P = CreateDefault();
            GPlayerRoster.append(P);
            GSelectedPlayer = P;
        }
        else
        {
            GSelectedPlayer = GPlayerRoster.at(0);
        }
    }
}

void PlayerCharacter::Initialize(UObject* WorldContext)
{
    SetWorldContext(WorldContext);
    Load(WorldContext);

    if (!GSelectedPlayer)
    {
        if (!GPlayerRoster.size())
        {
            PlayerCharacter* P = CreateDefault();
            GPlayerRoster.append(P);
            GSelectedPlayer = P;
            Save();
        }
        else
        {
            GSelectedPlayer = GPlayerRoster.at(0);
        }
    }
}

void PlayerCharacter::Close()
{
    for (int32 i = 0; i < GPlayerRoster.size(); ++i)
        delete GPlayerRoster.at(i);

    GPlayerRoster.destroy();
    GSelectedPlayer = nullptr;
    GWorldContextForSave = nullptr;
}

// ------------------------------------------------------------------
// Persistence (NO player.cfg)
// ------------------------------------------------------------------

void PlayerCharacter::Load()
{
    Initialize();
}

void PlayerCharacter::Load(UObject* WorldContext)
{
    if (!WorldContext)
    {
        Load();
        return;
    }

    UWorld* World = WorldContext->GetWorld();
    if (!World)
    {
        Load();
        return;
    }

    UGameInstance* GI = World->GetGameInstance();
    if (!GI)
    {
        Load();
        return;
    }

    UStarshatterPlayerSubsystem* PlayerSS = GI->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!PlayerSS)
    {
        Load();
        return;
    }

    // Clear roster
    for (int32 i = 0; i < GPlayerRoster.size(); ++i)
        delete GPlayerRoster.at(i);

    GPlayerRoster.destroy();
    GSelectedPlayer = nullptr;

    // The player subsystem initializes the runtime pilot when it loads a save.
    PlayerSS->LoadFromBoot();
    if (GSelectedPlayer) return;

    // Create one player from saved PlayerInfo (expand to multi-profile later)
    const FS_PlayerGameInfo Info = PlayerSS->GetPlayerInfoCopy();

    PlayerCharacter* P = new PlayerCharacter();
    P->FromPlayerInfo(Info);
    P->bHadSubsystemSave = PlayerSS->HadExistingSaveOnLoad();

    GPlayerRoster.append(P);
    GSelectedPlayer = P;
}

void PlayerCharacter::Save()
{
    if (!GWorldContextForSave)
        return;

    SaveToSubsystem(GWorldContextForSave);
}

bool PlayerCharacter::SaveToSubsystem(UObject* WorldContext)
{
    if (!WorldContext)
        return false;

    UWorld* World = WorldContext->GetWorld();
    if (!World)
        return false;

    UGameInstance* GI = World->GetGameInstance();
    if (!GI)
        return false;

    UStarshatterPlayerSubsystem* PlayerSS = GI->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!PlayerSS)
        return false;

    PlayerCharacter* P = GetCurrentPlayer();
    if (!P)
        return false;

    FS_PlayerGameInfo& Info = PlayerSS->GetMutablePlayerInfo();
    P->ToPlayerInfo(Info);

    // Persist (force because legacy often expects immediate write)
    const bool bOk = PlayerSS->SaveActivePlayerProgress();
    if (bOk)
        P->bDirty = false;

    return bOk;
}

// ------------------------------------------------------------------
// Struct conversion
// ------------------------------------------------------------------

void PlayerCharacter::FromPlayerInfo(const FS_PlayerGameInfo& InInfo)
{
    PlayerId = InInfo.Id;
    PlayerName = InInfo.Name;
    PlayerSignature = InInfo.Signature;

    // map “squadron/callsign” -> Nickname for now
    PlayerSquadron = InInfo.Squadron;
    PlayerCallsign = InInfo.Callsign;

    CachedRankId = InInfo.Rank;
    bStartedAsEnsign = InInfo.bStartedAsEnsign;
    bSchoolCadet = InInfo.Campaign == 1 || (InInfo.Campaign == 0 && InInfo.Rank == 0);
    bTrainingGraduate = TrainingLessons::Passed(InInfo) || (!bSchoolCadet && InInfo.bTrainingGraduate);

    FlightModelMode = InInfo.FlightModel;
    LandingMode = InInfo.LandingMode;
    bFlyingStart = InInfo.FlyingStart;
    AiDifficulty = InInfo.AILevel;
    HudMode = InInfo.HudMode;
    HudColor = InInfo.HudColor;
    ForceFeedbackLevel = InInfo.ForceFeedbackLevel;
    bGridMode = InInfo.GridMode;
    bGunSight = InInfo.GunSightMode;

    CreateDateUtc = (int32)InInfo.CreateTime;
    PlayerPoints = InInfo.PlayerPoints;
    MedalsMask = InInfo.MedalsMask;
    FlightTimeSeconds = (int32)InInfo.FlightTime;
    MissionCount = InInfo.PlayerMissions;
    KillCount = InInfo.PlayerKills;
    DeathCount = InInfo.PlayerDeaths;
    LossCount = InInfo.PlayerLosses;

    CampaignCompleteMask = InInfo.CampaignCompleteMask;
    TrainingMask = InInfo.TrainingMask;
    HighestTrainingMission = InInfo.HighestTrainingMission;

    ChatMacros = InInfo.ChatMacros;
    if (ChatMacros.Num() != 10)
    {
        ChatMacros.SetNum(10);
        for (int32 i = 0; i < 10; ++i)
            if (ChatMacros[i].IsEmpty()) ChatMacros[i] = TEXT("");
    }

    MfdModes = InInfo.MfdModes;
    if (MfdModes.Num() != 3)
    {
        MfdModes.SetNum(3);
        for (int32 i = 0; i < 3; ++i)
            if (MfdModes[i] == 0) MfdModes[i] = -1;
    }

    bDirty = false;
}

void PlayerCharacter::ToPlayerInfo(FS_PlayerGameInfo& OutInfo) const
{
    OutInfo.Id = PlayerId;
    OutInfo.Name = PlayerName;
    OutInfo.Signature = PlayerSignature;
    OutInfo.Callsign = PlayerCallsign;
    OutInfo.Squadron = PlayerSquadron;

    OutInfo.Rank = GetRank();
    OutInfo.bTrainingGraduate = bTrainingGraduate;
    OutInfo.bStartedAsEnsign = bStartedAsEnsign;

    OutInfo.FlightModel = FlightModelMode;
    OutInfo.LandingMode = LandingMode;
    OutInfo.FlyingStart = bFlyingStart;
    OutInfo.AILevel = AiDifficulty;
    OutInfo.HudMode = HudMode;
    OutInfo.HudColor = HudColor;
    OutInfo.ForceFeedbackLevel = ForceFeedbackLevel;
    OutInfo.GridMode = bGridMode;
    OutInfo.GunSightMode = bGunSight;

    OutInfo.CreateTime = CreateDateUtc;
    OutInfo.PlayerPoints = PlayerPoints;
    OutInfo.MedalsMask = MedalsMask;
    OutInfo.FlightTime = FlightTimeSeconds;
    OutInfo.PlayerMissions = MissionCount;
    OutInfo.PlayerKills = KillCount;
    OutInfo.PlayerDeaths = DeathCount;
    OutInfo.PlayerLosses = LossCount;

    OutInfo.CampaignCompleteMask = CampaignCompleteMask;
    OutInfo.TrainingMask = TrainingMask;
    OutInfo.HighestTrainingMission = HighestTrainingMission;
    OutInfo.Trained = HighestTrainingMission; // legacy mirror

    OutInfo.ChatMacros = ChatMacros;
    OutInfo.MfdModes = MfdModes;
}

// ------------------------------------------------------------------
// Unique ID (legacy roster-based)
// ------------------------------------------------------------------

void PlayerCharacter::CreateUniqueID()
{
    int32 MaxId = 0;

    for (int32 i = 0; i < GPlayerRoster.size(); ++i)
    {
        PlayerCharacter* P = GPlayerRoster.at(i);
        if (P && P != this)
            MaxId = FMath::Max(MaxId, P->PlayerId);
    }

    if (PlayerId <= 0)
        PlayerId = MaxId + 1;

    if (PlayerId < 1)
        PlayerId = 1;
}

PlayerCharacter* PlayerCharacter::EnsureCurrentPlayer()
{
    if (GSelectedPlayer)
        return GSelectedPlayer;

    if (GPlayerRoster.size() > 0)
    {
        GSelectedPlayer = GPlayerRoster.at(0);
        return GSelectedPlayer;
    }

    PlayerCharacter* P = CreateDefault();
    GPlayerRoster.append(P);
    GSelectedPlayer = P;
    return P;
}

// ------------------------------------------------------------------
// Mission stats (legacy-ish, compile-safe)
// ------------------------------------------------------------------

int32 PlayerCharacter::GetMissionPoints(ShipStats* Stats, uint32 StartTimeMs)
{
    int32 MissionPoints = 0;

    if (Stats)
    {
        MissionPoints = Stats->GetPoints();

        const int32 FlightTimeSecondsLocal = (Game::GetGameTime() - StartTimeMs) / 1000;

        // If player survived the mission, award experience based on time in action
        if (!Stats->GetDeaths() && !Stats->GetColls())
        {
            int32 MinutesInAction = FlightTimeSecondsLocal / 60;
            MinutesInAction /= 10;
            MinutesInAction *= 10;

            MissionPoints += MinutesInAction;

            if (Stats->HasEvent(ESimEvent::DOCK))
                MissionPoints += 100;
        }
        else
        {
            // Keep behavior: deaths/colls reduce points, never below 0
            MissionPoints -= 250;
        }

        MissionPoints = FMath::Max(0, MissionPoints);
    }

    return MissionPoints;
}

void PlayerCharacter::ProcessStats(ShipStats* Stats, uint32 StartTimeMs)
{
    if (!Stats)
        return;

    const int32 EarnedMissionPoints = GetMissionPoints(Stats, StartTimeMs);

    AddPoints(EarnedMissionPoints);
    AddPoints(Stats->GetCommandPoints());
    AddKills(Stats->GetGunKills());
    AddKills(Stats->GetMissileKills());
    AddLosses(Stats->GetDeaths());
    AddLosses(Stats->GetColls());
    AddMissions(1);
    AddFlightTime((Game::GetGameTime() - StartTimeMs) / 1000);

    Rank = GetRank();

    if (PendingAwardId == 0)
    {
        UAwardInfoRegistry::ForEachMedal([&](const FMedalInfo& Medal)
        {
            if (PendingAwardId != 0) return;
            if (EarnedAward(Medal.MedalId, false, Stats) && Medal.bCeremony)
            {
                PendingAwardId = Medal.MedalId;
                bPendingAwardIsRank = false;
            }
        });
    }

    Save();
}

bool PlayerCharacter::EarnedAward(int32 AwardId, bool bIsRank, ShipStats* Stats)
{
    if (bIsRank) return GetRank() >= AwardId;
    const FMedalInfo* Medal = UAwardInfoRegistry::FindMedal(AwardId);
    if (!Medal || !Stats) return false;
    FMedalEligibilityContext Context;
    Context.Rank=GetRank(); Context.Medals=MedalsMask; Context.ShipClass=Stats->GetShipClass();
    Context.TotalPoints=PlayerPoints; Context.TotalMissions=MissionCount;
    Context.MissionPoints=Stats->GetPoints(); Context.Kills=Stats->GetGunKills()+Stats->GetMissileKills();
    Context.Deaths=Stats->GetDeaths(); Context.Collisions=Stats->GetColls();
    Context.bCompletedCampaign=HasCompletedCampaign(Medal->CampaignId);
    Campaign* Camp=Campaign::GetCampaign();
    Context.bHasCampaign=Camp!=nullptr; Context.bDynamicCampaign=Camp && Camp->IsDynamic();
    if (!MedalEligibility::MeetsRequirements(*Medal,Context)) return false;
    if (Medal->Lottery>=2 && FMath::RandRange(1,Medal->Lottery)!=1) return false;
    AddMedal(Medal->MedalId);
    return true;
}

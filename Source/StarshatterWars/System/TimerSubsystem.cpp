#include "TimerSubsystem.h"
#include "EconomyServiceSubsystem.h"
#include "FractalVerseSubsystem.h"
#include "SSWGameInstance.h"
#include "SSWRuntimeSubsystem.h"
#include "CampaignSave.h"
#include "Kismet/GameplayStatics.h"
#include "Containers/Ticker.h"

static TWeakObjectPtr<UTimerSubsystem> ActiveTimer;

void UTimerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	ActiveTimer = this;

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] Initialize This=%p"),
		this);

	StartClock();
}

void UTimerSubsystem::Deinitialize()
{
	StopClock();

	ActiveTimer = nullptr;

	Super::Deinitialize();
}

UTimerSubsystem* UTimerSubsystem::Get()
{
	return ActiveTimer.Get();
}

void UTimerSubsystem::StartClock()
{
	if (TickHandle.IsValid())
		return;

	if (TimeStepSeconds <= 0.0)
	{
		TimeStepSeconds = 1.0;
	}

	AccumRealSeconds = 0.0;

	TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UTimerSubsystem::HandleTicker),
		0.0f
	);

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] StartClock TickHandleValid=%d Step=%.3f UniverseScale=%.2f MissionScale=%.2f"),
		TickHandle.IsValid() ? 1 : 0,
		TimeStepSeconds,
		TimeScale,
		MissionTimeScale);
}

void UTimerSubsystem::StopClock()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] StopClock"));
}

bool UTimerSubsystem::HandleTicker(float DeltaSeconds)
{
    auto* GI=GetGameInstance();
    auto* Runtime=GI?GI->GetSubsystem<USSWRuntimeSubsystem>():nullptr;
    if(!Runtime || !Runtime->IsRuntimeRunning())AdvanceMissionClock(DeltaSeconds);

	AccumRealSeconds += (double)DeltaSeconds;

	while (AccumRealSeconds >= TimeStepSeconds)
	{
		AccumRealSeconds -= TimeStepSeconds;
		OnClockTick();
	}

	return true;
}

void UTimerSubsystem::AdvanceMissionClock(float DeltaSeconds)
{
	if (MissionClockState != EMissionClockState::Running)
	{
		return;
	}

	MissionTimelineSeconds += (double)DeltaSeconds * MissionTimeScale;

	const int32 CurMissionSec = GetMissionTimeSecondsInt();

	if (CurMissionSec != LastMissionSecondBroadcast)
	{
		LastMissionSecondBroadcast = CurMissionSec;
		OnMissionSecond.Broadcast(CurMissionSec);

		UE_LOG(LogTemp, Log,
			TEXT("[TimerSubsystem] MissionSecond=%d Time=%.3f MS=%d"),
			CurMissionSec,
			MissionTimelineSeconds,
			GetMissionTimeMS());
	}
}

void UTimerSubsystem::StartMissionRun(bool bResetToZero)
{
	if (bResetToZero)
	{
		ResetMissionClock();
	}

	MissionClockState = EMissionClockState::Running;

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] StartMissionRun Reset=%d State=%d Time=%.3f This=%p Active=%p"),
		bResetToZero ? 1 : 0,
		(int32)MissionClockState,
		MissionTimelineSeconds,
		this,
		UTimerSubsystem::Get());
}

void UTimerSubsystem::StopMissionRun()
{
	MissionClockState = EMissionClockState::Stopped;

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] StopMissionRun Time=%.3f"),
		MissionTimelineSeconds);
}

void UTimerSubsystem::PauseMissionClock()
{
	if (MissionClockState == EMissionClockState::Running)
	{
		MissionClockState = EMissionClockState::Paused;
	}
}

void UTimerSubsystem::ResumeMissionClock()
{
	if (MissionClockState == EMissionClockState::Paused)
	{
		MissionClockState = EMissionClockState::Running;
	}
}

void UTimerSubsystem::ResetMissionClock()
{
	MissionTimelineSeconds = 0.0;
	LastMissionSecondBroadcast = TNumericLimits<int32>::Min();

	OnMissionSecond.Broadcast(0);

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] ResetMissionClock"));
}

FText UTimerSubsystem::GetMissionTimerTextMMSS() const
{
	const int32 TotalSeconds = GetMissionTimeSecondsInt();
	const int32 Minutes = TotalSeconds / 60;
	const int32 Seconds = TotalSeconds % 60;

	return FText::FromString(
		FString::Printf(TEXT("%02d:%02d"), Minutes, Seconds));
}

static uint64 UniverseAtUtc(int64 BaseUnixSeconds, const FDateTime& Now)
{
    const int32 Year = Now.GetYear() + 200;
    const int32 Day = FMath::Min(Now.GetDay(), FDateTime::DaysInMonth(Year, Now.GetMonth()));
    const FDateTime Shifted(Year, Now.GetMonth(), Day, Now.GetHour(), Now.GetMinute(), Now.GetSecond());
    return static_cast<uint64>(FMath::Max<int64>(0, Shifted.ToUnixTimestamp() - BaseUnixSeconds));
}

uint64 UTimerSubsystem::GetGmtUniverseSeconds(int64 BaseUnixSeconds)
{
    return UniverseAtUtc(BaseUnixSeconds, FDateTime::UtcNow());
}

uint64 UTimerSubsystem::GetUniverseTimeSeconds() const
{
    if (UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled)
    {
        const auto* Service=GetGameInstance()?GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>():nullptr;
        return Service?static_cast<uint64>(FMath::Max<int64>(0,Service->Status().UniverseSeconds)):0;
    }
    return UniverseTimeSeconds;
}

void UTimerSubsystem::OnClockTick()
{
    if (UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled)
    {
        const auto* Service=GetGameInstance()?GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>():nullptr;
        if (!Service || Service->Status().UniverseBaseUtc<=0) return;
        const auto State=Service->Status();
        UniverseBaseUnixSeconds=State.UniverseBaseUtc;
        UniverseTimeSeconds=static_cast<uint64>(State.UniverseSeconds);
    }
    else
    {
	const double DeltaUniverse = TimeStepSeconds * TimeScale;
	const uint64 AddSeconds = (uint64)FMath::Max(1.0, FMath::RoundToDouble(DeltaUniverse));

    const auto* Economy = GetGameInstance() ? GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>() : nullptr;
    const int64 Utc = Economy ? Economy->WorldUtc() : 0;
    if (bTrackUniverseGmt && Utc > 0 && UniverseBaseUnixSeconds > 0)
    {
        const uint64 Next = UniverseAtUtc(UniverseBaseUnixSeconds, FDateTime::FromUnixTimestamp(Utc));
        if (Next <= UniverseTimeSeconds) return;
        UniverseTimeSeconds = Next;
    }
    else
    {
        UniverseTimeSeconds += AddSeconds;
        if (bTrackUniverseGmt)
            UniverseTimeSeconds = FMath::Max(UniverseTimeSeconds, GetGmtUniverseSeconds(UniverseBaseUnixSeconds));
    }
    }

	OnUniverseSecond.Broadcast(UniverseTimeSeconds);

	const uint64 CurMinute = UniverseTimeSeconds / 60ULL;
	if (CurMinute != LastMinute)
	{
		LastMinute = CurMinute;
		OnUniverseMinute.Broadcast(UniverseTimeSeconds);
	}

	const uint64 CurHour = UniverseTimeSeconds / 3600ULL;
	if (CurHour != LastHour)
	{
		LastHour = CurHour;
		OnUniverseHour.Broadcast(UniverseTimeSeconds);
	}

	const uint64 CurDay = UniverseTimeSeconds / 86400ULL;
	if (CurDay != LastDay)
	{
		LastDay = CurDay;
		OnUniverseDay.Broadcast(UniverseTimeSeconds);
	}

	if (CampaignSave.IsValid())
	{
		const uint64 NewTPlus = CampaignSave->GetTPlusSeconds(UniverseTimeSeconds);
		CachedCampaignTPlusSeconds = NewTPlus;

		if (NewTPlus != LastBroadcastTPlus)
		{
			LastBroadcastTPlus = NewTPlus;
			OnCampaignTPlusChanged.Broadcast(UniverseTimeSeconds, NewTPlus);
		}
	}
}

FDateTime UTimerSubsystem::GetUniverseDateTime() const
{
    if (UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled)
    {
        const auto* Service=GetGameInstance()?GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>():nullptr;
        if (!Service || Service->Status().UniverseBaseUtc<=0) return FDateTime::MinValue();
        const auto State=Service->Status();
        return FDateTime::FromUnixTimestamp(State.UniverseBaseUtc+State.UniverseSeconds);
    }
	if (UniverseBaseUnixSeconds <= 0)
	{
		return FDateTime::FromUnixTimestamp((int64)UniverseTimeSeconds);
	}

	const int64 Unix = UniverseBaseUnixSeconds + (int64)UniverseTimeSeconds;
	return FDateTime::FromUnixTimestamp(Unix);
}

FString UTimerSubsystem::GetUniverseDateTimeString() const
{
	const auto Date=GetUniverseDateTime();
    return Date==FDateTime::MinValue()?TEXT("Awaiting universe server"):Date.ToString(TEXT("%Y-%m-%d %H:%M:%S"));
}

void UTimerSubsystem::SetTimeScale(double NewTimeScale)
{
	TimeScale = FMath::Clamp(NewTimeScale, 0.0, 1.0e7);

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] TimeScale set to %.2f"),
		TimeScale);
}

void UTimerSubsystem::UpdateUniverseTime(float DeltaSeconds)
{
    if (UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled) return;
	UniverseTimeSeconds += (int64)FMath::RoundToInt(DeltaSeconds * TimeScale);
}

void UTimerSubsystem::UpdatePlayerPlaytime(float DeltaSeconds)
{
	PlayerPlaytimeSeconds += (int64)FMath::RoundToInt(DeltaSeconds);
}

void UTimerSubsystem::SetCampaignSave(UCampaignSave* InCampaignSave)
{
	CampaignSave = InCampaignSave;

	LastBroadcastTPlus = MAX_uint64;
	CachedCampaignTPlusSeconds = 0;

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] SetCampaignSave ObjName=%s Row=%s Index=%d Start=%llu Init=%d"),
		*GetNameSafe(InCampaignSave),
		InCampaignSave ? *InCampaignSave->CampaignRowName.ToString() : TEXT("None"),
		InCampaignSave ? InCampaignSave->CampaignIndex : -1,
		(unsigned long long)(InCampaignSave ? InCampaignSave->CampaignStartUniverseSeconds : 0ULL),
		InCampaignSave ? (InCampaignSave->bInitialized ? 1 : 0) : 0);
}

void UTimerSubsystem::ClearCampaignSave()
{
	CampaignSave = nullptr;
	LastBroadcastTPlus = MAX_uint64;
	CachedCampaignTPlusSeconds = 0;

	UE_LOG(LogTemp, Log,
		TEXT("[TimerSubsystem] CampaignSave cleared"));
}

void UTimerSubsystem::RestartCampaignClock(bool bSaveImmediately)
{
	UCampaignSave* CS = CampaignSave.Get();
	if (!CS)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[TimerSubsystem] RestartCampaignClock: No CampaignSave set"));
		return;
	}

	const uint64 Now = UniverseTimeSeconds;

	CS->CampaignStartUniverseSeconds = Now;
	CS->CampaignElapsedAtAnchor = 0;
	CS->bInitialized = true;

	LastBroadcastTPlus = MAX_uint64;
	CachedCampaignTPlusSeconds = 0;

	if (bSaveImmediately)
	{
		if (CS->CampaignRowName.IsNone())
		{
			UE_LOG(LogTemp, Error,
				TEXT("[TimerSubsystem] RestartCampaignClock: CampaignRowName is None; cannot save"));
		}
		else
		{
			const auto* GI = Cast<USSWGameInstance>(GetGameInstance());
			const FString Slot = GI ? GI->GetCampaignSaveSlot(CS->CampaignRowName) : UCampaignSave::MakeSlotNameFromRowName(CS->CampaignRowName);
			constexpr int32 UserIndex = 0;

			const bool bOK = UGameplayStatics::SaveGameToSlot(CS, Slot, UserIndex);

			UE_LOG(LogTemp, Log,
				TEXT("[TimerSubsystem] RestartCampaignClock Saved slot=%s ok=%d"),
				*Slot,
				bOK ? 1 : 0);
		}
	}

	OnCampaignTPlusChanged.Broadcast(UniverseTimeSeconds, 0ULL);
}

void UTimerSubsystem::ManualMissionTick(float DeltaSeconds)
{
	if (MissionClockState != EMissionClockState::Running)
	{
		return;
	}

	MissionTimelineSeconds += (double)DeltaSeconds * MissionTimeScale;

	const int32 CurMissionSec = GetMissionTimeSecondsInt();

	if (CurMissionSec != LastMissionSecondBroadcast)
	{
		LastMissionSecondBroadcast = CurMissionSec;
		OnMissionSecond.Broadcast(CurMissionSec);
	}

	UE_LOG(LogTemp, VeryVerbose,
		TEXT("[TimerSubsystem] ManualMissionTick Time=%.3f MS=%d State=%d"),
		MissionTimelineSeconds,
		GetMissionTimeMS(),
		(int32)MissionClockState);
}
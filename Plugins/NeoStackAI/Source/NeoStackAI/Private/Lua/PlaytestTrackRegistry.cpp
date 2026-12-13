// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/PlaytestTrackRegistry.h"

#include "Components/SceneComponent.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Tools/NeoStackToolUtils.h"
#include "UObject/UnrealType.h"
#include "UnrealEdGlobals.h"

namespace
{
	constexpr double PlaytestTrackWallSlackSeconds = 5.0;

	bool PlaytestTrackReadNumeric(const FProperty* Property, const void* ValuePtr, double& OutValue)
	{
		if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
		{
			if (Numeric->IsFloatingPoint())
			{
				OutValue = Numeric->GetFloatingPointPropertyValue(ValuePtr);
				return true;
			}
			const bool bUnsigned = Property->IsA<FUInt64Property>() || Property->IsA<FUInt32Property>()
				|| Property->IsA<FUInt16Property>() || Property->IsA<FByteProperty>();
			OutValue = bUnsigned
				? static_cast<double>(Numeric->GetUnsignedIntPropertyValue(ValuePtr))
				: static_cast<double>(Numeric->GetSignedIntPropertyValue(ValuePtr));
			return true;
		}
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
		{
			OutValue = Bool->GetPropertyValue(ValuePtr) ? 1.0 : 0.0;
			return true;
		}
		return false;
	}
}

void NeoPlaytestTrack::SampleCell(const FColumn& Column, const FTarget& Target, FCell& OutCell)
{
	OutCell = FCell();
	AActor* Actor = Target.Actor.Get();
	if (!Actor)
	{
		return;
	}
	const USceneComponent* SceneTarget = Cast<USceneComponent>(Target.Component.Get());
	auto Component = [&Column, &Actor, SceneTarget]() -> double
	{
		FVector V = FVector::ZeroVector;
		switch (Column.Kind)
		{
		case EColumnKind::Location: V = SceneTarget ? SceneTarget->GetComponentLocation() : Actor->GetActorLocation(); break;
		case EColumnKind::Scale:    V = SceneTarget ? SceneTarget->GetComponentScale() : Actor->GetActorScale3D(); break;
		case EColumnKind::Velocity: V = SceneTarget ? SceneTarget->GetComponentVelocity() : Actor->GetVelocity(); break;
		default: break;
		}
		return Column.Axis == 0 ? V.X : Column.Axis == 1 ? V.Y : V.Z;
	};
	switch (Column.Kind)
	{
	case EColumnKind::Location:
	case EColumnKind::Scale:
	case EColumnKind::Velocity:
		OutCell.Kind = FCell::EKind::Number;
		OutCell.Number = Component();
		return;
	case EColumnKind::Rotation:
	{
		const FRotator R = SceneTarget ? SceneTarget->GetComponentRotation() : Actor->GetActorRotation();
		OutCell.Kind = FCell::EKind::Number;
		OutCell.Number = Column.Axis == 0 ? R.Pitch : Column.Axis == 1 ? R.Yaw : R.Roll;
		return;
	}
	case EColumnKind::Socket:
	{
		const USceneComponent* Scene = Cast<USceneComponent>(Target.Component.Get());
		if (!Scene)
		{
			Scene = Actor->GetRootComponent();
		}
		if (!Scene)
		{
			return;
		}
		const FVector V = Target.Socket.IsEmpty()
			? Scene->GetComponentLocation()
			: Scene->GetSocketLocation(FName(*Target.Socket));
		OutCell.Kind = FCell::EKind::Number;
		OutCell.Number = Column.Axis == 0 ? V.X : Column.Axis == 1 ? V.Y : V.Z;
		return;
	}
	case EColumnKind::Property:
	{
		UObject* Object = Target.Component.IsValid() ? static_cast<UObject*>(Target.Component.Get()) : Actor;
		const FProperty* Property = Object->GetClass()->FindPropertyByName(FName(*Column.Property));
		if (!Property)
		{
			return;
		}
		const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);
		double Number = 0.0;
		if (PlaytestTrackReadNumeric(Property, ValuePtr, Number))
		{
			OutCell.Kind = FCell::EKind::Number;
			OutCell.Number = Number;
			return;
		}
		OutCell.Kind = FCell::EKind::Text;
		OutCell.Text = NeoStackToolUtils::GetPropertyValueAsString(Object, const_cast<FProperty*>(Property), Object);
		return;
	}
	}
}

NeoPlaytestTrack::FRegistry& NeoPlaytestTrack::FRegistry::Get()
{
	static FRegistry Instance;
	return Instance;
}

bool NeoPlaytestTrack::FRegistry::ResolveTarget(FTrack& Track, FTarget& Target, UWorld* World, FString& OutStopReason)
{
	NeoPlaytestSel::FResolved Resolved;
	NeoPlaytestSel::FActorSelector Selector = Target.Selector;
	Selector.PIEInstance = Track.Spec.PIEInstance;
	const NeoPlaytestSel::EResolve Outcome = NeoPlaytestSel::ResolveActor(Selector, Resolved);
	if (Outcome == NeoPlaytestSel::EResolve::Ambiguous || Outcome == NeoPlaytestSel::EResolve::ComponentAmbiguous)
	{
		OutStopReason = TEXT("actor_ambiguous");
		return false;
	}
	if (Outcome != NeoPlaytestSel::EResolve::Ok || Resolved.World != World)
	{
		return false;
	}
	if (!Target.Socket.IsEmpty())
	{
		const USceneComponent* Scene = Cast<USceneComponent>(Resolved.Component ? Resolved.Component : Resolved.Actor->GetRootComponent());
		if (!Scene || !Scene->DoesSocketExist(FName(*Target.Socket)))
		{
			OutStopReason = TEXT("socket_not_found");
			return false;
		}
	}
	Target.Actor = Resolved.Actor;
	Target.Component = Resolved.Component;
	Target.bResolved = true;
	Target.bEverResolved = true;
	return true;
}

NeoPlaytestTrack::FTrack* NeoPlaytestTrack::FRegistry::Start(FTrackSpec&& Spec, FString& OutStatus, FString& OutError, TArray<AActor*>* OutCandidates)
{
	FWorldContext* Context = UE::NeoStack::Playtest::ResolvePIEWorldContext(Spec.PIEInstance);
	UWorld* World = Context ? Context->World() : nullptr;
	if (!World || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor() || GUnrealEd->ShouldEndPlayMap())
	{
		OutStatus = TEXT("no_pie");
		OutError = TEXT("No active Play In Editor session. Call playtest_start() first.");
		return nullptr;
	}
	int32 ActiveHere = 0;
	for (const TPair<FString, TUniquePtr<FTrack>>& Pair : Tracks)
	{
		if (Pair.Value->bActive && Pair.Value->Spec.PIEInstance.Get(0) == Spec.PIEInstance.Get(0))
		{
			++ActiveHere;
		}
	}
	if (ActiveHere >= MaxActivePerInstance)
	{
		OutStatus = TEXT("busy");
		OutError = FString::Printf(TEXT("%d tracks are already active for this PIE instance."), ActiveHere);
		return nullptr;
	}

	TUniquePtr<FTrack> Track = MakeUnique<FTrack>();
	Track->Spec = MoveTemp(Spec);
	Track->World = World;
	for (FTarget& Target : Track->Spec.Targets)
	{
		NeoPlaytestSel::FResolved Resolved;
		NeoPlaytestSel::FActorSelector Selector = Target.Selector;
		Selector.PIEInstance = Track->Spec.PIEInstance;
		const NeoPlaytestSel::EResolve Outcome = NeoPlaytestSel::ResolveActor(Selector, Resolved);
		if (Outcome == NeoPlaytestSel::EResolve::Ambiguous)
		{
			OutStatus = TEXT("actor_ambiguous");
			OutError = FString::Printf(TEXT("Track target '%s' matched %d PIE actors; expected exactly one."), *Target.DisplayName, Resolved.Candidates.Num());
			if (OutCandidates) { *OutCandidates = Resolved.Candidates; }
			return nullptr;
		}
		if (Outcome == NeoPlaytestSel::EResolve::ComponentAmbiguous || Outcome == NeoPlaytestSel::EResolve::ComponentNotFound)
		{
			OutStatus = Outcome == NeoPlaytestSel::EResolve::ComponentAmbiguous ? TEXT("component_ambiguous") : TEXT("component_not_found");
			OutError = FString::Printf(TEXT("Track target '%s': component selector matched %d components."), *Target.DisplayName, Resolved.ComponentCandidates.Num());
			return nullptr;
		}
		if (Outcome == NeoPlaytestSel::EResolve::NotFound)
		{
			if (!Track->Spec.bAllowLateSpawn)
			{
				OutStatus = TEXT("actor_not_found");
				OutError = FString::Printf(TEXT("Track target '%s' matched no PIE actor. Pass allow_late_spawn=true to wait for it."), *Target.DisplayName);
				return nullptr;
			}
			continue;
		}
		Target.Actor = Resolved.Actor;
		Target.Component = Resolved.Component;
		Target.bResolved = true;
		Target.bEverResolved = true;
		if (!Target.Socket.IsEmpty())
		{
			const USceneComponent* Scene = Cast<USceneComponent>(Resolved.Component ? Resolved.Component : Resolved.Actor->GetRootComponent());
			if (!Scene || !Scene->DoesSocketExist(FName(*Target.Socket)))
			{
				OutStatus = TEXT("socket_not_found");
				FString Names;
				if (Scene)
				{
					for (const FName& Name : Scene->GetAllSocketNames())
					{
						Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Name.ToString();
					}
				}
				OutError = FString::Printf(TEXT("Socket '%s' not found on %s. Available: %s"), *Target.Socket, *Target.DisplayName, *Names);
				return nullptr;
			}
		}
	}

	TrimStopped();
	Track->Id = FString::Printf(TEXT("trk_%d"), NextId++);
	Track->bActive = true;
	Track->T0 = World->GetTimeSeconds();
	Track->Frame0 = GFrameCounter;
	Track->WallStart = FPlatformTime::Seconds();
	Track->Series.SetNum(Track->Spec.Columns.Num());
	FTrack* Raw = Track.Get();
	Tracks.Add(Raw->Id, MoveTemp(Track));
	Order.Add(Raw->Id);
	EnsureHooks();
	OutStatus = TEXT("ok");
	return Raw;
}

NeoPlaytestTrack::FTrack* NeoPlaytestTrack::FRegistry::Find(const FString& Id)
{
	TUniquePtr<FTrack>* Found = Tracks.Find(Id);
	return Found ? Found->Get() : nullptr;
}

NeoPlaytestTrack::FTrack* NeoPlaytestTrack::FRegistry::Resolve(const FString& IdOrEmpty, FString& OutStatus, FString& OutError)
{
	if (!IdOrEmpty.IsEmpty())
	{
		FTrack* Found = Find(IdOrEmpty);
		if (!Found)
		{
			OutStatus = TEXT("unknown_track");
			OutError = FString::Printf(TEXT("No track with id '%s'."), *IdOrEmpty);
		}
		return Found;
	}
	FTrack* Live = nullptr;
	int32 LiveCount = 0;
	for (const TPair<FString, TUniquePtr<FTrack>>& Pair : Tracks)
	{
		if (Pair.Value->bActive)
		{
			Live = Pair.Value.Get();
			++LiveCount;
		}
	}
	if (LiveCount == 1)
	{
		return Live;
	}
	if (LiveCount == 0 && Tracks.Num() == 1)
	{
		return Tracks.CreateIterator()->Value.Get();
	}
	OutStatus = LiveCount == 0 ? TEXT("no_track") : TEXT("ambiguous_track");
	OutError = LiveCount == 0
		? TEXT("No track to target. Call playtest_track_start() first or pass id.")
		: TEXT("Several tracks are active. Pass id.");
	return nullptr;
}

void NeoPlaytestTrack::FRegistry::List(TArray<FTrack*>& Out)
{
	for (const FString& Id : Order)
	{
		if (FTrack* Track = Find(Id))
		{
			Out.Add(Track);
		}
	}
}

bool NeoPlaytestTrack::FRegistry::Stop(FTrack& Track, const FString& Reason)
{
	if (!Track.bActive)
	{
		return false;
	}
	Track.bActive = false;
	Track.StoppedReason = Reason;
	for (int32 TargetIndex = 0; TargetIndex < Track.Spec.Targets.Num(); ++TargetIndex)
	{
		FTarget& Target = Track.Spec.Targets[TargetIndex];
		if (Target.FirstNilSample != INDEX_NONE)
		{
			Track.Gaps.Add({ TargetIndex, Target.FirstNilSample, Track.Time.Num() - 1 });
			Target.FirstNilSample = INDEX_NONE;
		}
	}
	return true;
}

bool NeoPlaytestTrack::FRegistry::Forget(const FString& Id)
{
	FTrack* Track = Find(Id);
	if (!Track || Track->bActive)
	{
		return false;
	}
	Tracks.Remove(Id);
	Order.Remove(Id);
	return true;
}

void NeoPlaytestTrack::FRegistry::TrimStopped()
{
	int32 Stopped = 0;
	for (const TPair<FString, TUniquePtr<FTrack>>& Pair : Tracks)
	{
		Stopped += Pair.Value->bActive ? 0 : 1;
	}
	for (int32 I = 0; I < Order.Num() && Stopped > MaxRetainedStopped;)
	{
		FTrack* Track = Find(Order[I]);
		if (Track && !Track->bActive)
		{
			Tracks.Remove(Order[I]);
			Order.RemoveAt(I);
			--Stopped;
		}
		else
		{
			++I;
		}
	}
}

void NeoPlaytestTrack::FRegistry::EnsureHooks()
{
	if (bHooked)
	{
		return;
	}
	bHooked = true;
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FRegistry::Tick), 0.0f);
	EndPIEHandle = FEditorDelegates::EndPIE.AddRaw(this, &FRegistry::OnEndPIE);
	CancelPIEHandle = FEditorDelegates::CancelPIE.AddLambda([this]() { OnEndPIE(false); });
}

void NeoPlaytestTrack::FRegistry::ReleaseHooksIfIdle()
{
	if (!bHooked)
	{
		return;
	}
	for (const TPair<FString, TUniquePtr<FTrack>>& Pair : Tracks)
	{
		if (Pair.Value->bActive)
		{
			return;
		}
	}
	bHooked = false;
	TickHandle.Reset();
	FEditorDelegates::EndPIE.Remove(EndPIEHandle);
	FEditorDelegates::CancelPIE.Remove(CancelPIEHandle);
}

void NeoPlaytestTrack::FRegistry::OnEndPIE(bool)
{
	for (const TPair<FString, TUniquePtr<FTrack>>& Pair : Tracks)
	{
		Stop(*Pair.Value, TEXT("pie_ended"));
	}
}

bool NeoPlaytestTrack::FRegistry::Tick(float)
{
	TArray<FTrack*> Snapshot;
	List(Snapshot);
	for (FTrack* Track : Snapshot)
	{
		if (Track->bActive)
		{
			SampleTrack(*Track);
		}
	}
	ReleaseHooksIfIdle();
	return bHooked;
}

void NeoPlaytestTrack::FRegistry::SampleTrack(FTrack& Track)
{
	UWorld* World = Track.World.Get();
	// CR-012: the session reports playing during teardown; refuse to touch actors once the map is ending.
	if (!World || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor() || GUnrealEd->ShouldEndPlayMap() || World->bIsTearingDown)
	{
		Stop(Track, TEXT("pie_ended"));
		return;
	}
	if (FPlatformTime::Seconds() - Track.WallStart > Track.Spec.MaxSeconds + PlaytestTrackWallSlackSeconds)
	{
		Stop(Track, TEXT("wall_clock"));
		return;
	}
	if (++Track.TickCounter % Track.Spec.EveryNTicks != 0)
	{
		return;
	}
	const double T = World->GetTimeSeconds() - Track.T0;
	if (T <= Track.LastSampleTime)
	{
		return;
	}
	if (T >= Track.Spec.MaxSeconds)
	{
		Stop(Track, TEXT("max_seconds"));
		return;
	}

	const int32 SampleIndex = Track.Time.Num();
	for (int32 TargetIndex = 0; TargetIndex < Track.Spec.Targets.Num(); ++TargetIndex)
	{
		FTarget& Target = Track.Spec.Targets[TargetIndex];
		if (Target.bResolved && !Target.Actor.IsValid())
		{
			Target.bResolved = false;
			if (!Track.Spec.bAllowLateSpawn)
			{
				Stop(Track, TEXT("actor_destroyed"));
				return;
			}
		}
		if (!Target.bResolved)
		{
			FString StopReason;
			if (!ResolveTarget(Track, Target, World, StopReason))
			{
				if (!StopReason.IsEmpty())
				{
					Stop(Track, StopReason);
					return;
				}
				if (Target.FirstNilSample == INDEX_NONE)
				{
					Target.FirstNilSample = SampleIndex;
				}
			}
			else if (Target.FirstNilSample != INDEX_NONE)
			{
				Track.Gaps.Add({ TargetIndex, Target.FirstNilSample, SampleIndex - 1 });
				Target.FirstNilSample = INDEX_NONE;
			}
		}
	}

	Track.Time.Add(T);
	Track.Frame.Add(GFrameCounter);
	Track.LastSampleTime = T;
	for (int32 ColumnIndex = 0; ColumnIndex < Track.Spec.Columns.Num(); ++ColumnIndex)
	{
		const FColumn& Column = Track.Spec.Columns[ColumnIndex];
		FCell Cell;
		SampleCell(Column, Track.Spec.Targets[Column.TargetIndex], Cell);
		Track.Series[ColumnIndex].Add(MoveTemp(Cell));
	}
	if (Track.Time.Num() >= Track.Spec.MaxSamples)
	{
		Stop(Track, TEXT("max_samples"));
	}
}

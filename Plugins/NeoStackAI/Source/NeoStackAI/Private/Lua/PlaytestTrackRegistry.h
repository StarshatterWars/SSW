// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "Lua/PlaytestSelectors.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class UActorComponent;
class UWorld;

namespace NeoPlaytestTrack
{
	enum class EColumnKind : uint8
	{
		Property,
		Location,
		Rotation,
		Scale,
		Velocity,
		Socket,
	};

	struct FCell
	{
		// Not `Nil`: that is a macro on macOS (objc.h) and breaks the parse.
		enum class EKind : uint8 { Empty, Number, Text };
		EKind Kind = EKind::Empty;
		double Number = 0.0;
		FString Text;
	};

	struct FTarget
	{
		NeoPlaytestSel::FActorSelector Selector;
		FString DisplayName;
		FString Socket;
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UActorComponent> Component;
		bool bResolved = false;
		bool bEverResolved = false;
		int32 FirstNilSample = INDEX_NONE;
	};

	struct FColumn
	{
		FString Name;
		EColumnKind Kind = EColumnKind::Property;
		FString Property;
		int32 TargetIndex = 0;
		int32 Axis = 0;
		FString Type;
	};

	struct FGap
	{
		int32 TargetIndex = 0;
		int32 FromSample = 0;
		int32 ToSample = 0;
	};

	struct FTrackSpec
	{
		TOptional<int32> PIEInstance;
		TArray<FTarget> Targets;
		TArray<FColumn> Columns;
		int32 EveryNTicks = 1;
		int32 MaxSamples = 600;
		double MaxSeconds = 30.0;
		bool bAllowLateSpawn = false;
		FString Name;
	};

	struct FTrack
	{
		FString Id;
		FTrackSpec Spec;
		bool bActive = false;
		FString StoppedReason;
		double T0 = 0.0;
		uint64 Frame0 = 0;
		double WallStart = 0.0;
		double LastSampleTime = -1.0;
		int32 TickCounter = 0;
		TWeakObjectPtr<UWorld> World;
		TArray<double> Time;
		TArray<uint64> Frame;
		TArray<TArray<FCell>> Series;
		TArray<FGap> Gaps;
	};

	class FRegistry
	{
	public:
		static FRegistry& Get();

		FTrack* Start(FTrackSpec&& Spec, FString& OutStatus, FString& OutError, TArray<AActor*>* OutCandidates = nullptr);
		FTrack* Find(const FString& Id);
		FTrack* Resolve(const FString& IdOrEmpty, FString& OutStatus, FString& OutError);
		void List(TArray<FTrack*>& Out);
		bool Stop(FTrack& Track, const FString& Reason);
		bool Forget(const FString& Id);

		static constexpr int32 MaxColumns = 64;
		static constexpr int32 MaxTargets = 32;
		static constexpr int32 MaxActivePerInstance = 8;
		static constexpr int32 MaxRetainedStopped = 16;

	private:
		FRegistry() = default;
		bool Tick(float DeltaTime);
		void SampleTrack(FTrack& Track);
		bool ResolveTarget(FTrack& Track, FTarget& Target, UWorld* World, FString& OutStopReason);
		void EnsureHooks();
		void ReleaseHooksIfIdle();
		void OnEndPIE(bool bIsSimulating);
		void TrimStopped();

		TMap<FString, TUniquePtr<FTrack>> Tracks;
		TArray<FString> Order;
		int32 NextId = 1;
		bool bHooked = false;
		FTSTicker::FDelegateHandle TickHandle;
		FDelegateHandle EndPIEHandle;
		FDelegateHandle CancelPIEHandle;
	};

	void SampleCell(const FColumn& Column, const FTarget& Target, FCell& OutCell);
}

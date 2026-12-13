// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Mover 2.0 integration: PIE-time verification sampler (coroutine yield over
// N editor frames) and the self-seeding editor-world fixture helpers.

#ifndef WITH_NSAI_MOVER_INTEGRATION
#define WITH_NSAI_MOVER_INTEGRATION 0
#endif
#if WITH_NSAI_MOVER_INTEGRATION

#include "MoverExtensionBinding.h"

#include "Misc/EngineVersionComparison.h"
#include "MoverComponent.h"
#include "MoverTypes.h"
#include "MovementMode.h"
#include "MoverSimulationTypes.h"
#include "MoverDataModelTypes.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Backends/MoverStandaloneLiaison.h"
#include "Backends/MoverBackendLiaison.h"

#include "Lua/LuaActorResolver.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/LuaStr.h"

#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/Guid.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UnrealEdGlobals.h"

namespace
{
	constexpr int32 MaxSampleFrames = 600;

	struct FMoverSample
	{
		int32 Frame = 0;
		double SimTimeMs = 0.0;
		int32 ServerFrame = INDEX_NONE;
		FString Mode;
		FVector Velocity = FVector::ZeroVector;
		double Speed = 0.0;
		FVector Location = FVector::ZeroVector;
	};

	FMoverSample CaptureSample(UMoverComponent* Comp, int32 Frame)
	{
		FMoverSample Sample;
		Sample.Frame = Frame;
		const FMoverTimeStep& TimeStep = Comp->GetLastTimeStep();
		Sample.SimTimeMs = TimeStep.BaseSimTimeMs;
		Sample.ServerFrame = TimeStep.ServerFrame;
		Sample.Mode = Comp->GetMovementModeName().ToString();
		Sample.Velocity = Comp->GetVelocity();
		Sample.Speed = Sample.Velocity.Size();
		if (const FMoverDefaultSyncState* DefaultState = Comp->GetSyncState().SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			Sample.Location = DefaultState->GetLocation_WorldSpace();
		}
		else if (const AActor* Owner = Comp->GetOwner())
		{
			Sample.Location = Owner->GetActorLocation();
		}
		return Sample;
	}

	sol::table SampleToTable(sol::state_view Lua, const FMoverSample& Sample)
	{
		using namespace NSAIMoverExtension;
		sol::table Table = Lua.create_table();
		Table["frame"] = Sample.Frame;
		Table["sim_time_ms"] = Sample.SimTimeMs;
		Table["server_frame"] = Sample.ServerFrame;
		Table["mode"] = NeoLuaStr::ToStdString(Sample.Mode);
		Table["velocity"] = MakeVectorTable(Lua, Sample.Velocity);
		Table["speed"] = Sample.Speed;
		Table["location"] = MakeVectorTable(Lua, Sample.Location);
		return Table;
	}

	sol::table BuildSampleResult(sol::state_view Lua, const TArray<FMoverSample>& Samples, int32 FramesElapsed, int32 FramesRequested, int32 Every, bool bEndedEarly)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = !bEndedEarly;
		if (bEndedEarly)
		{
			Result["status"] = "pie_ended";
			Result["error"] = "PIE ended or the Mover component was destroyed before sampling finished.";
			Result["message"] = "PIE ended or the Mover component was destroyed before sampling finished.";
		}
		Result["frames"] = FramesElapsed;
		Result["requested"] = FramesRequested;
		Result["every"] = Every;
		sol::table SampleTable = Lua.create_table();
		for (int32 Index = 0; Index < Samples.Num(); ++Index)
		{
			SampleTable[Index + 1] = SampleToTable(Lua, Samples[Index]);
		}
		Result["samples"] = SampleTable;
		Result["sample_count"] = Samples.Num();
		if (Samples.Num() > 0)
		{
			Result["first"] = SampleToTable(Lua, Samples[0]);
			Result["last"] = SampleToTable(Lua, Samples.Last());
			Result["speed_delta"] = Samples.Last().Speed - Samples[0].Speed;
			Result["mode_changed"] = Samples.Last().Mode != Samples[0].Mode;
			double MaxSpeed = 0.0;
			TArray<FString> Modes;
			for (const FMoverSample& Sample : Samples)
			{
				MaxSpeed = FMath::Max(MaxSpeed, Sample.Speed);
				Modes.AddUnique(Sample.Mode);
			}
			Result["max_speed"] = MaxSpeed;
			sol::table ModeTable = Lua.create_table();
			for (int32 Index = 0; Index < Modes.Num(); ++Index)
			{
				ModeTable[Index + 1] = NeoLuaStr::ToStdString(Modes[Index]);
			}
			Result["modes_seen"] = ModeTable;
		}
		return Result;
	}

	// Raw lua_CFunction so the coroutine can yield through AwaitAsync (sol
	// bound functions cannot yield). Mirrors playtest_wait_frames.
	int MoverSampleLuaCFunc(lua_State* L)
	{
		using namespace NSAIMoverExtension;
		sol::state_view Lua(L);
		if (lua_gettop(L) < 1)
		{
			sol::stack::push(L, MakeFailure(Lua, TEXT("invalid_request"), TEXT("mover_sample(target, {frames=, every=}) requires a target.")));
			return 1;
		}
		const sol::object Target = sol::stack::get<sol::object>(L, 1);
		int32 Frames = 10;
		int32 Every = 1;
		if (lua_gettop(L) >= 2 && lua_istable(L, 2))
		{
			sol::table Opts(L, 2);
			Frames = static_cast<int32>(Opts.get_or("frames", 10));
			Every = static_cast<int32>(Opts.get_or("every", 1));
		}
		else if (lua_gettop(L) >= 2 && lua_isnumber(L, 2))
		{
			// mover_sample(target, 15) shorthand for {frames=15}.
			Frames = static_cast<int32>(lua_tonumber(L, 2));
		}
		Frames = FMath::Clamp(Frames, 1, MaxSampleFrames);
		Every = FMath::Clamp(Every, 1, Frames);

		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error) || !CanQueueOnMover(Resolved.Component, Status, Error))
		{
			sol::stack::push(L, MakeFailure(Lua, Status, Error));
			return 1;
		}
		if (GUnrealEd && GUnrealEd->ShouldEndPlayMap())
		{
			sol::stack::push(L, MakeFailure(Lua, TEXT("pie_ending"), TEXT("PIE is ending; mover_sample refuses to observe a tearing-down world.")));
			return 1;
		}

		const TWeakObjectPtr<UMoverComponent> WeakComponent(Resolved.Component);
		return UE::NeoStack::Lua::AwaitAsync(L,
			[WeakComponent, Frames, Every](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation> SharedContinuation =
					MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));
				const TSharedRef<TArray<FMoverSample>> Samples = MakeShared<TArray<FMoverSample>>();
				const TSharedRef<int32> Elapsed = MakeShared<int32>(0);

				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda([WeakComponent, Frames, Every, SharedContinuation, Samples, Elapsed](float) -> bool
					{
						UMoverComponent* Comp = WeakComponent.Get();
						const bool bEnding = !Comp || !IsMoverPlaying(Comp) || (GUnrealEd && GUnrealEd->ShouldEndPlayMap());
						if (!bEnding)
						{
							++(*Elapsed);
							if ((*Elapsed % Every) == 0 || *Elapsed == Frames)
							{
								Samples->Add(CaptureSample(Comp, *Elapsed));
							}
						}
						if (bEnding || *Elapsed >= Frames)
						{
							const int32 FramesElapsed = *Elapsed;
							(*SharedContinuation)([Samples, FramesElapsed, Frames, Every, bEnding](lua_State* CoroL) -> int
							{
								sol::state_view CoroLua(CoroL);
								sol::stack::push(CoroL, BuildSampleResult(CoroLua, *Samples, FramesElapsed, Frames, Every, bEnding));
								return 1;
							});
							return false;
						}
						return true;
					}),
					0.0f);
			});
	}

	UWorld* GetEditorWorldForFixtures(FString& OutError)
	{
		if (!GEditor || GEditor->PlayWorld)
		{
			OutError = TEXT("Fixtures are created in the editor world; stop PIE first (playtest_stop()).");
			return nullptr;
		}
		UWorld* World = GEditor->GetEditorWorldContext().World();
		if (!World)
		{
			OutError = TEXT("No editor world is loaded.");
		}
		return World;
	}

	// Reads an optional string key. Uses sol::optional instead of
	// get_or<std::string>(key, std::string) because sol2 has two get_or
	// overloads that are both exact matches for a std::string default
	// (C2668 ambiguous call); a nil/absent/non-string key leaves InOut alone.
	void ReadOptionalString(const sol::table& Opts, const char* Key, FString& InOut)
	{
		const sol::optional<std::string> Value = Opts[Key];
		if (Value.has_value())
		{
			InOut = NeoLuaStr::ToFString(Value.value());
		}
	}

	bool ReadVector(const sol::object& Value, FVector& Out, FString& OutError)
	{
		if (!Value.valid() || Value == sol::lua_nil)
		{
			return true;
		}
		if (Value.get_type() != sol::type::table)
		{
			OutError = TEXT("location must be a {x=,y=,z=} table.");
			return false;
		}
		const sol::table Table = Value.as<sol::table>();
		const double X = Table.get_or("x", Out.X);
		const double Y = Table.get_or("y", Out.Y);
		const double Z = Table.get_or("z", Out.Z);
		if (!FMath::IsFinite(X) || !FMath::IsFinite(Y) || !FMath::IsFinite(Z))
		{
			OutError = TEXT("location components must be finite numbers.");
			return false;
		}
		Out = FVector(X, Y, Z);
		return true;
	}
}

void NSAIMoverExtension::BindMoverVerifyLua(sol::state& Lua, FLuaSessionData& Session)
{
	lua_State* L = Lua.lua_state();
	lua_pushcclosure(L, &MoverSampleLuaCFunc, 0);
	lua_setglobal(L, "mover_sample");

	Lua.set_function("mover_create_test_actor", [&Session](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FString Error;
		UWorld* World = GetEditorWorldForFixtures(Error);
		if (!World)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_create_test_actor -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("no_editor_world"), Error);
		}

		FString Label = FString::Printf(TEXT("MoverTestActor_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short).Left(8));
		FVector Location(0.0, 0.0, 200.0);
		FString MoverClassName = TEXT("CharacterMoverComponent");
		FString BackendClassName = TEXT("MoverStandaloneLiaisonComponent");
		FString StartingMode = TEXT("Flying");
		bool bFloor = false;
		double CapsuleRadius = 34.0;
		double CapsuleHalfHeight = 88.0;
		TArray<TPair<FName, FString>> RequestedModes;
		bool bModesGiven = false;
		if (OptsOpt.has_value())
		{
			const sol::table Opts = OptsOpt.value();
			ReadOptionalString(Opts, "name", Label);
			if (!ReadVector(Opts["location"], Location, Error))
			{
				return MakeFailure(LuaView, TEXT("invalid_request"), Error);
			}
			ReadOptionalString(Opts, "mover_class", MoverClassName);
			ReadOptionalString(Opts, "backend", BackendClassName);
			ReadOptionalString(Opts, "starting_mode", StartingMode);
			bFloor = Opts.get_or("floor", false);
			CapsuleRadius = Opts.get_or("capsule_radius", CapsuleRadius);
			CapsuleHalfHeight = Opts.get_or("capsule_half_height", CapsuleHalfHeight);
			const sol::object ModesValue = Opts["modes"];
			if (ModesValue.valid() && ModesValue != sol::lua_nil)
			{
				if (ModesValue.get_type() != sol::type::table)
				{
					return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("modes must be a table of {ModeName='ModeClass'} pairs."));
				}
				bModesGiven = true;
				for (const auto& Pair : ModesValue.as<sol::table>())
				{
					if (!Pair.first.is<std::string>() || !Pair.second.is<std::string>())
					{
						return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("modes must be a table of {ModeName='ModeClass'} string pairs."));
					}
					RequestedModes.Add(TPair<FName, FString>(FName(*NeoLuaStr::ToFString(Pair.first.as<std::string>())), NeoLuaStr::ToFString(Pair.second.as<std::string>())));
				}
			}
		}
		if (Label.IsEmpty())
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("name must not be empty."));
		}
		if (!FMath::IsFinite(CapsuleRadius) || !FMath::IsFinite(CapsuleHalfHeight) || CapsuleRadius <= 0.0 || CapsuleHalfHeight < CapsuleRadius)
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("capsule_radius must be > 0 and capsule_half_height >= capsule_radius."));
		}
		if (NeoLuaActor::FindByLabel(World, Label))
		{
			return MakeFailure(LuaView, TEXT("exists"), FString::Printf(TEXT("An actor labelled '%s' already exists; pick another name or call mover_destroy_test_actor first."), *Label));
		}
		UClass* MoverClass = FindMoverClass(MoverClassName, UMoverComponent::StaticClass());
		if (!MoverClass || MoverClass->HasAnyClassFlags(CLASS_Abstract))
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("mover_class '%s' must be a concrete UMoverComponent subclass (e.g. 'CharacterMoverComponent' or 'MoverComponent')."), *MoverClassName));
		}
		const UClass* BackendInterface = FindObject<UClass>(nullptr, TEXT("/Script/Mover.MoverBackendLiaisonInterface"));
		UClass* BackendClass = FindMoverClass(BackendClassName, UActorComponent::StaticClass());
		if (!BackendClass || BackendClass->HasAnyClassFlags(CLASS_Abstract) || (BackendInterface && !BackendClass->ImplementsInterface(BackendInterface)))
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("backend '%s' must be a component class implementing MoverBackendLiaisonInterface (e.g. 'MoverStandaloneLiaisonComponent', 'MoverNetworkPredictionLiaisonComponent')."), *BackendClassName));
		}
		if (!bModesGiven && !MoverClass->IsChildOf(UCharacterMoverComponent::StaticClass()))
		{
			// A plain UMoverComponent has no default modes; CharacterMover ships
			// Walking/Falling/Flying from its constructor (CharacterMoverComponent.cpp:27-35).
			RequestedModes.Add(TPair<FName, FString>(FName(TEXT("Walking")), TEXT("WalkingMode")));
			RequestedModes.Add(TPair<FName, FString>(FName(TEXT("Falling")), TEXT("FallingMode")));
			RequestedModes.Add(TPair<FName, FString>(FName(TEXT("Flying")), TEXT("FlyingMode")));
		}
		TArray<TPair<FName, UClass*>> ModeClasses;
		for (const TPair<FName, FString>& Requested : RequestedModes)
		{
			UClass* ModeClass = FindMoverClass(Requested.Value, UBaseMovementMode::StaticClass());
			if (!ModeClass || ModeClass->HasAnyClassFlags(CLASS_Abstract))
			{
				return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("Mode '%s': '%s' is not a concrete UBaseMovementMode class (see mover_catalog('modes'))."), *Requested.Key.ToString(), *Requested.Value));
			}
			if (Requested.Key.IsNone())
			{
				return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("Mode names must not be empty."));
			}
			ModeClasses.Add(TPair<FName, UClass*>(Requested.Key, ModeClass));
		}
		// Validate before mutate: the final mode set is the class defaults
		// (CharacterMover ships Walking/Falling/Flying, CharacterMoverComponent.cpp:29-31)
		// plus every requested mode, so starting_mode can be checked before any
		// actor is spawned inside the transaction.
		TArray<FName> FinalModeNames;
		if (const UMoverComponent* MoverDefaults = MoverClass->GetDefaultObject<UMoverComponent>())
		{
			MoverDefaults->MovementModes.GetKeys(FinalModeNames);
		}
		for (const TPair<FName, UClass*>& Mode : ModeClasses)
		{
			FinalModeNames.AddUnique(Mode.Key);
		}
		const FName StartingName(*StartingMode);
		if (StartingName.IsNone() || !FinalModeNames.Contains(StartingName))
		{
			TArray<FString> NameStrings;
			for (const FName& Name : FinalModeNames)
			{
				NameStrings.Add(Name.ToString());
			}
			Session.Log(FString::Printf(TEXT("[FAIL] mover_create_test_actor -> starting mode '%s' missing"), *StartingMode));
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("starting_mode '%s' is not one of the fixture's modes (%s)."), *StartingMode, *FString::Join(NameStrings, TEXT(", "))));
		}
		UStaticMesh* FloorMesh = nullptr;
		if (bFloor)
		{
			FloorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			if (!FloorMesh)
			{
				return MakeFailure(LuaView, TEXT("fixture_missing"), TEXT("/Engine/BasicShapes/Cube could not be loaded for the floor."));
			}
		}

		const FScopedTransaction Transaction(NSLOCTEXT("NeoStackMover", "CreateTestActor", "Mover: Create Test Actor"));
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags = RF_Transactional;
		SpawnParams.OverrideLevel = World->PersistentLevel;
		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Location), SpawnParams);
		if (!Actor)
		{
			Session.Log(TEXT("[FAIL] mover_create_test_actor -> SpawnActor failed"));
			return MakeFailure(LuaView, TEXT("engine_refused"), TEXT("SpawnActor returned null."));
		}
		Actor->SetActorLabel(Label);

		UCapsuleComponent* Capsule = NewObject<UCapsuleComponent>(Actor, TEXT("CollisionCapsule"), RF_Transactional);
		Capsule->InitCapsuleSize(static_cast<float>(CapsuleRadius), static_cast<float>(CapsuleHalfHeight));
		Capsule->SetCollisionProfileName(UCollisionProfile::Pawn_ProfileName);
		Capsule->SetMobility(EComponentMobility::Movable);
		Actor->SetRootComponent(Capsule);
		Actor->AddInstanceComponent(Capsule);
		Capsule->RegisterComponent();
		Actor->SetActorLocation(Location);

		UMoverComponent* Mover = NewObject<UMoverComponent>(Actor, MoverClass, TEXT("MoverComponent"), RF_Transactional);
		Mover->BackendClass = BackendClass;
		Actor->AddInstanceComponent(Mover);
		Mover->RegisterComponent();

		for (const TPair<FName, UClass*>& Mode : ModeClasses)
		{
			UObject* NewMode = nullptr;
			if (!AddMovementModeAuthored(Mover, Mode.Key, Mode.Value, TArray<FStagedObjectEdit>(), true, NewMode, Error))
			{
				// Do not leave a half-built fixture under the requested label.
				World->DestroyActor(Actor);
				Session.Log(FString::Printf(TEXT("[FAIL] mover_create_test_actor -> mode %s: %s"), *Mode.Key.ToString(), *Error));
				return MakeFailure(LuaView, TEXT("engine_refused"), Error);
			}
		}
		Mover->StartingMovementMode = StartingName;
		NotifyMovementModesChanged(Mover);

		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["actor"] = NeoLuaStr::ToStdString(Actor->GetName());
		Result["path"] = NeoLuaStr::ToStdString(Actor->GetPathName());
		Result["label"] = NeoLuaStr::ToStdString(Label);
		Result["component_path"] = NeoLuaStr::ToStdString(Mover->GetPathName());
		Result["component_name"] = NeoLuaStr::ToStdString(Mover->GetName());
		Result["mover_class"] = NeoLuaStr::ToStdString(MoverClass->GetName());
		Result["backend_class"] = NeoLuaStr::ToStdString(BackendClass->GetName());
		Result["starting_mode"] = NeoLuaStr::ToStdString(StartingMode);
		Result["mode_count"] = Mover->MovementModes.Num();
		Result["location"] = MakeVectorTable(LuaView, Location);

		if (bFloor)
		{
			AStaticMeshActor* Floor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Location - FVector(0.0, 0.0, CapsuleHalfHeight + 100.0)), SpawnParams);
			if (Floor)
			{
				Floor->SetActorLabel(Label + TEXT("_Floor"));
				Floor->GetStaticMeshComponent()->SetStaticMesh(FloorMesh);
				Floor->SetActorScale3D(FVector(50.0, 50.0, 1.0));
				Result["floor_actor"] = NeoLuaStr::ToStdString(Floor->GetName());
				Result["floor_label"] = NeoLuaStr::ToStdString(Label + TEXT("_Floor"));
			}
		}
		Session.Log(FString::Printf(TEXT("[OK] mover_create_test_actor -> %s (%s, backend %s, %d modes, starting %s)"), *Label, *MoverClass->GetName(), *BackendClass->GetName(), Mover->MovementModes.Num(), *StartingMode));
		return Result;
	});

	Lua.set_function("mover_destroy_test_actor", [&Session](const std::string& Id, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FString Error;
		UWorld* World = GetEditorWorldForFixtures(Error);
		if (!World)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_destroy_test_actor -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("no_editor_world"), Error);
		}
		const FString Selector = NeoLuaStr::ToFString(Id);
		AActor* Actor = nullptr;
		if (Selector.Contains(TEXT(".")) || Selector.Contains(TEXT(":")))
		{
			Actor = Cast<AActor>(StaticFindObject(AActor::StaticClass(), nullptr, *Selector, EFindObjectFlags::None));
		}
		if (!Actor)
		{
			Actor = NeoLuaActor::FindByNameOrLabel(World, Selector);
		}
		if (!Actor || Actor->GetWorld() != World)
		{
			return MakeFailure(LuaView, TEXT("actor_not_found"), FString::Printf(TEXT("No editor-world actor '%s'."), *Selector));
		}
		AActor* Floor = NeoLuaActor::FindByLabel(World, Actor->GetActorLabel(false) + TEXT("_Floor"));
		const FScopedTransaction Transaction(NSLOCTEXT("NeoStackMover", "DestroyTestActor", "Mover: Destroy Test Actor"));
		int32 Destroyed = 0;
		if (World->EditorDestroyActor(Actor, true))
		{
			++Destroyed;
		}
		if (Floor && World->EditorDestroyActor(Floor, true))
		{
			++Destroyed;
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = Destroyed > 0;
		Result["destroyed"] = Destroyed;
		Session.Log(FString::Printf(TEXT("[OK] mover_destroy_test_actor(%s) -> %d actors"), *Selector, Destroyed));
		return Result;
	});
}

#endif // WITH_NSAI_MOVER_INTEGRATION

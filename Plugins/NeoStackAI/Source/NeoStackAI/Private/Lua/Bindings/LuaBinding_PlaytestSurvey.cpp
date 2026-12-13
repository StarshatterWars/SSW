// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Lua/PlaytestSelectors.h"

#include "AIController.h"
#include "BrainComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/BlockingVolume.h"
#include "Engine/LevelBounds.h"
#include "Engine/LevelStreamingVolume.h"
#include "Engine/TriggerBase.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameState.h"
#include "GameFramework/KillZVolume.h"
#include "GameFramework/PainCausingVolume.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PhysicsVolume.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "UnrealEdGlobals.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	constexpr int32 SurveyMaxTargets = 16;
	constexpr float SurveyFocusTraceLength = 1000.0f;
	constexpr int32 SurveyMaxOverlaps = 10;
	constexpr int32 SurveyMaxPlayerStarts = 10;
	constexpr float SurveyCapsuleRadius = 34.0f;
	constexpr float SurveyCapsuleHalfHeight = 88.0f;
	constexpr float SurveyPushStep = 50.0f;
	constexpr int32 SurveyPushSteps = 10;
	constexpr float SurveyDefaultEyeHeight = 64.0f;
	constexpr float SurveyHazardNearRadius = 200.0f;

	struct FSurveyOptions
	{
		TOptional<int32> PIEInstance;
		TSet<FString> Include;
		TArray<NeoPlaytestSel::FActorSelector> Targets;
		TArray<FString> TargetNames;
		int32 MaxClasses = 40;
		int32 MaxExamples = 3;
		FString ClassFilter;
		double HazardRadius = 3000.0;
		int32 MaxHazards = 15;
		double InteractionDistance = 150.0;
		bool bWithPaths = false;
	};

	struct FSurveyHazard
	{
		AActor* Actor = nullptr;
		FString Kind;
		bool bEngine = false;
		TArray<FString> Evidence;
		double Distance = 0.0;
	};

	sol::table SurveyFail(sol::state_view Lua, const FString& Status, const FString& Message)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["status"] = TCHAR_TO_UTF8(*Status);
		Result["message"] = TCHAR_TO_UTF8(*Message);
		return Result;
	}

	bool SurveyHas(const sol::table& Opts, const char* Key)
	{
		const sol::object Value = Opts[Key];
		return Value.valid() && Value != sol::lua_nil;
	}

	bool SurveyReadNumber(const sol::table& Opts, const char* Key, double Min, double Max, double& InOut, FString& Error)
	{
		if (!SurveyHas(Opts, Key))
		{
			return true;
		}
		const sol::object Value = Opts[Key];
		if (!Value.is<double>())
		{
			Error = FString::Printf(TEXT("%s must be a number."), UTF8_TO_TCHAR(Key));
			return false;
		}
		const double V = Value.as<double>();
		if (!FMath::IsFinite(V) || V < Min || V > Max)
		{
			Error = FString::Printf(TEXT("%s must be between %g and %g."), UTF8_TO_TCHAR(Key), Min, Max);
			return false;
		}
		InOut = V;
		return true;
	}

	bool SurveyParse(const sol::table& Opts, FSurveyOptions& Out, FString& Error)
	{
		if (!NeoPlaytestSel::ReadPIEInstance(Opts, Out.PIEInstance, Error))
		{
			return false;
		}
		static const TCHAR* const Known[] = {
			TEXT("census"), TEXT("player"), TEXT("game"), TEXT("hazards"), TEXT("bounds"),
			TEXT("focus"), TEXT("vantages"), TEXT("reachability"), TEXT("visibility") };
		if (SurveyHas(Opts, "include"))
		{
			const sol::object IncObj = Opts["include"];
			if (!IncObj.is<sol::table>())
			{
				Error = TEXT("include must be an array of section names.");
				return false;
			}
			for (const auto& Pair : IncObj.as<sol::table>())
			{
				if (!Pair.second.is<std::string>())
				{
					Error = TEXT("include must contain only section-name strings.");
					return false;
				}
				const FString Name = NeoLuaStr::ToFString(Pair.second.as<std::string>()).ToLower();
				bool bKnown = false;
				for (const TCHAR* K : Known)
				{
					bKnown |= Name == K;
				}
				if (!bKnown)
				{
					Error = FString::Printf(TEXT("Unknown survey section '%s'."), *Name);
					return false;
				}
				Out.Include.Add(Name);
			}
		}
		if (SurveyHas(Opts, "targets"))
		{
			const sol::object TObj = Opts["targets"];
			if (!TObj.is<sol::table>())
			{
				Error = TEXT("targets must be an array of actor selectors.");
				return false;
			}
			for (const auto& Pair : TObj.as<sol::table>())
			{
				if (!Pair.second.is<sol::table>())
				{
					Error = TEXT("targets must contain selector tables.");
					return false;
				}
				if (Out.Targets.Num() >= SurveyMaxTargets)
				{
					Error = FString::Printf(TEXT("At most %d targets are allowed."), SurveyMaxTargets);
					return false;
				}
				NeoPlaytestSel::FActorSelector Selector;
				if (!NeoPlaytestSel::ParseActorSelector(Pair.second.as<sol::table>(), Selector, Error))
				{
					return false;
				}
				if (!Selector.HasActorSelector())
				{
					Error = TEXT("Each target requires actor, label, class, or tag.");
					return false;
				}
				Selector.PIEInstance = Out.PIEInstance;
				Out.TargetNames.Add(!Selector.Label.IsEmpty() ? Selector.Label : !Selector.Actor.IsEmpty() ? Selector.Actor
					: !Selector.Class.IsEmpty() ? Selector.Class : Selector.Tag);
				Out.Targets.Add(Selector);
			}
		}
		if (Out.Include.Num() == 0)
		{
			for (const TCHAR* K : Known)
			{
				Out.Include.Add(K);
			}
			if (Out.Targets.Num() == 0)
			{
				Out.Include.Remove(TEXT("vantages"));
				Out.Include.Remove(TEXT("reachability"));
				Out.Include.Remove(TEXT("visibility"));
			}
		}
		double D = 0.0;
		if (SurveyHas(Opts, "census"))
		{
			const sol::object C = Opts["census"];
			if (!C.is<sol::table>())
			{
				Error = TEXT("census must be a table.");
				return false;
			}
			const sol::table T = C.as<sol::table>();
			D = Out.MaxClasses;
			if (!SurveyReadNumber(T, "max_classes", 1, 200, D, Error)) return false;
			Out.MaxClasses = static_cast<int32>(D);
			D = Out.MaxExamples;
			if (!SurveyReadNumber(T, "max_examples", 0, 10, D, Error)) return false;
			Out.MaxExamples = static_cast<int32>(D);
			Out.ClassFilter = NeoLuaStr::ToFString(T.get_or<std::string>("class_filter", ""));
		}
		if (SurveyHas(Opts, "hazards"))
		{
			const sol::object H = Opts["hazards"];
			if (!H.is<sol::table>())
			{
				Error = TEXT("hazards must be a table.");
				return false;
			}
			const sol::table T = H.as<sol::table>();
			if (!SurveyReadNumber(T, "radius", 100, 100000, Out.HazardRadius, Error)) return false;
			D = Out.MaxHazards;
			if (!SurveyReadNumber(T, "max", 1, 50, D, Error)) return false;
			Out.MaxHazards = static_cast<int32>(D);
		}
		if (SurveyHas(Opts, "reachability"))
		{
			const sol::object R = Opts["reachability"];
			if (R.is<sol::table>())
			{
				const sol::object WP = R.as<sol::table>()["with_paths"];
				Out.bWithPaths = WP.is<bool>() && WP.as<bool>();
			}
		}
		return SurveyReadNumber(Opts, "interaction_distance", 10, 5000, Out.InteractionDistance, Error);
	}

	sol::table SurveyBounds(sol::state_view Lua, const FVector& Origin, const FVector& Extent)
	{
		sol::table T = Lua.create_table();
		T["origin"] = NeoPlaytestSel::MakeVectorTable(Lua, Origin);
		T["extent"] = NeoPlaytestSel::MakeVectorTable(Lua, Extent);
		return T;
	}

	bool SurveyNameHasToken(const FString& Haystack, std::initializer_list<const TCHAR*> Tokens)
	{
		for (const TCHAR* Token : Tokens)
		{
			if (Haystack.Contains(Token, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	bool SurveyClassify(AActor* Actor, FSurveyHazard& Out)
	{
		FString Names = Actor->GetName() + TEXT(" ") + Actor->GetClass()->GetName();
#if WITH_EDITOR
		Names += TEXT(" ") + Actor->GetActorLabel(false);
#endif
		if (Actor->IsA<AKillZVolume>())
		{
			Out.Kind = TEXT("kill_volume"); Out.bEngine = true; Out.Evidence.Add(TEXT("class:KillZVolume"));
		}
		else if (const APainCausingVolume* Pain = Cast<APainCausingVolume>(Actor))
		{
			Out.Kind = TEXT("damage_volume"); Out.bEngine = Pain->bPainCausing;
			Out.Evidence.Add(Pain->bPainCausing ? TEXT("class:PainCausingVolume bPainCausing=true") : TEXT("class:PainCausingVolume bPainCausing=false"));
		}
		else if (Actor->IsA<ALevelStreamingVolume>())
		{
			Out.Kind = TEXT("level_transition"); Out.bEngine = true; Out.Evidence.Add(TEXT("class:LevelStreamingVolume"));
		}
		else if (const APhysicsVolume* Physics = Cast<APhysicsVolume>(Actor))
		{
			if (Physics->bWaterVolume)
			{
				Out.Kind = TEXT("environmental"); Out.bEngine = true; Out.Evidence.Add(TEXT("class:PhysicsVolume bWaterVolume=true"));
			}
		}
		else if (Actor->IsA<ATriggerBase>())
		{
			Out.Kind = TEXT("trigger"); Out.bEngine = true; Out.Evidence.Add(TEXT("class:TriggerBase"));
		}
		else if (Actor->IsA<ABlockingVolume>())
		{
			Out.Kind = TEXT("blocking"); Out.bEngine = true; Out.Evidence.Add(TEXT("class:BlockingVolume"));
		}
		else if (const APawn* Pawn = Cast<APawn>(Actor))
		{
			const AAIController* AI = Cast<AAIController>(Pawn->GetController());
			if (AI)
			{
				Out.Kind = TEXT("ai"); Out.bEngine = true;
				Out.Evidence.Add(AI->GetBrainComponent() ? TEXT("controller:AIController brain=true") : TEXT("controller:AIController brain=false"));
			}
		}
		if (!Out.Kind.IsEmpty())
		{
			return true;
		}
		if (SurveyNameHasToken(Names, { TEXT("kill"), TEXT("death"), TEXT("lava"), TEXT("void") }))
		{
			Out.Kind = TEXT("kill_volume"); Out.Evidence.Add(TEXT("name token"));
		}
		else if (SurveyNameHasToken(Names, { TEXT("damage"), TEXT("hurt"), TEXT("hazard"), TEXT("spike"), TEXT("fire"), TEXT("acid") }))
		{
			Out.Kind = TEXT("damage_volume"); Out.Evidence.Add(TEXT("name token"));
		}
		else if (Actor->IsA<APawn>() && SurveyNameHasToken(Names, { TEXT("enemy"), TEXT("turret"), TEXT("guard"), TEXT("bot") }))
		{
			Out.Kind = TEXT("ai"); Out.Evidence.Add(TEXT("name token"));
		}
		else if (SurveyNameHasToken(Names, { TEXT("spawn") }))
		{
			Out.Kind = TEXT("spawner"); Out.Evidence.Add(TEXT("name token"));
		}
		else if (SurveyNameHasToken(Names, { TEXT("teleport"), TEXT("portal"), TEXT("exit"), TEXT("levelload") }))
		{
			Out.Kind = TEXT("level_transition"); Out.Evidence.Add(TEXT("name token"));
		}
		else if (SurveyNameHasToken(Names, { TEXT("water"), TEXT("wind"), TEXT("conveyor"), TEXT("current") }))
		{
			Out.Kind = TEXT("environmental"); Out.Evidence.Add(TEXT("name token"));
		}
		return !Out.Kind.IsEmpty();
	}

	bool SurveyTrace(UWorld* World, const FVector& From, const FVector& To, const TArray<const AActor*>& Ignore, FHitResult& Hit)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(NeoStackPlaytestSurvey), true);
		for (const AActor* Actor : Ignore)
		{
			if (Actor) Params.AddIgnoredActor(Actor);
		}
		return World->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility, Params);
	}
}

static TArray<FLuaFunctionDoc> PlaytestSurveyDocs = {
	{ TEXT("playtest_survey(opts?)"),
	  TEXT("Describe the live PIE world for one instance: class census, player/camera, game mode state, hazards with engine-certain vs heuristic evidence, world bounds, camera focus, and per-target approach points, navmesh reachability and on-screen visibility. Read-only. opts: {pie_instance=0, include={'census','player','game','hazards','bounds','focus','vantages','reachability','visibility'}, targets={{label=...},{class=...}}, census={max_classes=40, max_examples=3, class_filter=''}, hazards={radius=3000, max=15}, interaction_distance=150, reachability={with_paths=false}}."),
	  TEXT("table") },
};

REGISTER_LUA_BINDING(PlaytestSurvey, PlaytestSurveyDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("playtest_survey", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FSurveyOptions Opt;
		FString Error;
		if (OptsOpt.has_value() && !SurveyParse(OptsOpt.value(), Opt, Error))
		{
			return SurveyFail(LuaView, TEXT("invalid_request"), Error);
		}
		if (!OptsOpt.has_value())
		{
			sol::table Empty = LuaView.create_table();
			SurveyParse(Empty, Opt, Error);
		}

		FWorldContext* Context = UE::NeoStack::Playtest::ResolvePIEWorldContext(Opt.PIEInstance);
		UWorld* World = Context ? Context->World() : nullptr;
		if (!World || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor() || GUnrealEd->ShouldEndPlayMap())
		{
			return SurveyFail(LuaView, TEXT("no_pie"), Opt.PIEInstance.IsSet()
				? FString::Printf(TEXT("No active PIE world found for pie_instance %d."), Opt.PIEInstance.GetValue())
				: FString(TEXT("No active Play In Editor session. Call playtest_start() first.")));
		}

		TArray<AActor*> Targets;
		for (int32 I = 0; I < Opt.Targets.Num(); ++I)
		{
			NeoPlaytestSel::FResolved Resolved;
			const NeoPlaytestSel::EResolve Outcome = NeoPlaytestSel::ResolveActor(Opt.Targets[I], Resolved);
			if (Outcome == NeoPlaytestSel::EResolve::ComponentNotFound || Outcome == NeoPlaytestSel::EResolve::ComponentAmbiguous)
			{
				const bool bAmbiguous = Outcome == NeoPlaytestSel::EResolve::ComponentAmbiguous;
				sol::table Fail = SurveyFail(LuaView, bAmbiguous ? TEXT("component_ambiguous") : TEXT("component_not_found"),
					FString::Printf(TEXT("Target '%s' component '%s' matched %d components on %s; expected exactly one."),
						*Opt.TargetNames[I], *Opt.Targets[I].Component, Resolved.ComponentCandidates.Num(), *GetNameSafe(Resolved.Actor)));
				Fail["target"] = TCHAR_TO_UTF8(*Opt.TargetNames[I]);
				Fail["candidates"] = NeoPlaytestSel::MakeComponentCandidatesTable(LuaView, Resolved.ComponentCandidates);
				return Fail;
			}
			if (Outcome != NeoPlaytestSel::EResolve::Ok)
			{
				sol::table Fail = SurveyFail(LuaView,
					Outcome == NeoPlaytestSel::EResolve::Ambiguous ? TEXT("actor_ambiguous") : TEXT("actor_not_found"),
					FString::Printf(TEXT("Target '%s' matched %d PIE actors; expected exactly one."), *Opt.TargetNames[I], Resolved.Candidates.Num()));
				Fail["target"] = TCHAR_TO_UTF8(*Opt.TargetNames[I]);
				Fail["candidates"] = NeoPlaytestSel::MakeCandidatesTable(LuaView, Resolved.Candidates);
				return Fail;
			}
			Targets.Add(Resolved.Actor);
		}

		APlayerController* PC = World->GetFirstPlayerController();
		APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		FVector CameraLocation = FVector::ZeroVector;
		FRotator CameraRotation = FRotator::ZeroRotator;
		if (PC)
		{
			PC->GetPlayerViewPoint(CameraLocation, CameraRotation);
		}
		const FVector Origin = Pawn ? Pawn->GetActorLocation() : CameraLocation;

		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["status"] = "ok";
		Result["world"] = NeoPlaytestSel::MakeWorldTable(LuaView, *Context, World);
		Result["pawn_present"] = Pawn != nullptr;
		sol::table Sections = LuaView.create_table();
		int32 SectionCount = 0;

		TArray<AActor*> AllActors;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (IsValid(*It) && !It->IsActorBeingDestroyed())
			{
				AllActors.Add(*It);
			}
		}
		Result["actor_count"] = AllActors.Num();

		if (Opt.Include.Contains(TEXT("census")))
		{
			struct FBucket { FString Class; TArray<AActor*> Actors; };
			TMap<FString, FBucket> Buckets;
			for (AActor* Actor : AllActors)
			{
				const FString ClassPath = Actor->GetClass()->GetPathName();
				if (!Opt.ClassFilter.IsEmpty() && !ClassPath.Contains(Opt.ClassFilter, ESearchCase::IgnoreCase))
				{
					continue;
				}
				FBucket& Bucket = Buckets.FindOrAdd(ClassPath);
				Bucket.Class = ClassPath;
				Bucket.Actors.Add(Actor);
			}
			TArray<FBucket> Sorted;
			Buckets.GenerateValueArray(Sorted);
			Sorted.Sort([](const FBucket& A, const FBucket& B)
			{
				return A.Actors.Num() != B.Actors.Num() ? A.Actors.Num() > B.Actors.Num() : A.Class < B.Class;
			});
			sol::table Census = LuaView.create_table();
			sol::table Classes = LuaView.create_table();
			int32 Reported = 0;
			int32 Total = 0;
			for (const FBucket& Bucket : Sorted)
			{
				Total += Bucket.Actors.Num();
				if (Reported >= Opt.MaxClasses)
				{
					continue;
				}
				sol::table C = LuaView.create_table();
				C["class"] = TCHAR_TO_UTF8(*Bucket.Class);
				C["count"] = Bucket.Actors.Num();
				sol::table Examples = LuaView.create_table();
				for (int32 E = 0; E < FMath::Min(Opt.MaxExamples, Bucket.Actors.Num()); ++E)
				{
					AActor* Actor = Bucket.Actors[E];
					sol::table Ex = NeoPlaytestSel::MakeActorRefTable(LuaView, Actor);
					Ex["location"] = NeoPlaytestSel::MakeVectorTable(LuaView, Actor->GetActorLocation());
					FVector BOrigin, BExtent;
					Actor->GetActorBounds(false, BOrigin, BExtent);
					Ex["bounds"] = SurveyBounds(LuaView, BOrigin, BExtent);
					Ex["hidden"] = Actor->IsHidden();
					Ex["distance"] = FVector::Dist(Origin, Actor->GetActorLocation());
					Examples[E + 1] = Ex;
				}
				C["examples"] = Examples;
				C["example_count"] = FMath::Min(Opt.MaxExamples, Bucket.Actors.Num());
				Classes[++Reported] = C;
			}
			Census["classes"] = Classes;
			Census["class_count"] = Reported;
			Census["omitted_count"] = FMath::Max(0, Sorted.Num() - Reported);
			Census["total_actor_count"] = Total;
			Result["census"] = Census;
			Sections[++SectionCount] = "census";
		}

		if (Opt.Include.Contains(TEXT("player")))
		{
			sol::table Player = LuaView.create_table();
			Player["possessed"] = Pawn != nullptr;
			if (Pawn)
			{
				Player["pawn"] = NeoPlaytestSel::MakeActorTable(LuaView, Pawn);
				Player["velocity"] = NeoPlaytestSel::MakeVectorTable(LuaView, Pawn->GetVelocity());
				Player["speed"] = Pawn->GetVelocity().Size();
				Player["eye_height"] = Pawn->BaseEyeHeight;
				if (const ACharacter* Character = Cast<ACharacter>(Pawn))
				{
					if (const UCapsuleComponent* Capsule = Character->GetCapsuleComponent())
					{
						sol::table Cap = LuaView.create_table();
						Cap["radius"] = Capsule->GetScaledCapsuleRadius();
						Cap["half_height"] = Capsule->GetScaledCapsuleHalfHeight();
						Player["capsule"] = Cap;
					}
				}
			}
			if (PC)
			{
				sol::table Controller = LuaView.create_table();
				Controller["class"] = TCHAR_TO_UTF8(*PC->GetClass()->GetPathName());
				Controller["is_local"] = PC->IsLocalController();
				Controller["is_ai"] = false;
				Player["controller"] = Controller;
				sol::table Camera = LuaView.create_table();
				Camera["location"] = NeoPlaytestSel::MakeVectorTable(LuaView, CameraLocation);
				Camera["rotation"] = NeoPlaytestSel::MakeRotatorTable(LuaView, CameraRotation);
				Camera["forward"] = NeoPlaytestSel::MakeVectorTable(LuaView, CameraRotation.Vector());
				Camera["fov"] = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetFOVAngle() : 0.0f;
				Player["camera"] = Camera;
				if (AActor* ViewTarget = PC->GetViewTarget())
				{
					Player["view_target"] = NeoPlaytestSel::MakeActorRefTable(LuaView, ViewTarget);
				}
			}
			sol::table Starts = LuaView.create_table();
			int32 StartCount = 0;
			int32 StartsTotal = 0;
			for (AActor* Actor : AllActors)
			{
				if (!Actor->IsA<APlayerStart>())
				{
					continue;
				}
				++StartsTotal;
				if (StartCount < SurveyMaxPlayerStarts)
				{
					sol::table St = NeoPlaytestSel::MakeActorRefTable(LuaView, Actor);
					St["location"] = NeoPlaytestSel::MakeVectorTable(LuaView, Actor->GetActorLocation());
					Starts[++StartCount] = St;
				}
			}
			Player["player_starts"] = Starts;
			Player["player_start_count"] = StartsTotal;
			Result["player"] = Player;
			Sections[++SectionCount] = "player";
		}

		if (Opt.Include.Contains(TEXT("game")))
		{
			sol::table Game = LuaView.create_table();
			if (AGameModeBase* Mode = World->GetAuthGameMode())
			{
				Game["mode_class"] = TCHAR_TO_UTF8(*Mode->GetClass()->GetPathName());
			}
			if (AGameStateBase* State = World->GetGameState())
			{
				Game["state_class"] = TCHAR_TO_UTF8(*State->GetClass()->GetPathName());
				Game["player_count"] = State->PlayerArray.Num();
				if (const AGameState* Match = Cast<AGameState>(State))
				{
					Game["match_state"] = TCHAR_TO_UTF8(*Match->GetMatchState().ToString());
				}
			}
			Game["level"] = TCHAR_TO_UTF8(*World->GetMapName());
			Game["time_seconds"] = World->GetTimeSeconds();
			Game["real_time_seconds"] = World->GetRealTimeSeconds();
			if (const AWorldSettings* Settings = World->GetWorldSettings())
			{
				Game["time_dilation"] = Settings->TimeDilation;
			}
			Result["game"] = Game;
			Sections[++SectionCount] = "game";
		}

		TArray<FSurveyHazard> Hazards;
		if (Opt.Include.Contains(TEXT("hazards")) || Opt.Include.Contains(TEXT("vantages")))
		{
			for (AActor* Actor : AllActors)
			{
				if (Actor == Pawn)
				{
					continue;
				}
				const double Distance = FVector::Dist(Origin, Actor->GetActorLocation());
				if (Distance > Opt.HazardRadius)
				{
					continue;
				}
				FSurveyHazard Hazard;
				Hazard.Actor = Actor;
				Hazard.Distance = Distance;
				if (SurveyClassify(Actor, Hazard))
				{
					Hazards.Add(MoveTemp(Hazard));
				}
			}
			Hazards.Sort([](const FSurveyHazard& A, const FSurveyHazard& B) { return A.Distance < B.Distance; });
		}
		if (Opt.Include.Contains(TEXT("hazards")))
		{
			sol::table HazardsT = LuaView.create_table();
			sol::table List = LuaView.create_table();
			int32 Count = 0;
			for (const FSurveyHazard& Hazard : Hazards)
			{
				if (Count >= Opt.MaxHazards)
				{
					break;
				}
				sol::table H = NeoPlaytestSel::MakeActorRefTable(LuaView, Hazard.Actor);
				H["location"] = NeoPlaytestSel::MakeVectorTable(LuaView, Hazard.Actor->GetActorLocation());
				H["distance"] = Hazard.Distance;
				H["kind"] = TCHAR_TO_UTF8(*Hazard.Kind);
				H["certainty"] = Hazard.bEngine ? "engine" : "heuristic";
				sol::table Evidence = LuaView.create_table();
				for (int32 E = 0; E < Hazard.Evidence.Num(); ++E)
				{
					Evidence[E + 1] = TCHAR_TO_UTF8(*Hazard.Evidence[E]);
				}
				H["evidence"] = Evidence;
				List[++Count] = H;
			}
			HazardsT["hazards"] = List;
			HazardsT["hazard_count"] = Count;
			HazardsT["omitted_count"] = FMath::Max(0, Hazards.Num() - Count);
			HazardsT["radius"] = Opt.HazardRadius;
			Result["hazards"] = HazardsT;
			Sections[++SectionCount] = "hazards";
		}

		if (Opt.Include.Contains(TEXT("bounds")))
		{
			sol::table Bounds = LuaView.create_table();
			FBox Box(ForceInit);
			FString Source = TEXT("level_bounds");
			for (AActor* Actor : AllActors)
			{
				if (const ALevelBounds* LevelBounds = Cast<ALevelBounds>(Actor))
				{
					Box += LevelBounds->GetComponentsBoundingBox(true);
				}
			}
			if (!Box.IsValid && World->PersistentLevel)
			{
				Box = ALevelBounds::CalculateLevelBounds(World->PersistentLevel);
				Source = TEXT("calculated");
			}
			if (!Box.IsValid)
			{
				for (AActor* Actor : AllActors)
				{
					FVector BOrigin, BExtent;
					Actor->GetActorBounds(false, BOrigin, BExtent);
					Box += FBox(BOrigin - BExtent, BOrigin + BExtent);
				}
				Source = TEXT("actor_union");
			}
			Bounds["valid"] = Box.IsValid != 0;
			Bounds["min"] = NeoPlaytestSel::MakeVectorTable(LuaView, Box.IsValid ? Box.Min : FVector::ZeroVector);
			Bounds["max"] = NeoPlaytestSel::MakeVectorTable(LuaView, Box.IsValid ? Box.Max : FVector::ZeroVector);
			Bounds["source"] = TCHAR_TO_UTF8(*Source);
			if (const AWorldSettings* Settings = World->GetWorldSettings())
			{
				Bounds["kill_z"] = Settings->KillZ;
			}
			Result["bounds"] = Bounds;
			Sections[++SectionCount] = "bounds";
		}

		if (Opt.Include.Contains(TEXT("focus")))
		{
			sol::table Focus = LuaView.create_table();
			sol::table Camera = LuaView.create_table();
			Camera["location"] = NeoPlaytestSel::MakeVectorTable(LuaView, CameraLocation);
			Camera["rotation"] = NeoPlaytestSel::MakeRotatorTable(LuaView, CameraRotation);
			Focus["camera"] = Camera;
			sol::table Trace = LuaView.create_table();
			FHitResult Hit;
			const bool bHit = PC && SurveyTrace(World, CameraLocation, CameraLocation + CameraRotation.Vector() * SurveyFocusTraceLength, { Pawn }, Hit);
			Trace["hit"] = bHit;
			if (bHit)
			{
				if (AActor* HitActor = Hit.GetActor())
				{
					Trace["actor"] = NeoPlaytestSel::MakeActorRefTable(LuaView, HitActor);
				}
				Trace["distance"] = Hit.Distance;
				Trace["impact"] = NeoPlaytestSel::MakeVectorTable(LuaView, Hit.ImpactPoint);
			}
			Focus["trace"] = Trace;
			sol::table Overlapping = LuaView.create_table();
			int32 OverlapCount = 0;
			if (Pawn)
			{
				TArray<AActor*> Overlaps;
				Pawn->GetOverlappingActors(Overlaps);
				for (AActor* Actor : Overlaps)
				{
					if (OverlapCount >= SurveyMaxOverlaps) break;
					Overlapping[++OverlapCount] = NeoPlaytestSel::MakeActorRefTable(LuaView, Actor);
				}
			}
			Focus["overlapping"] = Overlapping;
			Focus["overlap_count"] = OverlapCount;
			Result["focus"] = Focus;
			Sections[++SectionCount] = "focus";
		}

		UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
		const ANavigationData* NavData = NavSys ? NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) : nullptr;

		if (Opt.Include.Contains(TEXT("vantages")))
		{
			sol::table Vantages = LuaView.create_table();
			sol::table List = LuaView.create_table();
			for (int32 I = 0; I < Targets.Num(); ++I)
			{
				AActor* Target = Targets[I];
				FVector TOrigin, TExtent;
				Target->GetActorBounds(false, TOrigin, TExtent);
				FVector Dir = (Origin - TOrigin);
				Dir.Z = 0.0;
				if (!Dir.Normalize())
				{
					Dir = -Target->GetActorForwardVector();
					Dir.Z = 0.0;
					if (!Dir.Normalize()) Dir = FVector::ForwardVector;
				}
				const double ExtentAlong = FMath::Abs(TExtent.X * Dir.X) + FMath::Abs(TExtent.Y * Dir.Y);
				FVector Candidate = TOrigin + Dir * (Opt.InteractionDistance + ExtentAlong);
				bool bNavProjected = false;
				bool bGrounded = true;
				FNavLocation NavLoc;
				if (NavSys && NavSys->ProjectPointToNavigation(Candidate, NavLoc, FVector(200.0, 200.0, 400.0)))
				{
					Candidate = NavLoc.Location;
					bNavProjected = true;
				}
				else
				{
					FHitResult Ground;
					if (SurveyTrace(World, Candidate + FVector(0, 0, 500), Candidate - FVector(0, 0, 2000), { Pawn, Target }, Ground))
					{
						Candidate = Ground.ImpactPoint;
					}
					else
					{
						bGrounded = false;
					}
				}
				FCollisionQueryParams Params(SCENE_QUERY_STAT(NeoStackPlaytestSurveyCapsule), false);
				if (Pawn) Params.AddIgnoredActor(Pawn);
				Params.AddIgnoredActor(Target);
				const FCollisionShape Capsule = FCollisionShape::MakeCapsule(SurveyCapsuleRadius, SurveyCapsuleHalfHeight);
				FVector Standing = Candidate + FVector(0, 0, SurveyCapsuleHalfHeight);
				double Pushed = 0.0;
				bool bClear = !World->OverlapBlockingTestByChannel(Standing, FQuat::Identity, ECC_Pawn, Capsule, Params);
				for (int32 Step = 0; !bClear && Step < SurveyPushSteps; ++Step)
				{
					Standing += Dir * SurveyPushStep;
					Pushed += SurveyPushStep;
					bClear = !World->OverlapBlockingTestByChannel(Standing, FQuat::Identity, ECC_Pawn, Capsule, Params);
				}
				const float EyeHeight = Pawn ? Pawn->BaseEyeHeight : SurveyDefaultEyeHeight;
				const FVector Eye = Standing - FVector(0, 0, SurveyCapsuleHalfHeight) + FVector(0, 0, EyeHeight);
				FHitResult Los;
				const bool bLosBlocked = SurveyTrace(World, Eye, TOrigin, { Pawn, Target }, Los);

				sol::table V = LuaView.create_table();
				V["target"] = NeoPlaytestSel::MakeActorRefTable(LuaView, Target);
				V["bounds"] = SurveyBounds(LuaView, TOrigin, TExtent);
				sol::table Approach = LuaView.create_table();
				Approach["location"] = NeoPlaytestSel::MakeVectorTable(LuaView, Standing - FVector(0, 0, SurveyCapsuleHalfHeight));
				Approach["rotation"] = NeoPlaytestSel::MakeRotatorTable(LuaView, (TOrigin - Eye).Rotation());
				Approach["nav_projected"] = bNavProjected;
				Approach["grounded"] = bGrounded;
				Approach["capsule_clear"] = bClear;
				Approach["pushed_uu"] = Pushed;
				V["approach"] = Approach;
				const double OrbitDistance = FMath::Max(Opt.InteractionDistance, TExtent.Size() * 2.5);
				const FVector OrbitDir = Dir.RotateAngleAxis(45.0, FVector::UpVector).RotateAngleAxis(-30.0, FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal());
				const FVector OrbitLocation = TOrigin + OrbitDir.GetSafeNormal() * OrbitDistance;
				sol::table Orbit = LuaView.create_table();
				Orbit["location"] = NeoPlaytestSel::MakeVectorTable(LuaView, OrbitLocation);
				Orbit["rotation"] = NeoPlaytestSel::MakeRotatorTable(LuaView, (TOrigin - OrbitLocation).Rotation());
				V["orbit"] = Orbit;
				V["line_of_sight"] = !bLosBlocked;
				V["interaction_distance"] = Opt.InteractionDistance;
				sol::table Near = LuaView.create_table();
				int32 NearCount = 0;
				for (const FSurveyHazard& Hazard : Hazards)
				{
					if (Hazard.Actor != Target && FVector::Dist(Hazard.Actor->GetActorLocation(), Candidate) <= SurveyHazardNearRadius)
					{
						Near[++NearCount] = TCHAR_TO_UTF8(*Hazard.Actor->GetName());
					}
				}
				V["hazards_near"] = Near;
				V["hazard_count_near"] = NearCount;
				List[I + 1] = V;
			}
			Vantages["vantages"] = List;
			Vantages["vantage_count"] = Targets.Num();
			Result["vantages"] = Vantages;
			Sections[++SectionCount] = "vantages";
		}

		if (Opt.Include.Contains(TEXT("reachability")))
		{
			sol::table Reach = LuaView.create_table();
			sol::table Entries = LuaView.create_table();
			int32 Reachable = 0;
			for (int32 I = 0; I < Targets.Num(); ++I)
			{
				AActor* Target = Targets[I];
				sol::table E = LuaView.create_table();
				E["target"] = NeoPlaytestSel::MakeActorRefTable(LuaView, Target);
				bool bReachable = false;
				if (!NavSys || !NavData)
				{
					E["query"] = "no_navdata";
				}
				else if (!Pawn)
				{
					E["query"] = "no_pawn";
				}
				else
				{
					// Bounds origins sit inside meshes or above the floor; path to the nearest navmesh point instead.
					FVector TOrigin, TExtent;
					Target->GetActorBounds(false, TOrigin, TExtent);
					FVector Goal = TOrigin;
					FNavLocation GoalNav;
					const FVector GoalExtent(FMath::Max(TExtent.X, 200.0), FMath::Max(TExtent.Y, 200.0), FMath::Max(TExtent.Z, 400.0));
					const bool bGoalProjected = NavSys->ProjectPointToNavigation(TOrigin, GoalNav, GoalExtent);
					if (bGoalProjected)
					{
						Goal = GoalNav.Location;
					}
					FVector Start = Pawn->GetActorLocation();
					FNavLocation StartNav;
					if (NavSys->ProjectPointToNavigation(Start, StartNav, FVector(200.0, 200.0, 400.0)))
					{
						Start = StartNav.Location;
					}
					E["goal"] = NeoPlaytestSel::MakeVectorTable(LuaView, Goal);
					E["goal_nav_projected"] = bGoalProjected;
					FPathFindingQuery Query(Pawn, *NavData, Start, Goal);
					bReachable = NavSys->TestPathSync(Query);
					E["query"] = "TestPathSync";
					if (Opt.bWithPaths)
					{
						FPathFindingResult PathResult = NavSys->FindPathSync(Query);
						E["query"] = "FindPathSync";
						E["partial"] = PathResult.IsPartial();
						if (PathResult.IsSuccessful() && PathResult.Path.IsValid())
						{
							E["path_length"] = PathResult.Path->GetLength();
							E["path_cost"] = PathResult.Path->GetCost();
						}
					}
				}
				E["reachable"] = bReachable;
				Reachable += bReachable ? 1 : 0;
				Entries[I + 1] = E;
			}
			Reach["entries"] = Entries;
			Reach["entry_count"] = Targets.Num();
			Reach["reachable_count"] = Reachable;
			Reach["has_navdata"] = NavData != nullptr;
			Result["reachability"] = Reach;
			Sections[++SectionCount] = "reachability";
		}

		if (Opt.Include.Contains(TEXT("visibility")))
		{
			sol::table Vis = LuaView.create_table();
			sol::table Entries = LuaView.create_table();
			int32 Visible = 0;
			int32 ViewX = 0, ViewY = 0;
			if (PC) PC->GetViewportSize(ViewX, ViewY);
			for (int32 I = 0; I < Targets.Num(); ++I)
			{
				AActor* Target = Targets[I];
				FVector TOrigin, TExtent;
				Target->GetActorBounds(false, TOrigin, TExtent);
				sol::table E = LuaView.create_table();
				E["target"] = NeoPlaytestSel::MakeActorRefTable(LuaView, Target);
				bool bInFrustum = false;
				FVector Screen = FVector::ZeroVector;
				if (PC && PC->ProjectWorldLocationToScreenWithDistance(TOrigin, Screen))
				{
					bInFrustum = Screen.Z > 0.0 && Screen.X >= 0.0 && Screen.Y >= 0.0
						&& (ViewX == 0 || Screen.X <= ViewX) && (ViewY == 0 || Screen.Y <= ViewY);
					sol::table Sc = LuaView.create_table();
					Sc["x"] = Screen.X;
					Sc["y"] = Screen.Y;
					Sc["depth"] = Screen.Z;
					E["screen"] = Sc;
				}
				E["in_frustum"] = bInFrustum;
				int32 Blocked = 0;
				const FVector Corners[5] = {
					TOrigin,
					TOrigin + FVector(TExtent.X, TExtent.Y, 0), TOrigin + FVector(-TExtent.X, TExtent.Y, 0),
					TOrigin + FVector(TExtent.X, -TExtent.Y, 0), TOrigin + FVector(-TExtent.X, -TExtent.Y, 0) };
				FString Occluder;
				for (const FVector& Point : Corners)
				{
					FHitResult Hit;
					if (SurveyTrace(World, CameraLocation, Point, { Pawn }, Hit) && Hit.GetActor() != Target)
					{
						++Blocked;
						if (Occluder.IsEmpty() && Hit.GetActor()) Occluder = Hit.GetActor()->GetName();
					}
				}
				const bool bOccluded = Blocked > 2;
				E["occluded"] = bOccluded;
				E["blocked_rays"] = Blocked;
				if (!Occluder.IsEmpty()) E["occluder"] = TCHAR_TO_UTF8(*Occluder);
				E["recently_rendered"] = Target->WasRecentlyRendered(0.2f);
				const bool bVisible = bInFrustum && !bOccluded;
				E["visible"] = bVisible;
				Visible += bVisible ? 1 : 0;
				Entries[I + 1] = E;
			}
			Vis["entries"] = Entries;
			Vis["entry_count"] = Targets.Num();
			Vis["visible_count"] = Visible;
			Result["visibility"] = Vis;
			Sections[++SectionCount] = "visibility";
		}

		Result["sections"] = Sections;
		Result["section_count"] = SectionCount;
		Result["message"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("Surveyed %d actors in %s."), AllActors.Num(), *World->GetMapName()));
		return Result;
	});
});

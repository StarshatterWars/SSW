// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

class AActor;
class UActorComponent;
class UWorld;
struct FWorldContext;

namespace NeoPlaytestSel
{
	struct FActorSelector
	{
		FString Actor;
		FString Label;
		FString Class;
		FString Tag;
		FString Component;
		TOptional<int32> PIEInstance;

		bool HasActorSelector() const { return !Actor.IsEmpty() || !Label.IsEmpty() || !Class.IsEmpty() || !Tag.IsEmpty(); }
	};

	enum class EResolve : uint8
	{
		Ok,
		NoPIE,
		NotFound,
		Ambiguous,
		ComponentNotFound,
		ComponentAmbiguous,
	};

	struct FResolved
	{
		FWorldContext* Context = nullptr;
		UWorld* World = nullptr;
		AActor* Actor = nullptr;
		UActorComponent* Component = nullptr;
		TArray<AActor*> Candidates;
		TArray<UActorComponent*> ComponentCandidates;
	};

	// Reads actor/label/class/tag/component/pie_instance; false with OutError on a malformed pie_instance.
	bool ParseActorSelector(const sol::table& Opts, FActorSelector& Out, FString& OutError);
	bool ReadPIEInstance(const sol::table& Opts, TOptional<int32>& Out, FString& OutError);

	bool MatchesExactClassSelector(const UObject* Object, const FString& Selector);
	bool ActorMatches(const AActor* Actor, const FActorSelector& Selector);
	void MatchActors(UWorld* World, const FActorSelector& Selector, TArray<AActor*>& OutSorted);
	EResolve ResolveActor(const FActorSelector& Selector, FResolved& Out);

	const TCHAR* NetModeName(ENetMode NetMode);
	sol::table MakeVectorTable(sol::state_view Lua, const FVector& Value);
	sol::table MakeRotatorTable(sol::state_view Lua, const FRotator& Value);
	sol::table MakeWorldTable(sol::state_view Lua, const FWorldContext& Context, UWorld* World);
	sol::table MakeActorTable(sol::state_view Lua, AActor* Actor);
	sol::table MakeActorRefTable(sol::state_view Lua, AActor* Actor);
	sol::table MakeComponentTable(sol::state_view Lua, UActorComponent* Component);
	sol::table MakeCandidatesTable(sol::state_view Lua, const TArray<AActor*>& Candidates);
	sol::table MakeComponentCandidatesTable(sol::state_view Lua, const TArray<UActorComponent*>& Candidates);

	// {type, value, serialized}; false with OutError when the exact property name is absent.
	bool ReadNamedProperty(UObject* Target, const FString& Name, sol::state_view Lua, sol::table& OutEntry, FString& OutError);
}

// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/PlaytestSelectors.h"

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Tools/NeoStackToolUtils.h"
#include "UnrealEdGlobals.h"

bool NeoPlaytestSel::ReadPIEInstance(const sol::table& Opts, TOptional<int32>& Out, FString& OutError)
{
	const sol::object ValueObject = Opts["pie_instance"];
	if (!ValueObject.valid() || ValueObject == sol::lua_nil)
	{
		Out.Reset();
		return true;
	}
	double Value = 0.0;
	if (ValueObject.is<int>())
	{
		Value = static_cast<double>(ValueObject.as<int>());
	}
	else if (ValueObject.is<double>())
	{
		Value = ValueObject.as<double>();
	}
	else
	{
		OutError = TEXT("pie_instance must be an integer.");
		return false;
	}
	if (!FMath::IsFinite(Value) || Value != FMath::TruncToDouble(Value) || Value < 0.0 || Value > static_cast<double>(MAX_int32))
	{
		OutError = FString::Printf(TEXT("pie_instance must be an integer from %d through %d."), 0, MAX_int32);
		return false;
	}
	Out = static_cast<int32>(Value);
	return true;
}

bool NeoPlaytestSel::ParseActorSelector(const sol::table& Opts, FActorSelector& Out, FString& OutError)
{
	if (!ReadPIEInstance(Opts, Out.PIEInstance, OutError))
	{
		return false;
	}
	Out.Actor = NeoLuaStr::ToFString(Opts.get_or<std::string>("actor", ""));
	Out.Label = NeoLuaStr::ToFString(Opts.get_or<std::string>("label", ""));
	Out.Class = NeoLuaStr::ToFString(Opts.get_or<std::string>("class", ""));
	Out.Tag = NeoLuaStr::ToFString(Opts.get_or<std::string>("tag", ""));
	Out.Component = NeoLuaStr::ToFString(Opts.get_or<std::string>("component", ""));
	return true;
}

bool NeoPlaytestSel::MatchesExactClassSelector(const UObject* Object, const FString& Selector)
{
	if (!Object || Selector.IsEmpty())
	{
		return Selector.IsEmpty();
	}
	const UClass* Class = Object->GetClass();
	return Class->GetName().Equals(Selector, ESearchCase::CaseSensitive)
		|| Class->GetPathName().Equals(Selector, ESearchCase::CaseSensitive);
}

bool NeoPlaytestSel::ActorMatches(const AActor* Actor, const FActorSelector& Selector)
{
	if (!IsValid(Actor))
	{
		return false;
	}
	const bool bActorMatches = Selector.Actor.IsEmpty()
		|| Actor->GetName().Equals(Selector.Actor, ESearchCase::CaseSensitive)
		|| Actor->GetPathName().Equals(Selector.Actor, ESearchCase::CaseSensitive);
	const bool bLabelMatches = Selector.Label.IsEmpty()
#if WITH_EDITOR
		|| Actor->GetActorLabel(false).Equals(Selector.Label, ESearchCase::CaseSensitive)
#endif
		;
	const bool bClassMatches = MatchesExactClassSelector(Actor, Selector.Class);
	bool bTagMatches = Selector.Tag.IsEmpty();
	for (const FName& Tag : Actor->Tags)
	{
		if (Tag.ToString().Equals(Selector.Tag, ESearchCase::CaseSensitive))
		{
			bTagMatches = true;
			break;
		}
	}
	return bActorMatches && bLabelMatches && bClassMatches && bTagMatches;
}

void NeoPlaytestSel::MatchActors(UWorld* World, const FActorSelector& Selector, TArray<AActor*>& OutSorted)
{
	OutSorted.Reset();
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (ActorMatches(*It, Selector))
		{
			OutSorted.Add(*It);
		}
	}
	OutSorted.Sort([](const AActor& Left, const AActor& Right) { return Left.GetPathName() < Right.GetPathName(); });
}

NeoPlaytestSel::EResolve NeoPlaytestSel::ResolveActor(const FActorSelector& Selector, FResolved& Out)
{
	Out = FResolved();
	Out.Context = UE::NeoStack::Playtest::ResolvePIEWorldContext(Selector.PIEInstance);
	Out.World = Out.Context ? Out.Context->World() : nullptr;
	if (!Out.World || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
	{
		return EResolve::NoPIE;
	}
	MatchActors(Out.World, Selector, Out.Candidates);
	if (Out.Candidates.Num() != 1)
	{
		return Out.Candidates.IsEmpty() ? EResolve::NotFound : EResolve::Ambiguous;
	}
	Out.Actor = Out.Candidates[0];
	if (Selector.Component.IsEmpty())
	{
		return EResolve::Ok;
	}
	TArray<UActorComponent*> Components;
	Out.Actor->GetComponents(Components);
	for (UActorComponent* Component : Components)
	{
		if (IsValid(Component)
			&& (Component->GetName().Equals(Selector.Component, ESearchCase::CaseSensitive)
				|| Component->GetPathName().Equals(Selector.Component, ESearchCase::CaseSensitive)
				|| MatchesExactClassSelector(Component, Selector.Component)))
		{
			Out.ComponentCandidates.Add(Component);
		}
	}
	Out.ComponentCandidates.Sort([](const UActorComponent& Left, const UActorComponent& Right)
	{
		return Left.GetPathName() < Right.GetPathName();
	});
	if (Out.ComponentCandidates.Num() != 1)
	{
		return Out.ComponentCandidates.IsEmpty() ? EResolve::ComponentNotFound : EResolve::ComponentAmbiguous;
	}
	Out.Component = Out.ComponentCandidates[0];
	return EResolve::Ok;
}

const TCHAR* NeoPlaytestSel::NetModeName(ENetMode NetMode)
{
	switch (NetMode)
	{
	case NM_Standalone:      return TEXT("standalone");
	case NM_DedicatedServer: return TEXT("dedicated_server");
	case NM_ListenServer:    return TEXT("listen_server");
	case NM_Client:          return TEXT("client");
	default:                 return TEXT("unknown");
	}
}

sol::table NeoPlaytestSel::MakeVectorTable(sol::state_view Lua, const FVector& Value)
{
	sol::table Result = Lua.create_table();
	Result["x"] = Value.X;
	Result["y"] = Value.Y;
	Result["z"] = Value.Z;
	return Result;
}

sol::table NeoPlaytestSel::MakeRotatorTable(sol::state_view Lua, const FRotator& Value)
{
	sol::table Result = Lua.create_table();
	Result["pitch"] = Value.Pitch;
	Result["yaw"] = Value.Yaw;
	Result["roll"] = Value.Roll;
	return Result;
}

sol::table NeoPlaytestSel::MakeWorldTable(sol::state_view Lua, const FWorldContext& Context, UWorld* World)
{
	sol::table WorldInfo = Lua.create_table();
	WorldInfo["name"] = TCHAR_TO_UTF8(*World->GetName());
	WorldInfo["map"] = TCHAR_TO_UTF8(*World->GetMapName());
	WorldInfo["path"] = TCHAR_TO_UTF8(*World->GetPathName());
	WorldInfo["pie_instance"] = Context.PIEInstance;
	WorldInfo["net_mode"] = TCHAR_TO_UTF8(NetModeName(World->GetNetMode()));
	return WorldInfo;
}

sol::table NeoPlaytestSel::MakeActorRefTable(sol::state_view Lua, AActor* Actor)
{
	sol::table T = Lua.create_table();
	T["name"] = TCHAR_TO_UTF8(*Actor->GetName());
	T["path"] = TCHAR_TO_UTF8(*Actor->GetPathName());
	T["class"] = TCHAR_TO_UTF8(*Actor->GetClass()->GetPathName());
#if WITH_EDITOR
	T["label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel(false));
#endif
	return T;
}

sol::table NeoPlaytestSel::MakeActorTable(sol::state_view Lua, AActor* Actor)
{
	sol::table ActorInfo = MakeActorRefTable(Lua, Actor);
	ActorInfo["location"] = MakeVectorTable(Lua, Actor->GetActorLocation());
	ActorInfo["rotation"] = MakeRotatorTable(Lua, Actor->GetActorRotation());
	ActorInfo["scale"] = MakeVectorTable(Lua, Actor->GetActorScale3D());
	ActorInfo["velocity"] = MakeVectorTable(Lua, Actor->GetVelocity());
	ActorInfo["local_role"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(Actor->GetLocalRole()));
	ActorInfo["remote_role"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(Actor->GetRemoteRole()));
	sol::table Tags = Lua.create_table();
	for (int32 Index = 0; Index < Actor->Tags.Num(); ++Index)
	{
		Tags[Index + 1] = TCHAR_TO_UTF8(*Actor->Tags[Index].ToString());
	}
	ActorInfo["tags"] = Tags;
	return ActorInfo;
}

sol::table NeoPlaytestSel::MakeComponentTable(sol::state_view Lua, UActorComponent* Component)
{
	sol::table ComponentInfo = Lua.create_table();
	ComponentInfo["name"] = TCHAR_TO_UTF8(*Component->GetName());
	ComponentInfo["path"] = TCHAR_TO_UTF8(*Component->GetPathName());
	ComponentInfo["class"] = TCHAR_TO_UTF8(*Component->GetClass()->GetPathName());
	if (const USceneComponent* SceneComponent = Cast<USceneComponent>(Component))
	{
		ComponentInfo["world_location"] = MakeVectorTable(Lua, SceneComponent->GetComponentLocation());
		ComponentInfo["world_rotation"] = MakeRotatorTable(Lua, SceneComponent->GetComponentRotation());
		ComponentInfo["world_scale"] = MakeVectorTable(Lua, SceneComponent->GetComponentScale());
	}
	return ComponentInfo;
}

sol::table NeoPlaytestSel::MakeCandidatesTable(sol::state_view Lua, const TArray<AActor*>& Candidates)
{
	sol::table Table = Lua.create_table();
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		Table[Index + 1] = MakeActorRefTable(Lua, Candidates[Index]);
	}
	return Table;
}

sol::table NeoPlaytestSel::MakeComponentCandidatesTable(sol::state_view Lua, const TArray<UActorComponent*>& Candidates)
{
	sol::table Table = Lua.create_table();
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		sol::table Candidate = Lua.create_table();
		Candidate["name"] = TCHAR_TO_UTF8(*Candidates[Index]->GetName());
		Candidate["path"] = TCHAR_TO_UTF8(*Candidates[Index]->GetPathName());
		Candidate["class"] = TCHAR_TO_UTF8(*Candidates[Index]->GetClass()->GetPathName());
		Table[Index + 1] = Candidate;
	}
	return Table;
}

bool NeoPlaytestSel::ReadNamedProperty(UObject* Target, const FString& Name, sol::state_view Lua, sol::table& OutEntry, FString& OutError)
{
	FProperty* Property = Target->GetClass()->FindPropertyByName(FName(*Name));
	if (!Property || !Property->GetName().Equals(Name, ESearchCase::CaseSensitive))
	{
		OutError = FString::Printf(TEXT("Property '%s' not found on %s."), *Name, *Target->GetClass()->GetPathName());
		return false;
	}
	const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Target);
	OutEntry = Lua.create_table();
	OutEntry["type"] = TCHAR_TO_UTF8(*NeoStackToolUtils::GetPropertyTypeName(Property));
	OutEntry["value"] = NeoLuaProperty::ReadPropertyAsSol(Property, ValuePtr, Lua);
	OutEntry["serialized"] = TCHAR_TO_UTF8(*NeoStackToolUtils::GetPropertyValueAsString(Target, Property, Target));
	return true;
}

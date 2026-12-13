// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Mover 2.0 integration: reflection-allocated staging of layered moves,
// movement modifiers, instant effects and activation params, plus the
// PIE-gated queue/cancel/tag verbs. Every queue call is refused with a
// structured status before it can reach the engine ensure in
// UMoverComponent::QueueLayeredMove (MoverComponent.cpp:1681-1697, 5.8) or the
// ModeFSM forward on 5.5-5.7.

#ifndef WITH_NSAI_MOVER_INTEGRATION
#define WITH_NSAI_MOVER_INTEGRATION 0
#endif
#if WITH_NSAI_MOVER_INTEGRATION

#include "MoverExtensionBinding.h"

#include "Misc/EngineVersionComparison.h"
#include "MoverComponent.h"
#include "MoverTypes.h"
#include "LayeredMove.h"
#include "MovementModifier.h"
#include "InstantMovementEffect.h"
#include "DefaultMovementSet/MovementModifiers/StanceModifier.h"
#if !UE_VERSION_OLDER_THAN(5, 7, 0)
#include "LayeredMoveBase.h"
#endif

#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"

#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "UObject/UnrealType.h"

namespace
{
	// Recursive finite-number check so a NaN/inf inside {x=,y=,z=} is refused
	// before anything is allocated.
	bool ValuesAreFinite(const sol::object& Value, const FString& Path, FString& OutError)
	{
		if (Value.is<double>())
		{
			if (!FMath::IsFinite(Value.as<double>()))
			{
				OutError = FString::Printf(TEXT("Field '%s' must be a finite number."), *Path);
				return false;
			}
			return true;
		}
		if (Value.get_type() == sol::type::table)
		{
			for (const auto& Pair : Value.as<sol::table>())
			{
				const FString Key = Pair.first.is<std::string>()
					? NeoLuaStr::ToFString(Pair.first.as<std::string>())
					: (Pair.first.is<double>() ? FString::SanitizeFloat(Pair.first.as<double>()) : FString(TEXT("?")));
				if (!ValuesAreFinite(Pair.second, Path + TEXT(".") + Key, OutError))
				{
					return false;
				}
			}
		}
		return true;
	}

	FString ListStructFields(const UScriptStruct* Struct)
	{
		TArray<FString> Names;
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (!It->HasAnyPropertyFlags(CPF_Transient | CPF_EditConst | CPF_Deprecated))
			{
				Names.Add(It->GetName());
			}
		}
		return FString::Join(Names, TEXT(", "));
	}

	bool ParseStance(const sol::object& Value, EStanceMode& OutStance, FString& OutError)
	{
		if (!Value.is<std::string>())
		{
			OutError = TEXT("stance must be 'Crouch' or 'Prone'.");
			return false;
		}
		const FString Stance = NeoLuaStr::ToFString(Value.as<std::string>());
		if (Stance.Equals(TEXT("Crouch"), ESearchCase::IgnoreCase))
		{
			OutStance = EStanceMode::Crouch;
			return true;
		}
		if (Stance.Equals(TEXT("Prone"), ESearchCase::IgnoreCase))
		{
			OutStance = EStanceMode::Prone;
			return true;
		}
		OutError = FString::Printf(TEXT("Unknown stance '%s'; use 'Crouch' or 'Prone'."), *Stance);
		return false;
	}

	bool ParseGameplayTag(const sol::object& Value, FGameplayTag& OutTag, FString& OutError)
	{
		if (!Value.is<std::string>())
		{
			OutError = TEXT("Gameplay tag must be a string such as 'Mover.Stance.IsCrouching'.");
			return false;
		}
		const FString TagName = NeoLuaStr::ToFString(Value.as<std::string>());
		OutTag = FGameplayTag::RequestGameplayTag(FName(*TagName), false);
		if (!OutTag.IsValid())
		{
			OutError = FString::Printf(TEXT("Gameplay tag '%s' is not registered in this project."), *TagName);
			return false;
		}
		return true;
	}

	bool ParseTagList(const sol::object& List, TArray<FGameplayTag>& OutTags, FString& OutError)
	{
		if (!List.valid() || List == sol::lua_nil)
		{
			return true;
		}
		if (List.is<std::string>())
		{
			FGameplayTag Tag;
			if (!ParseGameplayTag(List, Tag, OutError))
			{
				return false;
			}
			OutTags.Add(Tag);
			return true;
		}
		if (List.get_type() != sol::type::table)
		{
			OutError = TEXT("Tag lists must be arrays of tag name strings.");
			return false;
		}
		for (const auto& Pair : List.as<sol::table>())
		{
			FGameplayTag Tag;
			if (!ParseGameplayTag(Pair.second, Tag, OutError))
			{
				return false;
			}
			OutTags.Add(Tag);
		}
		return true;
	}

	sol::table TagArray(sol::state_view Lua, const FGameplayTagContainer& Tags)
	{
		sol::table Result = Lua.create_table();
		int32 Index = 1;
		for (const FGameplayTag& Tag : Tags)
		{
			Result[Index++] = NeoLuaStr::ToStdString(Tag.ToString());
		}
		return Result;
	}

	void AddTimeStep(sol::table& Result, const UMoverComponent* Comp)
	{
		const FMoverTimeStep& TimeStep = Comp->GetLastTimeStep();
		Result["sim_time_ms"] = TimeStep.BaseSimTimeMs;
		Result["server_frame"] = TimeStep.ServerFrame;
	}

	// Structured refusal instead of a sol type error when the spec argument is
	// nil, a string or any other non-table value.
	bool RequireSpecTable(const sol::object& SpecValue, FLuaSessionData& Session, const TCHAR* Verb, sol::state_view Lua, sol::table& OutSpec, sol::table& OutFailure)
	{
		using namespace NSAIMoverExtension;
		if (SpecValue.get_type() != sol::type::table)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> spec must be a table"), Verb));
			OutFailure = MakeFailure(Lua, TEXT("invalid_request"), FString::Printf(TEXT("%s(target, spec) requires spec to be a table such as {struct='...'}; see mover_catalog."), Verb));
			return false;
		}
		OutSpec = SpecValue.as<sol::table>();
		return true;
	}

	bool ResolveQueueTarget(const sol::object& Target, NSAIMoverExtension::FMoverTarget& Resolved, FLuaSessionData& Session, const TCHAR* Verb, sol::state_view Lua, sol::table& OutFailure)
	{
		using namespace NSAIMoverExtension;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error) || !CanQueueOnMover(Resolved.Component, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s: %s"), Verb, *Status, *Error));
			OutFailure = MakeFailure(Lua, Status, Error);
			return false;
		}
		return true;
	}
}

// ─── Staging ─────────────────────────────────────────────────────────────────

void NSAIMoverExtension::FStagedStruct::Reset()
{
	if (Memory)
	{
		if (Struct)
		{
			Struct->DestroyStruct(Memory);
		}
		FMemory::Free(Memory);
	}
	Memory = nullptr;
	Struct = nullptr;
}

bool NSAIMoverExtension::StageStructFromSpec(UScriptStruct* BaseStruct, const sol::table& Spec, const TSet<FString>& ReservedKeys, FStagedStruct& Out, FString& OutError, bool bAllowBaseStruct)
{
	Out.Reset();
	if (!BaseStruct)
	{
		OutError = TEXT("unsupported_engine");
		return false;
	}
	const sol::object StructName = Spec["struct"];
	if (!StructName.is<std::string>())
	{
		OutError = FString::Printf(TEXT("spec.struct is required: the name of a %s subtype (see mover_catalog)."), *BaseStruct->GetName());
		return false;
	}
	const FString Name = NeoLuaStr::ToFString(StructName.as<std::string>());
	UScriptStruct* Struct = FindMoverStruct(Name, BaseStruct);
	if (!Struct)
	{
		OutError = FString::Printf(TEXT("Unknown %s struct '%s'. Use mover_catalog to list the available types."), *BaseStruct->GetName(), *Name);
		return false;
	}
	if (Struct == BaseStruct && !bAllowBaseStruct)
	{
		OutError = FString::Printf(TEXT("%s is the abstract base type; pick a concrete subtype from mover_catalog."), *BaseStruct->GetName());
		return false;
	}

	// Validate every key and value before allocating anything.
	struct FPendingField
	{
		FProperty* Property;
		sol::object Value;
	};
	TArray<FPendingField> Pending;
	for (const auto& Pair : Spec)
	{
		if (!Pair.first.is<std::string>())
		{
			OutError = TEXT("Spec fields must be keyed by name.");
			return false;
		}
		const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
		if (ReservedKeys.Contains(Key))
		{
			continue;
		}
		FProperty* Property = NeoLuaProperty::FindPropertyByName(Struct, Key);
		if (!Property)
		{
			OutError = FString::Printf(TEXT("Unknown field '%s' on %s. Fields: %s"), *Key, *Struct->GetName(), *ListStructFields(Struct));
			return false;
		}
		if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_EditConst | CPF_Deprecated))
		{
			OutError = FString::Printf(TEXT("Field '%s' on %s is read-only."), *Key, *Struct->GetName());
			return false;
		}
		if (!ValuesAreFinite(Pair.second, Key, OutError))
		{
			return false;
		}
		Pending.Add({ Property, Pair.second });
	}

	Out.Struct = Struct;
	Out.Memory = FMemory::Malloc(FMath::Max(1, Struct->GetStructureSize()), Struct->GetMinAlignment());
	Struct->InitializeStruct(Out.Memory);
	for (const FPendingField& Field : Pending)
	{
		FString ApplyError;
		// ApplySolValueToProperty writes at the VALUE pointer (see LuaPropertyTable.cpp
		// ApplyTableToStruct, which passes ContainerPtrToValuePtr).
		if (!NeoLuaProperty::ApplySolValueToProperty(Field.Property, Field.Property->ContainerPtrToValuePtr<void>(Out.Memory), nullptr, Field.Value, ApplyError))
		{
			OutError = FString::Printf(TEXT("Invalid value for field '%s' on %s: %s"), *Field.Property->GetName(), *Struct->GetName(), *ApplyError);
			Out.Reset();
			return false;
		}
	}
	return true;
}

bool NSAIMoverExtension::StageLayeredMove(const sol::table& Spec, FStagedStruct& Out, FString& OutError)
{
	static const TSet<FString> Reserved = { TEXT("struct") };
	return StageStructFromSpec(FLayeredMoveBase::StaticStruct(), Spec, Reserved, Out, OutError);
}

bool NSAIMoverExtension::StageModifier(const sol::table& Spec, FStagedStruct& Out, FString& OutError)
{
	static const TSet<FString> Reserved = { TEXT("struct"), TEXT("stance") };
	const sol::object StanceValue = Spec["stance"];
	EStanceMode Stance = EStanceMode::Invalid;
	const bool bHasStance = StanceValue.valid() && StanceValue != sol::lua_nil;
	if (bHasStance && !ParseStance(StanceValue, Stance, OutError))
	{
		return false;
	}
	if (!StageStructFromSpec(FMovementModifierBase::StaticStruct(), Spec, Reserved, Out, OutError))
	{
		return false;
	}
	const bool bIsStance = Out.Struct->IsChildOf(FStanceModifier::StaticStruct());
	if (bHasStance && !bIsStance)
	{
		OutError = FString::Printf(TEXT("'stance' only applies to StanceModifier, not %s."), *Out.Struct->GetName());
		Out.Reset();
		return false;
	}
	if (bIsStance)
	{
		// FStanceModifier::ActiveStance is a plain member (StanceModifier.h:38),
		// so reflection cannot set it; the typed special case fills it in.
		if (!bHasStance)
		{
			OutError = TEXT("StanceModifier needs stance='Crouch' or 'Prone'.");
			Out.Reset();
			return false;
		}
		static_cast<FStanceModifier*>(Out.Memory)->ActiveStance = Stance;
	}
	return true;
}

bool NSAIMoverExtension::StageInstantEffect(const sol::table& Spec, FStagedStruct& Out, FString& OutError)
{
	static const TSet<FString> Reserved = { TEXT("struct") };
	return StageStructFromSpec(FInstantMovementEffect::StaticStruct(), Spec, Reserved, Out, OutError);
}

bool NSAIMoverExtension::StageActivationParams(const sol::table& Spec, FStagedStruct& Out, FString& OutError)
{
#if UE_VERSION_OLDER_THAN(5, 7, 0)
	(void)Spec;
	Out.Reset();
	OutError = TEXT("unsupported_engine");
	return false;
#else
	static const TSet<FString> Reserved = { TEXT("struct") };
	// The base params struct is a valid activation payload on its own
	// (LayeredMoveBase.h:31-32, DurationMs at :43-44), so it is allowed here.
	return StageStructFromSpec(FLayeredMoveActivationParams::StaticStruct(), Spec, Reserved, Out, OutError, /*bAllowBaseStruct=*/true);
#endif
}

// ─── Binding ─────────────────────────────────────────────────────────────────

void NSAIMoverExtension::BindMoverQueueLua(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("mover_queue_move", [&Session](sol::object Target, sol::object SpecValue, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Failure;
		sol::table Spec;
		if (!RequireSpecTable(SpecValue, Session, TEXT("mover_queue_move"), LuaView, Spec, Failure))
		{
			return Failure;
		}
		FMoverTarget Resolved;
		if (!ResolveQueueTarget(Target, Resolved, Session, TEXT("mover_queue_move"), LuaView, Failure))
		{
			return Failure;
		}
		UMoverComponent* Comp = Resolved.Component;
		const sol::object LogicName = Spec["logic"];
		if (LogicName.valid() && LogicName != sol::lua_nil)
		{
#if UE_VERSION_OLDER_THAN(5, 7, 0)
			Session.Log(TEXT("[FAIL] mover_queue_move -> unsupported_engine (logic path)"));
			return MakeFailure(LuaView, TEXT("unsupported_engine"), TEXT("Layered move logic activation (ULayeredMoveLogic) requires UE 5.7 or newer; use the struct path (spec.struct)."));
#else
			if (!LogicName.is<std::string>())
			{
				return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("spec.logic must be a ULayeredMoveLogic class name."));
			}
			const sol::object Params = Spec["params"];
			if (Params.valid() && Params != sol::lua_nil)
			{
				Session.Log(TEXT("[FAIL] mover_queue_move -> activation params unsupported"));
				return MakeFailure(LuaView, TEXT("unsupported"), TEXT("Activation params are not reachable from C++ on this engine: UMoverComponent::MakeAndQueueLayeredMove is protected and not exported (MoverComponent.h:894, 5.8) and K2_QueueLayeredMoveActivationWithContext is a CustomThunk. Omit spec.params to activate the registered logic class with its default data."));
			}
			UClass* LogicBase = ResolveLayeredMoveLogicClass();
			UClass* LogicClass = LogicBase ? FindMoverClass(NeoLuaStr::ToFString(LogicName.as<std::string>()), LogicBase) : nullptr;
			if (!LogicClass)
			{
				return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("Unknown layered move logic class '%s'. Use mover_catalog('move_logic')."), UTF8_TO_TCHAR(LogicName.as<std::string>().c_str())));
			}
			bool bRegisteredSupported = false;
			bool bRegistered = false;
			for (UObject* Registered : ReadRegisteredMoves(Comp, bRegisteredSupported))
			{
				if (Registered->GetClass()->IsChildOf(LogicClass))
				{
					bRegistered = true;
					break;
				}
			}
			if (!bRegistered)
			{
				bool bPending = false;
				for (UClass* Pending : ReadPendingMoveRegistrations(Comp, false))
				{
					bPending = bPending || Pending->IsChildOf(LogicClass);
				}
				Session.Log(FString::Printf(TEXT("[FAIL] mover_queue_move -> %s not registered"), *LogicClass->GetName()));
				return MakeFailure(LuaView, TEXT("not_registered"), FString::Printf(TEXT("%s is not registered on %s%s. Call mover_register_move first and wait one frame (playtest_wait_frames(1)) so the registration is flushed."), *LogicClass->GetName(), *Comp->GetName(), bPending ? TEXT(" (registration pending until the next simulation tick)") : TEXT("")));
			}
			bool bQueued = false;
			FString Error;
			if (!InvokeClassParamFunction(Comp, TEXT("QueueLayeredMoveActivation"), LogicClass, &bQueued, Error))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mover_queue_move -> %s"), *Error));
				return MakeFailure(LuaView, TEXT("unsupported_engine"), Error);
			}
			if (!bQueued)
			{
				return MakeFailure(LuaView, TEXT("engine_refused"), FString::Printf(TEXT("QueueLayeredMoveActivation(%s) returned false; see LogMover for the reason (unregistered class or invalid InstancedDataStructType)."), *LogicClass->GetName()));
			}
			sol::table Result = LuaView.create_table();
			Result["ok"] = true;
			Result["kind"] = "logic";
			Result["type"] = NeoLuaStr::ToStdString(LogicClass->GetName());
			Result["summary"] = NeoLuaStr::ToStdString(FString::Printf(TEXT("%s activation (default data)"), *LogicClass->GetName()));
			AddTimeStep(Result, Comp);
			Session.Log(FString::Printf(TEXT("[OK] mover_queue_move(%s) -> activated %s"), *Comp->GetName(), *LogicClass->GetName()));
			return Result;
#endif
		}

		FStagedStruct Staged;
		FString Error;
		if (!StageLayeredMove(Spec, Staged, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_queue_move -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}
		FLayeredMoveBase* StagedMove = static_cast<FLayeredMoveBase*>(Staged.Memory);
		// Same clone-then-queue path as the Blueprint thunk (MoverComponent.cpp:1665-1670).
		TSharedPtr<FLayeredMoveBase> Move(StagedMove->Clone());
		const FString Summary = Move->ToSimpleString();
		const FString TypeName = Staged.Struct->GetName();
		Comp->QueueLayeredMove(Move);
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["kind"] = "struct";
		Result["type"] = NeoLuaStr::ToStdString(TypeName);
		Result["summary"] = NeoLuaStr::ToStdString(Summary);
		Result["duration_ms"] = Move->DurationMs;
		AddTimeStep(Result, Comp);
		Session.Log(FString::Printf(TEXT("[OK] mover_queue_move(%s) -> queued %s (%s)"), *Comp->GetName(), *TypeName, *Summary));
		return Result;
	});

	Lua.set_function("mover_queue_modifier", [&Session](sol::object Target, sol::object SpecValue, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Failure;
		sol::table Spec;
		if (!RequireSpecTable(SpecValue, Session, TEXT("mover_queue_modifier"), LuaView, Spec, Failure))
		{
			return Failure;
		}
		FMoverTarget Resolved;
		if (!ResolveQueueTarget(Target, Resolved, Session, TEXT("mover_queue_modifier"), LuaView, Failure))
		{
			return Failure;
		}
		UMoverComponent* Comp = Resolved.Component;
		FStagedStruct Staged;
		FString Error;
		if (!StageModifier(Spec, Staged, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_queue_modifier -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}
		TSharedPtr<FMovementModifierBase> Modifier(static_cast<FMovementModifierBase*>(Staged.Memory)->Clone());
		const FString Summary = Modifier->ToSimpleString();
		const FString TypeName = Staged.Struct->GetName();
		const FMovementModifierHandle Handle = Comp->QueueMovementModifier(Modifier);
		const int32 HandleValue = ModifierHandleToInt(Handle);
		if (HandleValue == 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_queue_modifier(%s) -> simulation returned an invalid handle"), *Comp->GetName()));
			return MakeFailure(LuaView, TEXT("no_simulation"), TEXT("The Mover simulation refused the modifier (invalid handle); the backend may not have initialised yet. Wait a frame and retry."));
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["handle"] = HandleValue;
		Result["type"] = NeoLuaStr::ToStdString(TypeName);
		Result["summary"] = NeoLuaStr::ToStdString(Summary);
		AddTimeStep(Result, Comp);
		Session.Log(FString::Printf(TEXT("[OK] mover_queue_modifier(%s) -> %s handle %d"), *Comp->GetName(), *TypeName, HandleValue));
		return Result;
	});

	Lua.set_function("mover_cancel_modifier", [&Session](sol::object Target, sol::object HandleValue, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		const double HandleNumber = HandleValue.is<double>() ? HandleValue.as<double>() : 0.0;
		if (!HandleValue.is<double>() || !FMath::IsFinite(HandleNumber) || HandleNumber <= 0.0 || HandleNumber > 65535.0 || FMath::Fractional(HandleNumber) != 0.0)
		{
			Session.Log(TEXT("[FAIL] mover_cancel_modifier -> invalid handle"));
			return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("handle must be a modifier handle number between 1 and 65535 (from mover_queue_modifier or mover_state)."));
		}
		FMoverTarget Resolved;
		sol::table Failure;
		if (!ResolveQueueTarget(Target, Resolved, Session, TEXT("mover_cancel_modifier"), LuaView, Failure))
		{
			return Failure;
		}
		UMoverComponent* Comp = Resolved.Component;
		const FMovementModifierHandle Handle(static_cast<uint16>(HandleNumber));
		const bool bWasActive = Comp->IsModifierActiveOrQueued(Handle);
		Comp->CancelModifierFromHandle(Handle);
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["handle"] = static_cast<int32>(HandleNumber);
		Result["was_active"] = bWasActive;
		Session.Log(FString::Printf(TEXT("[OK] mover_cancel_modifier(%s, %d) -> was_active=%s"), *Comp->GetName(), static_cast<int32>(HandleNumber), bWasActive ? TEXT("true") : TEXT("false")));
		return Result;
	});

	Lua.set_function("mover_queue_effect", [&Session](sol::object Target, sol::object SpecValue, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Failure;
		sol::table Spec;
		if (!RequireSpecTable(SpecValue, Session, TEXT("mover_queue_effect"), LuaView, Spec, Failure))
		{
			return Failure;
		}
		FMoverTarget Resolved;
		if (!ResolveQueueTarget(Target, Resolved, Session, TEXT("mover_queue_effect"), LuaView, Failure))
		{
			return Failure;
		}
		UMoverComponent* Comp = Resolved.Component;
		FStagedStruct Staged;
		FString Error;
		if (!StageInstantEffect(Spec, Staged, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_queue_effect -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}
		TSharedPtr<FInstantMovementEffect> Effect(static_cast<FInstantMovementEffect*>(Staged.Memory)->Clone());
		const FString Summary = Effect->ToSimpleString();
		const FString TypeName = Staged.Struct->GetName();
		Comp->QueueInstantMovementEffect(Effect);
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["type"] = NeoLuaStr::ToStdString(TypeName);
		Result["summary"] = NeoLuaStr::ToStdString(Summary);
		AddTimeStep(Result, Comp);
		Session.Log(FString::Printf(TEXT("[OK] mover_queue_effect(%s) -> queued %s"), *Comp->GetName(), *TypeName));
		return Result;
	});

	Lua.set_function("mover_queue_mode", [&Session](sol::object Target, const std::string& Name, sol::optional<bool> ReenterOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		sol::table Failure;
		if (!ResolveQueueTarget(Target, Resolved, Session, TEXT("mover_queue_mode"), LuaView, Failure))
		{
			return Failure;
		}
		UMoverComponent* Comp = Resolved.Component;
		const FName ModeName(*NeoLuaStr::ToFString(Name));
		if (ModeName.IsNone() || !Comp->MovementModes.Contains(ModeName))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_queue_mode -> unknown mode '%s'"), *ModeName.ToString()));
			return MakeFailure(LuaView, TEXT("unknown_mode"), FString::Printf(TEXT("No movement mode named '%s' on %s (see mover_info(...).modes)."), *ModeName.ToString(), *Comp->GetName()));
		}
		const FName Current = Comp->GetMovementModeName();
		Comp->QueueNextMode(ModeName, ReenterOpt.value_or(false));
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["name"] = NeoLuaStr::ToStdString(ModeName.ToString());
		Result["current"] = NeoLuaStr::ToStdString(Current.ToString());
#if UE_VERSION_OLDER_THAN(5, 8, 0)
		// GetNextMovementModeName exists only from 5.8 (MoverComponent.h:552).
		Result["next"] = NeoLuaStr::ToStdString(ModeName.ToString());
		Result["next_mode_supported"] = false;
#else
		Result["next"] = NeoLuaStr::ToStdString(Comp->GetNextMovementModeName().ToString());
		Result["next_mode_supported"] = true;
#endif
		AddTimeStep(Result, Comp);
		Session.Log(FString::Printf(TEXT("[OK] mover_queue_mode(%s, '%s') -> current '%s'"), *Comp->GetName(), *ModeName.ToString(), *Current.ToString()));
		return Result;
	});

	Lua.set_function("mover_cancel_by_tag", [&Session](sol::object Target, sol::object TagValue, sol::optional<bool> ExactOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
#if UE_VERSION_OLDER_THAN(5, 7, 0)
		(void)Target;
		(void)TagValue;
		(void)ExactOpt;
		Session.Log(TEXT("[FAIL] mover_cancel_by_tag -> unsupported_engine"));
		return MakeFailure(LuaView, TEXT("unsupported_engine"), TEXT("CancelFeaturesWithTag requires UE 5.7 or newer."));
#else
		FMoverTarget Resolved;
		sol::table Failure;
		if (!ResolveQueueTarget(Target, Resolved, Session, TEXT("mover_cancel_by_tag"), LuaView, Failure))
		{
			return Failure;
		}
		FGameplayTag Tag;
		FString Error;
		if (!ParseGameplayTag(TagValue, Tag, Error))
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}
		Resolved.Component->CancelFeaturesWithTag(Tag, ExactOpt.value_or(false));
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["tag"] = NeoLuaStr::ToStdString(Tag.ToString());
		Result["exact"] = ExactOpt.value_or(false);
		Session.Log(FString::Printf(TEXT("[OK] mover_cancel_by_tag(%s, %s)"), *Resolved.Component->GetName(), *Tag.ToString()));
		return Result;
#endif
	});

	Lua.set_function("mover_has_features_with_tag", [&Session](sol::object Target, sol::object TagValue, sol::optional<bool> ExactOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
#if UE_VERSION_OLDER_THAN(5, 8, 0)
		(void)Target;
		(void)TagValue;
		(void)ExactOpt;
		Session.Log(TEXT("[FAIL] mover_has_features_with_tag -> unsupported_engine"));
		return MakeFailure(LuaView, TEXT("unsupported_engine"), TEXT("HasFeaturesWithTag requires UE 5.8 or newer; read mover_state(...).active_moves / modifiers instead."));
#else
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_has_features_with_tag -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		FGameplayTag Tag;
		if (!ParseGameplayTag(TagValue, Tag, Error))
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["tag"] = NeoLuaStr::ToStdString(Tag.ToString());
		Result["found"] = Resolved.Component->HasFeaturesWithTag(Tag, ExactOpt.value_or(false));
		Result["is_playing"] = IsMoverPlaying(Resolved.Component);
		return Result;
#endif
	});

	Lua.set_function("mover_tags", [&Session](sol::object Target, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_tags -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		UMoverComponent* Comp = Resolved.Component;
		TArray<FGameplayTag> ToAdd, ToRemove, ToCheck;
		if (OptsOpt.has_value())
		{
			const sol::table Opts = OptsOpt.value();
			if (!ParseTagList(Opts["add"], ToAdd, Error) || !ParseTagList(Opts["remove"], ToRemove, Error) || !ParseTagList(Opts["check"], ToCheck, Error))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] mover_tags -> %s"), *Error));
				return MakeFailure(LuaView, TEXT("invalid_request"), Error);
			}
		}
#if UE_VERSION_OLDER_THAN(5, 6, 0)
		if (ToAdd.Num() > 0 || ToRemove.Num() > 0)
		{
			return MakeFailure(LuaView, TEXT("unsupported_engine"), TEXT("AddGameplayTags/RemoveGameplayTags require UE 5.6 or newer."));
		}
#else
		if (ToAdd.Num() > 0)
		{
			FGameplayTagContainer AddContainer;
			for (const FGameplayTag& Tag : ToAdd)
			{
				AddContainer.AddTag(Tag);
			}
			Comp->AddGameplayTags(AddContainer);
		}
		if (ToRemove.Num() > 0)
		{
			FGameplayTagContainer RemoveContainer;
			for (const FGameplayTag& Tag : ToRemove)
			{
				RemoveContainer.AddTag(Tag);
			}
			Comp->RemoveGameplayTags(RemoveContainer);
		}
#endif
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		sol::table Checked = LuaView.create_table();
		for (const FGameplayTag& Tag : ToAdd)
		{
			Checked[NeoLuaStr::ToStdString(Tag.ToString())] = Comp->HasGameplayTag(Tag, true);
		}
		for (const FGameplayTag& Tag : ToRemove)
		{
			Checked[NeoLuaStr::ToStdString(Tag.ToString())] = Comp->HasGameplayTag(Tag, true);
		}
		for (const FGameplayTag& Tag : ToCheck)
		{
			Checked[NeoLuaStr::ToStdString(Tag.ToString())] = Comp->HasGameplayTag(Tag, true);
		}
		Result["checked"] = Checked;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
		Result["tags"] = LuaView.create_table();
		Result["tags_supported"] = false;
#else
		Result["tags"] = TagArray(LuaView, Comp->GetGameplayTags());
		Result["tags_supported"] = true;
#endif
		Result["added"] = ToAdd.Num();
		Result["removed"] = ToRemove.Num();
		Session.Log(FString::Printf(TEXT("[OK] mover_tags(%s) -> +%d -%d"), *Comp->GetName(), ToAdd.Num(), ToRemove.Num()));
		return Result;
	});
}

#endif // WITH_NSAI_MOVER_INTEGRATION

// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Mover 2.0 integration: target resolution, catalog, design-time and PIE-time
// inspection, transactional movement-mode authoring and move registration.
// Engine references are to UE 5.8 Engine/Plugins/Experimental/Mover unless
// a version is named; 5.5-5.7 differences are gated with UE_VERSION_OLDER_THAN.

#ifndef WITH_NSAI_MOVER_INTEGRATION
#define WITH_NSAI_MOVER_INTEGRATION 0
#endif
#if WITH_NSAI_MOVER_INTEGRATION

#include "MoverExtensionBinding.h"

#include "Misc/EngineVersionComparison.h"
#include "MoverComponent.h"
#include "InstantMovementEffect.h" // MoverComponent.h only forward-declares FInstantMovementEffect before 5.8
#include "MovementMode.h"
#include "MoverSimulationTypes.h"
#include "MoverDataModelTypes.h"
#include "MoverTypes.h"
#include "LayeredMove.h"
#include "MovementModifier.h"
#include "MoveLibrary/MovementUtilsTypes.h"
#include "MoveLibrary/ConstrainedMoveUtils.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"

#include "Lua/LuaActorResolver.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"
#include "Lua/NeoPlaytestWorld.h"

#include "Components/PrimitiveComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/EngineVersion.h"
#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UnrealEdGlobals.h"

// ─── Docs ────────────────────────────────────────────────────────────────────

namespace
{
	const TArray<FLuaFunctionDoc> MoverDocs = {
		{ TEXT("mover_support()"),
		  TEXT("Capability probe for the Mover integration: plugin enabled, engine version and which version-gated features (register_move 5.7+, cancel_by_tag 5.7+, has_features_with_tag/gameplay_tags 5.8, tags_add_remove 5.6+) are available."),
		  TEXT("{ok, available, plugin_enabled, engine_version, reason, features={...}}") },
		{ TEXT("mover_catalog(kind?)"),
		  TEXT("Enumerate what can be queued or added, discovered by reflection (Blueprint/plugin types included). kind = 'moves' (FLayeredMoveBase structs), 'modifiers' (FMovementModifierBase), 'effects' (FInstantMovementEffect), 'modes' (UBaseMovementMode classes), 'move_logic' (ULayeredMoveLogic, 5.7+), 'activation_params' (5.7+), 'shared_settings'. Without kind returns the kind list with counts."),
		  TEXT("{ok, kind, items=[{name, path, base, fields=[{name,type,default,editable}] | shared_settings_classes, gameplay_tags, supports_async, is_blueprint}], supported, note}") },
		{ TEXT("mover_find(target)"),
		  TEXT("Resolve one UMoverComponent and return a handle with info(), state(), help(), list(kind), add('mode', {name=, class=, props=}), configure(mode_or_settings, props), remove(mode), queue_move(spec), queue_modifier(spec), queue_effect(spec), queue_mode(name, reenter), cancel_modifier(handle), register_move(class), sample(opts). target = component/actor object path, actor label, or {actor=|label=|class=|tag=, component=, world='auto'|'editor'|'pie', pie_instance=} (same selector shape as playtest_read_state). world='auto' prefers the active PIE world and falls back to the editor world."),
		  TEXT("handle table with target = component path, or {ok=false, status, error}") },
		{ TEXT("mover_info(target)"),
		  TEXT("Design-time and PIE inspection of a Mover component: backend class, starting mode, every MovementModes entry (class, gameplay tags, transitions, shared settings classes), component transitions, shared settings objects, registered layered-move logic (5.7+), current/next mode, velocity, up direction, gravity and planar constraint. Same result shape in the editor world and in PIE."),
		  TEXT("{ok, component={path,name,class,owner,label,is_character_mover}, world, is_playing, backend_class, backend_async, starting_mode, modes=[...], transitions=[...], shared_settings=[...], registered_moves=[...], current_mode, next_mode, velocity, speed, up_direction, gravity, planar_constraint}") },
		{ TEXT("mover_state(target)"),
		  TEXT("Runtime snapshot from the component's sync state: mode/next mode, velocity and speed, location, orientation, intent, floor check, time step, active/queued layered moves (type, summary, duration, mix mode, priority), movement modifiers with handles, gameplay tags (5.8) and CharacterMover predicates. Works in the editor world too (velocity zero, lists empty) so scripts can diff before/after PIE."),
		  TEXT("{ok, is_playing, mode, next_mode, velocity={x,y,z}, speed, location, orientation, intent, target_orientation, up_direction, gravity, floor={found,...}, movement_base, time_step={server_frame,base_sim_time_ms,step_ms}, active_moves=[...], queued_moves=[...], modifiers={active=[...],queued=[...]}, tags=[...], character={...}}") },
		{ TEXT("mover_add_mode(target, name, mode_class, props?)"),
		  TEXT("Add a movement mode by class (e.g. 'FlyingMode', 'WalkingMode', a Blueprint class path) under a mode name. props are reflected mode properties validated on a transient probe before anything is touched; props.replace=true allows overwriting an existing name. Editor world: one transaction, Modify() and PostEditChangeProperty(MovementModes) so shared settings (e.g. CommonLegacyMovementSettings) are created; Undo removes the mode. PIE: registers with the running simulation."),
		  TEXT("{ok, name, class, mode_path, shared_settings=[...], shared_settings_created=[...]}") },
		{ TEXT("mover_configure_mode(target, name, props)"),
		  TEXT("Reflected property writes on an existing mode object (name = mode name) or on a shared settings object (pass props.settings='CommonLegacyMovementSettings' and name may be ''), e.g. {settings='CommonLegacyMovementSettings', MaxSpeed=1200}. Validate-before-mutate; transactional in the editor world."),
		  TEXT("{ok, target_path, applied=[...]}") },
		{ TEXT("mover_remove_mode(target, name)"),
		  TEXT("Remove a movement mode. Editor world: Modify() and remove the entry from the transactable MovementModes map (Undo restores it; the engine's RemoveMovementMode is avoided because it destroys the mode object). PIE: UMoverComponent::RemoveMovementMode so the simulation unregisters it."),
		  TEXT("{ok, removed, name, warning?}") },
		{ TEXT("mover_set_starting_mode(target, name)"),
		  TEXT("Set StartingMovementMode after checking the name exists in MovementModes. Transactional."),
		  TEXT("{ok, name, previous}") },
		{ TEXT("mover_register_move(target, logic_class)"),
		  TEXT("UE 5.7+: register a ULayeredMoveLogic class (K2_RegisterMove via reflection). Registration is pending until the next simulation tick; the result echoes registered and pending classes. Older engines return status='unsupported_engine'."),
		  TEXT("{ok, pending=true, logic_class, registered=[...], pending_registration=[...], pending_unregistration=[...]}") },
		{ TEXT("mover_unregister_move(target, logic_class)"),
		  TEXT("UE 5.7+: unregister a ULayeredMoveLogic class (K2_UnregisterMove via reflection). Unregistration is pending until the next simulation tick; the result echoes registered and pending classes. Older engines return status='unsupported_engine'."),
		  TEXT("{ok, pending=true, logic_class, registered=[...], pending_registration=[...], pending_unregistration=[...]}") },
		{ TEXT("mover_queue_move(target, spec)"),
		  TEXT("Queue a layered move on the next simulation frame (PIE only, status='no_pie' otherwise). Struct path: spec={struct='LayeredMove_LinearVelocity', Velocity={x=300,y=0,z=0}, DurationMs=1000, MixMode='OverrideVelocity', Priority=0}; every key is a reflected field and the whole call is refused on the first bad key/type/non-finite number. Logic path (5.7+): spec={logic='LaunchMoveLogic'} activates a registered ULayeredMoveLogic class with default data; activation params are not reachable from C++ on this engine (status='unsupported')."),
		  TEXT("{ok, kind='struct'|'logic', type, summary, sim_time_ms, server_frame}") },
		{ TEXT("mover_queue_modifier(target, spec)"),
		  TEXT("Queue a movement modifier (PIE only). spec={struct='StanceModifier', stance='Crouch', DurationMs=-1}; 'stance' is a typed special case because FStanceModifier::ActiveStance is not reflected. Returns the modifier handle number (0 means the simulation refused it)."),
		  TEXT("{ok, handle, type, summary}") },
		{ TEXT("mover_cancel_modifier(target, handle)"),
		  TEXT("Cancel an active or queued modifier by handle after reading IsModifierActiveOrQueued."),
		  TEXT("{ok, handle, was_active}") },
		{ TEXT("mover_queue_effect(target, spec)"),
		  TEXT("Queue an instant movement effect (PIE only): {struct='JumpImpulseEffect', UpwardsSpeed=600}, {struct='TeleportEffect', TargetLocation={x,y,z}}, {struct='ApplyVelocityEffect', VelocityToApply={...}, bAdditiveVelocity=true}."),
		  TEXT("{ok, type, summary}") },
		{ TEXT("mover_queue_mode(target, name, reenter?)"),
		  TEXT("Queue a movement mode change for the next simulation frame (QueueNextMode). Refuses when not playing (the engine silently no-ops) or when the name is not in MovementModes; reads back the next mode name."),
		  TEXT("{ok, current, next, name}") },
		{ TEXT("mover_cancel_by_tag(target, tag, exact?)"),
		  TEXT("UE 5.7+: cancel active/queued layered moves and modifiers carrying a gameplay tag (CancelFeaturesWithTag). Tag names are validated against the tag registry."),
		  TEXT("{ok, tag}") },
		{ TEXT("mover_has_features_with_tag(target, tag, exact?)"),
		  TEXT("UE 5.8: HasFeaturesWithTag readback for active/queued moves and modifiers."),
		  TEXT("{ok, found}") },
		{ TEXT("mover_tags(target, {add=[...], remove=[...]})"),
		  TEXT("Add/remove external gameplay tags on the Mover component (5.6+) and read the active tag set (full list on 5.8 via GetGameplayTags; on older engines only the tags you name are checked with HasGameplayTag)."),
		  TEXT("{ok, tags=[...], checked={tag=bool}, tags_supported}") },
		{ TEXT("mover_sample(target, {frames=10, every=1} | frames)"),
		  TEXT("PIE verification helper: yields the script while the editor ticks and samples mover_state each frame (bounded to 600 frames), so 'queue a move and verify velocity changed' is one script. A bare number is shorthand for {frames=N}. Refuses when PIE is not running or is ending."),
		  TEXT("{ok, frames, samples=[{frame, sim_time_ms, server_frame, mode, speed, velocity, location}], first, last, speed_delta, mode_changed}") },
		{ TEXT("mover_create_test_actor({name?, location?, mover_class?='CharacterMoverComponent', backend?='MoverStandaloneLiaisonComponent', modes?={Flying='FlyingMode'}, starting_mode?='Flying', floor?=false})"),
		  TEXT("Self-seeding editor-world fixture from engine classes only: an Actor with a Pawn-collision CapsuleComponent root, a Mover component using the standalone backend (no NetworkPrediction ticking dependency), the requested modes and starting mode, and an optional /Engine/BasicShapes/Cube floor. Transactional (Undo removes it)."),
		  TEXT("{ok, actor, path, label, component_path, component_name, floor_actor?}") },
		{ TEXT("mover_destroy_test_actor(label_or_path)"),
		  TEXT("Editor-world cleanup for fixtures created by mover_create_test_actor (EditorDestroyActor inside a transaction)."),
		  TEXT("{ok, destroyed}") },
	};

	// ── Small helpers ────────────────────────────────────────────────────────

	bool ReadOptionalNonNegativeInt(const sol::table& Table, const char* Key, TOptional<int32>& Out, FString& OutError)
	{
		const sol::object Value = Table[Key];
		if (!Value.valid() || Value == sol::lua_nil)
		{
			return true;
		}
		if (!Value.is<double>())
		{
			OutError = FString::Printf(TEXT("%s must be a non-negative integer."), UTF8_TO_TCHAR(Key));
			return false;
		}
		const double Number = Value.as<double>();
		if (!FMath::IsFinite(Number) || Number < 0.0 || FMath::Fractional(Number) != 0.0)
		{
			OutError = FString::Printf(TEXT("%s must be a non-negative integer."), UTF8_TO_TCHAR(Key));
			return false;
		}
		Out = static_cast<int32>(Number);
		return true;
	}

	bool MatchesExactClassSelector(const UObject* Object, const FString& Selector)
	{
		if (!Object || Selector.IsEmpty())
		{
			return Selector.IsEmpty();
		}
		const UClass* Class = Object->GetClass();
		return Class->GetName().Equals(Selector, ESearchCase::CaseSensitive)
			|| Class->GetPathName().Equals(Selector, ESearchCase::CaseSensitive);
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	bool IsPIESessionActive()
	{
		return GUnrealEd && GUnrealEd->IsPlayingSessionInEditor()
			&& UE::NeoStack::Playtest::ResolvePIEWorld(TOptional<int32>()) != nullptr;
	}

	bool IsSkippableGeneratedName(const FString& Name)
	{
		return Name.StartsWith(TEXT("SKEL_")) || Name.StartsWith(TEXT("REINST_"))
			|| Name.StartsWith(TEXT("TRASHCLASS_")) || Name.StartsWith(TEXT("PLACEHOLDER-CLASS"));
	}

	sol::table StringArray(sol::state_view Lua, const TArray<FString>& Values)
	{
		sol::table Result = Lua.create_table();
		for (int32 Index = 0; Index < Values.Num(); ++Index)
		{
			Result[Index + 1] = NeoLuaStr::ToStdString(Values[Index]);
		}
		return Result;
	}

	sol::table TagContainerArray(sol::state_view Lua, const FGameplayTagContainer& Tags)
	{
		TArray<FString> Names;
		for (const FGameplayTag& Tag : Tags)
		{
			Names.Add(Tag.ToString());
		}
		return StringArray(Lua, Names);
	}

	bool FinishTargetFromComponent(UMoverComponent* Comp, NSAIMoverExtension::FMoverTarget& Out, FString& OutStatus, FString& OutError)
	{
		if (!IsValid(Comp))
		{
			OutStatus = TEXT("component_not_found");
			OutError = TEXT("Resolved object is not a live MoverComponent.");
			return false;
		}
		Out.Component = Comp;
		Out.Actor = Comp->GetOwner();
		Out.World = Comp->GetWorld();
		Out.bPIE = Out.World && Out.World->WorldType == EWorldType::PIE;
		Out.PIEInstance = INDEX_NONE;
		if (Out.bPIE && GEngine)
		{
			if (const FWorldContext* Context = GEngine->GetWorldContextFromWorld(Out.World))
			{
				Out.PIEInstance = Context->PIEInstance;
			}
		}
		return true;
	}

	bool PickMoverComponent(AActor* Actor, const FString& ComponentSelector, NSAIMoverExtension::FMoverTarget& Out, FString& OutStatus, FString& OutError)
	{
		TArray<UActorComponent*> Components;
		Actor->GetComponents(Components);
		TArray<UActorComponent*> Matches;
		for (UActorComponent* Component : Components)
		{
			if (!IsValid(Component))
			{
				continue;
			}
			if (ComponentSelector.IsEmpty())
			{
				if (Component->IsA<UMoverComponent>())
				{
					Matches.Add(Component);
				}
			}
			else if (Component->GetName().Equals(ComponentSelector, ESearchCase::CaseSensitive)
				|| Component->GetPathName().Equals(ComponentSelector, ESearchCase::CaseSensitive)
				|| MatchesExactClassSelector(Component, ComponentSelector))
			{
				Matches.Add(Component);
			}
		}
		Matches.Sort([](const UActorComponent& Left, const UActorComponent& Right)
		{
			return Left.GetPathName() < Right.GetPathName();
		});
		if (Matches.Num() != 1)
		{
			OutStatus = Matches.IsEmpty() ? TEXT("component_not_found") : TEXT("component_ambiguous");
			OutError = ComponentSelector.IsEmpty()
				? FString::Printf(TEXT("Actor %s has %d MoverComponents; expected exactly one (pass component= to choose)."), *Actor->GetName(), Matches.Num())
				: FString::Printf(TEXT("Component selector '%s' matched %d components on %s; expected exactly one."), *ComponentSelector, Matches.Num(), *Actor->GetName());
			return false;
		}
		UMoverComponent* Mover = Cast<UMoverComponent>(Matches[0]);
		if (!Mover)
		{
			OutStatus = TEXT("component_not_found");
			OutError = FString::Printf(TEXT("Component %s is a %s, not a MoverComponent."), *Matches[0]->GetName(), *Matches[0]->GetClass()->GetName());
			return false;
		}
		return FinishTargetFromComponent(Mover, Out, OutStatus, OutError);
	}

	bool ResolveWorldForSelector(const FString& WorldMode, const TOptional<int32>& PIEInstance, UWorld*& OutWorld, FString& OutStatus, FString& OutError)
	{
		const bool bWantPIE = WorldMode == TEXT("pie") || PIEInstance.IsSet() || (WorldMode == TEXT("auto") && IsPIESessionActive());
		if (bWantPIE)
		{
			OutWorld = UE::NeoStack::Playtest::ResolvePIEWorld(PIEInstance);
			if (!OutWorld || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
			{
				OutStatus = TEXT("no_pie");
				OutError = PIEInstance.IsSet()
					? FString::Printf(TEXT("No active PIE world found for pie_instance %d."), PIEInstance.GetValue())
					: TEXT("No active Play In Editor session. Call playtest_start() first.");
				return false;
			}
			return true;
		}
		OutWorld = GetEditorWorld();
		if (!OutWorld)
		{
			OutStatus = TEXT("no_editor_world");
			OutError = TEXT("No editor world is loaded.");
			return false;
		}
		return true;
	}

	UObject* FindObjectByPath(const FString& Path)
	{
		return StaticFindObject(UObject::StaticClass(), nullptr, *Path, EFindObjectFlags::None);
	}

	// Reads a reflected TArray<TObjectPtr<...>> / TArray<TSubclassOf<...>> on a component.
	TArray<UObject*> ReadObjectArrayProperty(const UObject* Object, const TCHAR* PropertyName, bool* bOutFound = nullptr)
	{
		TArray<UObject*> Result;
		const FArrayProperty* ArrayProperty = Object ? FindFProperty<FArrayProperty>(Object->GetClass(), PropertyName) : nullptr;
		if (bOutFound)
		{
			*bOutFound = ArrayProperty != nullptr;
		}
		if (!ArrayProperty)
		{
			return Result;
		}
		const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(ArrayProperty->Inner);
		if (!Inner)
		{
			return Result;
		}
		FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(const_cast<UObject*>(Object)));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			if (UObject* Entry = Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index)))
			{
				Result.Add(Entry);
			}
		}
		return Result;
	}

	bool ReadBoolProperty(const UObject* Object, const TCHAR* PropertyName, bool& OutValue)
	{
		const FBoolProperty* Property = Object ? FindFProperty<FBoolProperty>(Object->GetClass(), PropertyName) : nullptr;
		if (!Property)
		{
			return false;
		}
		OutValue = Property->GetPropertyValue_InContainer(Object);
		return true;
	}

	sol::table DescribeMode(sol::state_view Lua, const FName& ModeName, const UBaseMovementMode* Mode)
	{
		sol::table Entry = Lua.create_table();
		Entry["name"] = NeoLuaStr::ToStdString(ModeName.ToString());
		if (!Mode)
		{
			Entry["class"] = sol::lua_nil;
			Entry["valid"] = false;
			return Entry;
		}
		Entry["valid"] = true;
		Entry["class"] = NeoLuaStr::ToStdString(Mode->GetClass()->GetName());
		Entry["class_path"] = NeoLuaStr::ToStdString(Mode->GetClass()->GetPathName());
		Entry["path"] = NeoLuaStr::ToStdString(Mode->GetPathName());
		Entry["gameplay_tags"] = TagContainerArray(Lua, Mode->GameplayTags);
		Entry["transition_count"] = Mode->Transitions.Num();
		TArray<FString> SettingsClasses;
		for (const TSubclassOf<UObject>& SettingsClass : Mode->SharedSettingsClasses)
		{
			SettingsClasses.Add(SettingsClass ? SettingsClass->GetName() : FString(TEXT("<null>")));
		}
		Entry["shared_settings_classes"] = StringArray(Lua, SettingsClasses);
		bool bSupportsAsync = false;
		if (ReadBoolProperty(Mode, TEXT("bSupportsAsync"), bSupportsAsync))
		{
			Entry["supports_async"] = bSupportsAsync;
		}
		return Entry;
	}

	// Mode/shared-settings lookup for configure/remove/starting-mode verbs.
	UBaseMovementMode* FindModeByName(UMoverComponent* Comp, const FName& ModeName)
	{
		if (TObjectPtr<UBaseMovementMode>* Found = Comp->MovementModes.Find(ModeName))
		{
			return Found->Get();
		}
		return nullptr;
	}

	UObject* FindSharedSettingsByName(UMoverComponent* Comp, const FString& ClassName)
	{
		using namespace NSAIMoverExtension;
		for (UObject* Settings : ReadSharedSettings(Comp))
		{
			const FString Name = Settings->GetClass()->GetName();
			if (Name == ClassName || (TEXT("U") + Name) == ClassName || Settings->GetClass()->GetPathName() == ClassName)
			{
				return Settings;
			}
		}
		return nullptr;
	}

	TArray<FString> ObjectClassNames(const TArray<UObject*>& Objects)
	{
		TArray<FString> Names;
		for (UObject* Object : Objects)
		{
			Names.Add(Object->GetClass()->GetName());
		}
		return Names;
	}

	// Reflection call of a BlueprintCallable UFUNCTION taking one class parameter.
	// K2_RegisterMove / K2_UnregisterMove / QueueLayeredMoveActivation are not
	// MOVER_API on 5.7/5.8 (MinimalAPI class), so they cannot be linked directly.
	bool InvokeClassParamFunctionImpl(UObject* Receiver, const TCHAR* FunctionName, UClass* ClassArgument, bool* bOutReturn, FString& OutError)
	{
		UFunction* Function = Receiver->FindFunction(FName(FunctionName));
		if (!Function)
		{
			OutError = FString::Printf(TEXT("reflection contract changed: %s::%s is not a UFUNCTION on this engine."), *Receiver->GetClass()->GetName(), FunctionName);
			return false;
		}
		FStructOnScope Params(Function);
		bool bSetClass = false;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			if (!It->HasAnyPropertyFlags(CPF_Parm) || It->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				continue;
			}
			if (FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(*It))
			{
				ObjectProperty->SetObjectPropertyValue_InContainer(Params.GetStructMemory(), ClassArgument);
				bSetClass = true;
			}
		}
		if (!bSetClass)
		{
			OutError = FString::Printf(TEXT("reflection contract changed: %s has no class parameter."), FunctionName);
			return false;
		}
		Receiver->ProcessEvent(Function, Params.GetStructMemory());
		if (bOutReturn)
		{
			*bOutReturn = false;
			if (const FBoolProperty* ReturnProperty = CastField<FBoolProperty>(Function->GetReturnProperty()))
			{
				*bOutReturn = ReturnProperty->GetPropertyValue_InContainer(Params.GetStructMemory());
			}
		}
		return true;
	}

	sol::table DescribeStructFields(sol::state_view Lua, UScriptStruct* Struct)
	{
		using namespace NSAIMoverExtension;
		sol::table Fields = Lua.create_table();
		FStagedStruct Defaults;
		Defaults.Struct = Struct;
		Defaults.Memory = FMemory::Malloc(FMath::Max(1, Struct->GetStructureSize()), Struct->GetMinAlignment());
		Struct->InitializeStruct(Defaults.Memory);
		int32 Index = 1;
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			FProperty* Property = *It;
			sol::table Field = Lua.create_table();
			Field["name"] = NeoLuaStr::ToStdString(Property->GetName());
			Field["type"] = NeoLuaStr::ToStdString(Property->GetCPPType());
			Field["editable"] = !Property->HasAnyPropertyFlags(CPF_Transient | CPF_EditConst | CPF_Deprecated);
			// ReadPropertyAsSol takes the property VALUE pointer, not the struct base
			// (see LuaPropertyTable.cpp ReadStructAsTable, which passes ContainerPtrToValuePtr).
			Field["default"] = NeoLuaProperty::ReadPropertyAsSol(Property, Property->ContainerPtrToValuePtr<void>(Defaults.Memory), Lua);
			Fields[Index++] = Field;
		}
		return Fields;
	}

	// bIncludeBase lists Base itself; used for activation_params where the base
	// struct is a valid payload (LayeredMoveBase.h:31-32), never for the
	// abstract move/modifier/effect bases.
	sol::table CatalogStructs(sol::state_view Lua, const UScriptStruct* Base, bool bIncludeBase = false)
	{
		sol::table Items = Lua.create_table();
		TArray<UScriptStruct*> Structs;
		for (TObjectIterator<UScriptStruct> It; It; ++It)
		{
			if ((bIncludeBase || *It != Base) && It->IsChildOf(Base) && !IsSkippableGeneratedName(It->GetName()))
			{
				Structs.Add(*It);
			}
		}
		Structs.Sort([](const UScriptStruct& Left, const UScriptStruct& Right) { return Left.GetName() < Right.GetName(); });
		for (int32 Index = 0; Index < Structs.Num(); ++Index)
		{
			UScriptStruct* Struct = Structs[Index];
			sol::table Item = Lua.create_table();
			Item["name"] = NeoLuaStr::ToStdString(Struct->GetName());
			Item["path"] = NeoLuaStr::ToStdString(Struct->GetPathName());
			Item["base"] = NeoLuaStr::ToStdString(Struct->GetSuperStruct() ? Struct->GetSuperStruct()->GetName() : FString());
			Item["fields"] = DescribeStructFields(Lua, Struct);
			if (Struct->GetName() == TEXT("StanceModifier"))
			{
				Item["note"] = "ActiveStance is not a reflected field; pass stance='Crouch'|'Prone' to mover_queue_modifier.";
			}
			Items[Index + 1] = Item;
		}
		return Items;
	}

	sol::table CatalogClasses(sol::state_view Lua, const UClass* Base, const UClass* RequiredInterface, bool bDescribeModes)
	{
		sol::table Items = Lua.create_table();
		TArray<UClass*> Classes;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Base && (Class == Base || !Class->IsChildOf(Base)))
			{
				continue;
			}
			if (RequiredInterface && !Class->ImplementsInterface(RequiredInterface))
			{
				continue;
			}
			if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) || IsSkippableGeneratedName(Class->GetName()))
			{
				continue;
			}
			if (RequiredInterface && !Base && !Class->IsChildOf(UObject::StaticClass()))
			{
				continue;
			}
			Classes.Add(Class);
		}
		Classes.Sort([](const UClass& Left, const UClass& Right) { return Left.GetName() < Right.GetName(); });
		for (int32 Index = 0; Index < Classes.Num(); ++Index)
		{
			UClass* Class = Classes[Index];
			sol::table Item = Lua.create_table();
			Item["name"] = NeoLuaStr::ToStdString(Class->GetName());
			Item["path"] = NeoLuaStr::ToStdString(Class->GetPathName());
			Item["base"] = NeoLuaStr::ToStdString(Class->GetSuperClass() ? Class->GetSuperClass()->GetName() : FString());
#if WITH_EDITORONLY_DATA
			Item["is_blueprint"] = Class->ClassGeneratedBy != nullptr;
#endif
			if (bDescribeModes)
			{
				if (const UBaseMovementMode* CDO = Cast<UBaseMovementMode>(Class->GetDefaultObject()))
				{
					sol::table Described = DescribeMode(Lua, NAME_None, CDO);
					Item["shared_settings_classes"] = Described.get<sol::object>("shared_settings_classes");
					Item["gameplay_tags"] = Described.get<sol::object>("gameplay_tags");
					Item["supports_async"] = Described.get<sol::object>("supports_async");
				}
			}
			else if (const UObject* CDO = Class->GetDefaultObject())
			{
				// ULayeredMoveLogic::InstancedDataStructType (LayeredMoveBase.h:252-253) through reflection.
				if (const FObjectPropertyBase* DataType = CastField<FObjectPropertyBase>(FindFProperty<FProperty>(Class, TEXT("InstancedDataStructType"))))
				{
					if (const UObject* DataStruct = DataType->GetObjectPropertyValue_InContainer(CDO))
					{
						Item["instanced_data"] = NeoLuaStr::ToStdString(DataStruct->GetName());
					}
				}
			}
			Items[Index + 1] = Item;
		}
		return Items;
	}

	int32 CountTable(const sol::table& Table)
	{
		int32 Count = 0;
		for (const auto& Pair : Table)
		{
			(void)Pair;
			++Count;
		}
		return Count;
	}

	bool ReadReplaceFlag(const sol::object& Props, bool& bOutReplace, sol::table& OutStripped, sol::state_view Lua, FString& OutError)
	{
		bOutReplace = false;
		OutStripped = Lua.create_table();
		if (!Props.valid() || Props == sol::lua_nil)
		{
			return true;
		}
		if (Props.get_type() != sol::type::table)
		{
			OutError = TEXT("props must be a table of reflected properties.");
			return false;
		}
		for (const auto& Pair : Props.as<sol::table>())
		{
			if (Pair.first.is<std::string>() && Pair.first.as<std::string>() == "replace")
			{
				if (!Pair.second.is<bool>())
				{
					OutError = TEXT("props.replace must be a boolean.");
					return false;
				}
				bOutReplace = Pair.second.as<bool>();
				continue;
			}
			OutStripped[Pair.first] = Pair.second;
		}
		return true;
	}
}

// ─── Public helpers ──────────────────────────────────────────────────────────

const TArray<FLuaFunctionDoc>& NSAIMoverExtension::GetMoverLuaDocs()
{
	return MoverDocs;
}

bool NSAIMoverExtension::InvokeClassParamFunction(UObject* Receiver, const TCHAR* FunctionName, UClass* ClassArgument, bool* bOutReturn, FString& OutError)
{
	return InvokeClassParamFunctionImpl(Receiver, FunctionName, ClassArgument, bOutReturn, OutError);
}

bool NSAIMoverExtension::ResolveMoverTarget(const sol::object& Target, FMoverTarget& Out, FString& OutStatus, FString& OutError)
{
	Out = FMoverTarget();
	if (Target.is<std::string>())
	{
		const FString Selector = NeoLuaStr::ToFString(Target.as<std::string>());
		if (Selector.IsEmpty())
		{
			OutStatus = TEXT("invalid_request");
			OutError = TEXT("Mover target string must be a component/actor object path or an actor label.");
			return false;
		}
		if (Selector.Contains(TEXT(".")) || Selector.Contains(TEXT(":")))
		{
			UObject* Object = FindObjectByPath(Selector);
			if (UMoverComponent* Mover = Cast<UMoverComponent>(Object))
			{
				return FinishTargetFromComponent(Mover, Out, OutStatus, OutError);
			}
			if (AActor* Actor = Cast<AActor>(Object))
			{
				return PickMoverComponent(Actor, FString(), Out, OutStatus, OutError);
			}
			OutStatus = TEXT("actor_not_found");
			OutError = FString::Printf(TEXT("No actor or MoverComponent at object path '%s'."), *Selector);
			return false;
		}
		UWorld* World = nullptr;
		if (!ResolveWorldForSelector(TEXT("auto"), TOptional<int32>(), World, OutStatus, OutError))
		{
			return false;
		}
		AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, Selector);
		if (!Actor)
		{
			OutStatus = TEXT("actor_not_found");
			OutError = FString::Printf(TEXT("No actor named or labelled '%s' in the %s world."), *Selector, World->WorldType == EWorldType::PIE ? TEXT("PIE") : TEXT("editor"));
			return false;
		}
		return PickMoverComponent(Actor, FString(), Out, OutStatus, OutError);
	}

	if (Target.get_type() != sol::type::table)
	{
		OutStatus = TEXT("invalid_request");
		OutError = TEXT("Mover target must be a string (object path or actor label) or a selector table {actor=|label=|class=|tag=, component=, world=, pie_instance=}.");
		return false;
	}

	const sol::table Opts = Target.as<sol::table>();
	TOptional<int32> PIEInstance;
	if (!ReadOptionalNonNegativeInt(Opts, "pie_instance", PIEInstance, OutError))
	{
		OutStatus = TEXT("invalid_request");
		return false;
	}
	const FString ComponentPath = NeoLuaStr::ToFString(Opts.get_or<std::string>("component_path", ""));
	if (!ComponentPath.IsEmpty())
	{
		UMoverComponent* Mover = Cast<UMoverComponent>(FindObjectByPath(ComponentPath));
		if (!Mover)
		{
			OutStatus = TEXT("component_not_found");
			OutError = FString::Printf(TEXT("No MoverComponent at '%s'."), *ComponentPath);
			return false;
		}
		return FinishTargetFromComponent(Mover, Out, OutStatus, OutError);
	}
	const FString ActorSelector = NeoLuaStr::ToFString(Opts.get_or<std::string>("actor", ""));
	const FString LabelSelector = NeoLuaStr::ToFString(Opts.get_or<std::string>("label", ""));
	const FString ClassSelector = NeoLuaStr::ToFString(Opts.get_or<std::string>("class", ""));
	const FString TagSelector = NeoLuaStr::ToFString(Opts.get_or<std::string>("tag", ""));
	const FString ComponentSelector = NeoLuaStr::ToFString(Opts.get_or<std::string>("component", ""));
	FString WorldMode = NeoLuaStr::ToFString(Opts.get_or<std::string>("world", "auto")).ToLower();
	if (WorldMode.IsEmpty())
	{
		WorldMode = TEXT("auto");
	}
	if (WorldMode != TEXT("auto") && WorldMode != TEXT("editor") && WorldMode != TEXT("pie"))
	{
		OutStatus = TEXT("invalid_request");
		OutError = TEXT("world must be 'auto', 'editor' or 'pie'.");
		return false;
	}
	if (ActorSelector.IsEmpty() && LabelSelector.IsEmpty() && ClassSelector.IsEmpty() && TagSelector.IsEmpty())
	{
		OutStatus = TEXT("invalid_request");
		OutError = TEXT("Mover target requires actor, label, class, or tag.");
		return false;
	}

	UWorld* World = nullptr;
	if (!ResolveWorldForSelector(WorldMode, PIEInstance, World, OutStatus, OutError))
	{
		return false;
	}

	TArray<AActor*> Matches;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}
		const bool bActorMatches = ActorSelector.IsEmpty()
			|| Actor->GetName().Equals(ActorSelector, ESearchCase::CaseSensitive)
			|| Actor->GetPathName().Equals(ActorSelector, ESearchCase::CaseSensitive);
		const bool bLabelMatches = LabelSelector.IsEmpty()
#if WITH_EDITOR
			|| Actor->GetActorLabel(false).Equals(LabelSelector, ESearchCase::CaseSensitive)
#endif
			;
		const bool bClassMatches = MatchesExactClassSelector(Actor, ClassSelector);
		bool bTagMatches = TagSelector.IsEmpty();
		for (const FName& Tag : Actor->Tags)
		{
			if (Tag.ToString().Equals(TagSelector, ESearchCase::CaseSensitive))
			{
				bTagMatches = true;
				break;
			}
		}
		if (bActorMatches && bLabelMatches && bClassMatches && bTagMatches)
		{
			Matches.Add(Actor);
		}
	}
	Matches.Sort([](const AActor& Left, const AActor& Right) { return Left.GetPathName() < Right.GetPathName(); });
	if (Matches.Num() != 1)
	{
		OutStatus = Matches.IsEmpty() ? TEXT("actor_not_found") : TEXT("actor_ambiguous");
		OutError = FString::Printf(TEXT("Actor selector matched %d %s actors; expected exactly one."), Matches.Num(), World->WorldType == EWorldType::PIE ? TEXT("PIE") : TEXT("editor"));
		return false;
	}
	return PickMoverComponent(Matches[0], ComponentSelector, Out, OutStatus, OutError);
}

bool NSAIMoverExtension::IsMoverPlaying(const UMoverComponent* Comp)
{
	return IsValid(Comp) && Comp->GetWorld() && Comp->GetWorld()->IsGameWorld() && Comp->HasBegunPlay();
}

bool NSAIMoverExtension::CanQueueOnMover(const UMoverComponent* Comp, FString& OutStatus, FString& OutError)
{
	if (!IsMoverPlaying(Comp))
	{
		OutStatus = TEXT("no_pie");
		OutError = TEXT("Mover queue verbs need a component in an active Play In Editor world that has begun play. Call playtest_start() and playtest_wait_for_pie() first, then resolve the target with world='pie'.");
		return false;
	}
	if (!Comp->BackendClass)
	{
		OutStatus = TEXT("no_backend");
		OutError = TEXT("MoverComponent has no BackendClass; the engine would ignore the queued move (MoverComponent.cpp:1687 ensure).");
		return false;
	}
	return true;
}

UScriptStruct* NSAIMoverExtension::FindMoverStruct(const FString& Name, const UScriptStruct* Base)
{
	if (Name.IsEmpty())
	{
		return nullptr;
	}
	if (Name.StartsWith(TEXT("/")))
	{
		UScriptStruct* Struct = FindObject<UScriptStruct>(nullptr, *Name);
		return Struct && (!Base || Struct->IsChildOf(Base)) ? Struct : nullptr;
	}
	FString Stripped = Name;
	if (Name.Len() > 1 && Name[0] == TEXT('F') && FChar::IsUpper(Name[1]))
	{
		Stripped = Name.Mid(1);
	}
	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		if (Base && !It->IsChildOf(Base))
		{
			continue;
		}
		const FString StructName = It->GetName();
		if (StructName == Name || StructName == Stripped)
		{
			return *It;
		}
	}
	return nullptr;
}

UClass* NSAIMoverExtension::FindMoverClass(const FString& Name, const UClass* Base)
{
	if (Name.IsEmpty())
	{
		return nullptr;
	}
	if (Name.StartsWith(TEXT("/")))
	{
		UObject* Object = FindObjectByPath(Name);
		if (!Object)
		{
			Object = LoadObject<UObject>(nullptr, *Name);
		}
		if (!Object && !Name.EndsWith(TEXT("_C")))
		{
			Object = LoadObject<UObject>(nullptr, *(Name + TEXT("_C")));
		}
		if (UBlueprint* Blueprint = Cast<UBlueprint>(Object))
		{
			Object = Blueprint->GeneratedClass.Get();
		}
		UClass* Class = Cast<UClass>(Object);
		return Class && (!Base || Class->IsChildOf(Base)) ? Class : nullptr;
	}
	FString Stripped = Name;
	if (Name.Len() > 1 && Name[0] == TEXT('U') && FChar::IsUpper(Name[1]))
	{
		Stripped = Name.Mid(1);
	}
	UClass* Found = nullptr;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (Base && !It->IsChildOf(Base))
		{
			continue;
		}
		const FString ClassName = It->GetName();
		if (IsSkippableGeneratedName(ClassName))
		{
			continue;
		}
		if (ClassName == Name || ClassName == Stripped)
		{
			Found = *It;
			// Prefer non-deprecated, live classes when several share a name.
			if (!Found->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Deprecated))
			{
				return Found;
			}
		}
	}
	return Found;
}

UClass* NSAIMoverExtension::ResolveLayeredMoveLogicClass()
{
	return FindObject<UClass>(nullptr, TEXT("/Script/Mover.LayeredMoveLogic"));
}

TArray<UObject*> NSAIMoverExtension::ReadSharedSettings(const UMoverComponent* Comp)
{
	return ReadObjectArrayProperty(Comp, TEXT("SharedSettings"));
}

TArray<UObject*> NSAIMoverExtension::ReadRegisteredMoves(const UMoverComponent* Comp, bool& bOutSupported)
{
	return ReadObjectArrayProperty(Comp, TEXT("RegisteredMoves"), &bOutSupported);
}

TArray<UClass*> NSAIMoverExtension::ReadPendingMoveRegistrations(const UMoverComponent* Comp, bool bUnregistration)
{
	TArray<UClass*> Classes;
	for (UObject* Object : ReadObjectArrayProperty(Comp, bUnregistration ? TEXT("MovesPendingUnregistration") : TEXT("MovesPendingRegistration")))
	{
		if (UClass* Class = Cast<UClass>(Object))
		{
			Classes.Add(Class);
		}
	}
	return Classes;
}

int32 NSAIMoverExtension::ModifierHandleToInt(const FMovementModifierHandle& Handle)
{
	return FCString::Atoi(*Handle.ToString());
}

bool NSAIMoverExtension::StageObjectProperties(UClass* Class, const sol::object& Props, TArray<FStagedObjectEdit>& OutEdits, FString& OutError)
{
	OutEdits.Reset();
	if (!Props.valid() || Props == sol::lua_nil)
	{
		return true;
	}
	if (Props.get_type() != sol::type::table)
	{
		OutError = TEXT("props must be a table keyed by reflected property name.");
		return false;
	}
	if (!Class || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = TEXT("Cannot stage properties on an abstract or missing class.");
		return false;
	}
	UObject* Probe = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient);
	for (const auto& Pair : Props.as<sol::table>())
	{
		if (!Pair.first.is<std::string>())
		{
			OutError = TEXT("props must be keyed by property name.");
			return false;
		}
		const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
		FProperty* Property = NeoLuaProperty::FindPropertyByName(Class, Key);
		if (!Property)
		{
			OutError = FString::Printf(TEXT("Unknown property '%s' on %s. Use class_properties('%s') to list editable settings."), *Key, *Class->GetName(), *Class->GetName());
			return false;
		}
		if (Property->HasAnyPropertyFlags(CPF_EditConst | CPF_Deprecated) || !Property->HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible))
		{
			OutError = FString::Printf(TEXT("Property '%s' on %s is not editable."), *Key, *Class->GetName());
			return false;
		}
		if (Pair.second.is<double>() && !FMath::IsFinite(Pair.second.as<double>()))
		{
			OutError = FString::Printf(TEXT("Property '%s' expects a finite number."), *Key);
			return false;
		}
		FString ApplyError;
		// ApplySolValueToProperty writes at the VALUE pointer it is given
		// (LuaPropertyTable.cpp ApplyTableToStruct passes ContainerPtrToValuePtr);
		// the probe is detached scratch, so no owner/Modify is involved.
		if (!NeoLuaProperty::ApplySolValueToProperty(Property, Property->ContainerPtrToValuePtr<void>(Probe), nullptr, Pair.second, ApplyError))
		{
			OutError = FString::Printf(TEXT("Invalid value for property '%s': %s"), *Key, *ApplyError);
			return false;
		}
		OutEdits.Add({ Property, Pair.second });
	}
	return true;
}

void NSAIMoverExtension::ApplyObjectEdits(UObject* Target, const TArray<FStagedObjectEdit>& Edits, bool bEditorNotify)
{
	for (const FStagedObjectEdit& Edit : Edits)
	{
		if (bEditorNotify)
		{
			Target->PreEditChange(Edit.Property);
		}
		FString ApplyError;
		// Value pointer, not the object base (see StageObjectProperties). The
		// caller owns Modify()/the transaction, so no owner is passed here.
		NeoLuaProperty::ApplySolValueToProperty(Edit.Property, Edit.Property->ContainerPtrToValuePtr<void>(Target), nullptr, Edit.Value, ApplyError);
		if (bEditorNotify)
		{
			FPropertyChangedEvent Event(Edit.Property, EPropertyChangeType::ValueSet);
			Target->PostEditChangeProperty(Event);
		}
	}
}

namespace
{
	// Creates the shared settings objects required by Mode (and its transitions)
	// that Comp does not hold yet, appending them to the private
	// UMoverComponent::SharedSettings array through reflection
	// (MoverComponent.h:915 on 5.8). Mirrors RefreshSharedSettings
	// (MoverComponent.cpp:1436-1500) which is protected and cannot be called here.
	bool EnsureSharedSettingsForMode(UMoverComponent* Comp, const UBaseMovementMode* Mode, FString& OutError)
	{
		using namespace NSAIMoverExtension;
		// Plain UClass* so AddUnique compares pointers; null entries are skipped
		// exactly like RefreshSharedSettings does.
		TArray<UClass*> Required;
		for (const TSubclassOf<UObject>& SettingsClass : Mode->SharedSettingsClasses)
		{
			if (SettingsClass.Get())
			{
				Required.AddUnique(SettingsClass.Get());
			}
		}
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
		// Transition-owned settings classes exist from 5.6 (MovementModeTransition.h:76).
		for (const UBaseMovementModeTransition* Transition : Mode->Transitions)
		{
			if (!IsValid(Transition))
			{
				continue;
			}
			for (const TSubclassOf<UObject>& SettingsClass : Transition->SharedSettingsClasses)
			{
				if (SettingsClass.Get())
				{
					Required.AddUnique(SettingsClass.Get());
				}
			}
		}
#endif
		if (Required.Num() == 0)
		{
			return true;
		}
		const FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(Comp->GetClass(), TEXT("SharedSettings"));
		const FObjectPropertyBase* Inner = ArrayProperty ? CastField<FObjectPropertyBase>(ArrayProperty->Inner) : nullptr;
		if (!Inner)
		{
			OutError = TEXT("UMoverComponent::SharedSettings is not reachable through reflection on this engine; add the mode before play so RefreshSharedSettings creates its settings objects.");
			return false;
		}
		const TArray<UObject*> Existing = ReadSharedSettings(Comp);
		FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Comp));
		for (UClass* SettingsClass : Required)
		{
			bool bFound = false;
			for (const UObject* Settings : Existing)
			{
				if (Settings->IsA(SettingsClass))
				{
					bFound = true;
					break;
				}
			}
			if (bFound)
			{
				continue;
			}
			UObject* NewSettings = NewObject<UObject>(Comp, SettingsClass, NAME_None, Comp->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional);
			const int32 Index = Helper.AddValue();
			Inner->SetObjectPropertyValue(Helper.GetRawPtr(Index), NewSettings);
		}
		return true;
	}
}

bool NSAIMoverExtension::AddMovementModeAuthored(UMoverComponent* Comp, FName ModeName, UClass* ModeClass, const TArray<FStagedObjectEdit>& Edits, bool bReplace, UObject*& OutMode, FString& OutError)
{
	OutMode = nullptr;
	if (ModeName.IsNone())
	{
		OutError = TEXT("Mode name must not be empty.");
		return false;
	}
	if (!ModeClass || !ModeClass->IsChildOf(UBaseMovementMode::StaticClass()))
	{
		OutError = TEXT("mode_class must resolve to a UBaseMovementMode subclass (see mover_catalog('modes')).");
		return false;
	}
	if (ModeClass->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = FString::Printf(TEXT("Movement mode class %s is abstract and cannot be instantiated."), *ModeClass->GetName());
		return false;
	}
	if (Comp->MovementModes.Contains(ModeName) && !bReplace)
	{
		OutError = FString::Printf(TEXT("A movement mode named '%s' already exists; pass props.replace=true to overwrite it."), *ModeName.ToString());
		return false;
	}

	const bool bPlaying = IsMoverPlaying(Comp);
	Comp->Modify();
	UBaseMovementMode* NewMode = NewObject<UBaseMovementMode>(Comp, ModeClass, NAME_None, RF_Transactional);
	ApplyObjectEdits(NewMode, Edits, false);
	if (bPlaying)
	{
		// AddMovementModeFromObject registers the mode with the running
		// simulation (MoverComponent.cpp:2005-2045 -> Simulation->RegisterMovementMode),
		// and UMovementModeStateMachine::RegisterMovementMode calls
		// Mode->OnRegistered synchronously (MovementModeStateMachine.cpp:41-54).
		// Modes look their settings up there (UFlyingMode::OnRegistered ensures on
		// a missing UCommonLegacyMovementSettings, FlyingMode.cpp:176-177), but
		// RefreshSharedSettings is protected (MoverComponent.h:816) and would
		// only run afterwards through PostEditChangeProperty, so create any
		// missing settings objects first with the same shape the engine uses
		// (MoverComponent.cpp:1466-1467).
		if (!EnsureSharedSettingsForMode(Comp, NewMode, OutError))
		{
			return false;
		}
		if (!Comp->AddMovementModeFromObject(ModeName, NewMode))
		{
			OutError = TEXT("UMoverComponent::AddMovementModeFromObject refused the mode (see LogMover).");
			return false;
		}
	}
	else
	{
		Comp->MovementModes.Remove(ModeName);
		Comp->MovementModes.Add(ModeName, NewMode);
	}
	OutMode = NewMode;
	return true;
}

void NSAIMoverExtension::NotifyMovementModesChanged(UMoverComponent* Comp)
{
	FProperty* ModesProperty = FindFProperty<FProperty>(UMoverComponent::StaticClass(), GET_MEMBER_NAME_CHECKED(UMoverComponent, MovementModes));
	FPropertyChangedEvent Event(ModesProperty, EPropertyChangeType::ValueSet);
	// PostEditChangeProperty is protected on UMoverComponent (5.8); dispatch
	// through the public UObject entry point.
	UObject* AsObject = Comp;
	AsObject->PostEditChangeProperty(Event);
}

sol::table NSAIMoverExtension::MakeVectorTable(sol::state_view Lua, const FVector& Value)
{
	sol::table Result = Lua.create_table();
	Result["x"] = Value.X;
	Result["y"] = Value.Y;
	Result["z"] = Value.Z;
	return Result;
}

sol::table NSAIMoverExtension::MakeRotatorTable(sol::state_view Lua, const FRotator& Value)
{
	sol::table Result = Lua.create_table();
	Result["pitch"] = Value.Pitch;
	Result["yaw"] = Value.Yaw;
	Result["roll"] = Value.Roll;
	return Result;
}

sol::table NSAIMoverExtension::MakeFailure(sol::state_view Lua, const FString& Status, const FString& Error)
{
	sol::table Result = Lua.create_table();
	Result["ok"] = false;
	Result["status"] = NeoLuaStr::ToStdString(Status);
	Result["error"] = NeoLuaStr::ToStdString(Error);
	Result["message"] = NeoLuaStr::ToStdString(Error);
	return Result;
}

sol::table NSAIMoverExtension::MakeTargetInfo(sol::state_view Lua, const FMoverTarget& Target)
{
	sol::table Result = Lua.create_table();
	Result["ok"] = true;
	Result["component_path"] = NeoLuaStr::ToStdString(Target.Component->GetPathName());
	Result["component_name"] = NeoLuaStr::ToStdString(Target.Component->GetName());
	Result["class"] = NeoLuaStr::ToStdString(Target.Component->GetClass()->GetName());
	Result["actor"] = Target.Actor ? sol::make_object(Lua, NeoLuaStr::ToStdString(Target.Actor->GetName())) : sol::make_object(Lua, sol::lua_nil);
	Result["actor_path"] = Target.Actor ? sol::make_object(Lua, NeoLuaStr::ToStdString(Target.Actor->GetPathName())) : sol::make_object(Lua, sol::lua_nil);
#if WITH_EDITOR
	Result["label"] = Target.Actor ? sol::make_object(Lua, NeoLuaStr::ToStdString(Target.Actor->GetActorLabel(false))) : sol::make_object(Lua, sol::lua_nil);
#endif
	Result["world"] = Target.bPIE ? "pie" : "editor";
	Result["pie_instance"] = Target.PIEInstance;
	Result["is_playing"] = IsMoverPlaying(Target.Component);
	return Result;
}

sol::table NSAIMoverExtension::BuildMoverStateTable(sol::state_view Lua, const FMoverTarget& Target)
{
	UMoverComponent* Comp = Target.Component;
	sol::table Result = Lua.create_table();
	Result["ok"] = true;
	Result["component_path"] = NeoLuaStr::ToStdString(Comp->GetPathName());
	Result["world"] = Target.bPIE ? "pie" : "editor";
	Result["is_playing"] = IsMoverPlaying(Comp);
	Result["mode"] = NeoLuaStr::ToStdString(Comp->GetMovementModeName().ToString());
#if UE_VERSION_OLDER_THAN(5, 8, 0)
	// GetNextMovementModeName exists only from 5.8 (MoverComponent.h:552).
	Result["next_mode"] = NeoLuaStr::ToStdString(Comp->GetMovementModeName().ToString());
	Result["next_mode_supported"] = false;
#else
	Result["next_mode"] = NeoLuaStr::ToStdString(Comp->GetNextMovementModeName().ToString());
	Result["next_mode_supported"] = true;
#endif

	const FVector Velocity = Comp->GetVelocity();
	Result["velocity"] = MakeVectorTable(Lua, Velocity);
	Result["speed"] = Velocity.Size();
	Result["intent"] = MakeVectorTable(Lua, Comp->GetMovementIntent());
	Result["target_orientation"] = MakeRotatorTable(Lua, Comp->GetTargetOrientation());
	Result["up_direction"] = MakeVectorTable(Lua, Comp->GetUpDirection());
	Result["gravity"] = MakeVectorTable(Lua, Comp->GetGravityAcceleration());

	const FMoverSyncState& SyncState = Comp->GetSyncState();
	if (const FMoverDefaultSyncState* DefaultState = SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
	{
		Result["location"] = MakeVectorTable(Lua, DefaultState->GetLocation_WorldSpace());
		Result["orientation"] = MakeRotatorTable(Lua, DefaultState->GetOrientation_WorldSpace());
		Result["sync_velocity"] = MakeVectorTable(Lua, DefaultState->GetVelocity_WorldSpace());
	}
	else if (Target.Actor)
	{
		Result["location"] = MakeVectorTable(Lua, Target.Actor->GetActorLocation());
		Result["orientation"] = MakeRotatorTable(Lua, Target.Actor->GetActorRotation());
	}

	if (UPrimitiveComponent* Base = Comp->GetMovementBase())
	{
		Result["movement_base"] = NeoLuaStr::ToStdString(Base->GetPathName());
	}

	sol::table Floor = Lua.create_table();
	FHitResult FloorHit;
	const bool bFloorFound = Comp->TryGetFloorCheckHitResult(FloorHit);
	Floor["found"] = bFloorFound;
	if (bFloorFound)
	{
		Floor["distance"] = FloorHit.Distance;
		Floor["blocking"] = static_cast<bool>(FloorHit.bBlockingHit);
		Floor["normal"] = MakeVectorTable(Lua, FloorHit.ImpactNormal);
		Floor["location"] = MakeVectorTable(Lua, FloorHit.ImpactPoint);
		if (AActor* HitActor = FloorHit.GetActor())
		{
			Floor["actor"] = NeoLuaStr::ToStdString(HitActor->GetName());
		}
	}
	Result["floor"] = Floor;

	const FMoverTimeStep& TimeStep = Comp->GetLastTimeStep();
	sol::table TimeStepTable = Lua.create_table();
	TimeStepTable["server_frame"] = TimeStep.ServerFrame;
	TimeStepTable["base_sim_time_ms"] = TimeStep.BaseSimTimeMs;
	TimeStepTable["step_ms"] = TimeStep.StepMs;
	Result["time_step"] = TimeStepTable;

	const UEnum* MixModeEnum = StaticEnum<EMoveMixMode>();
	auto DescribeMove = [&](const TSharedPtr<FLayeredMoveBase>& Move) -> sol::table
	{
		sol::table Entry = Lua.create_table();
		if (!Move.IsValid())
		{
			Entry["type"] = "<invalid>";
			return Entry;
		}
		Entry["type"] = NeoLuaStr::ToStdString(Move->GetScriptStruct() ? Move->GetScriptStruct()->GetName() : FString());
		Entry["summary"] = NeoLuaStr::ToStdString(Move->ToSimpleString());
		Entry["duration_ms"] = Move->DurationMs;
		Entry["start_sim_time_ms"] = Move->StartSimTimeMs;
		Entry["mix_mode"] = NeoLuaStr::ToStdString(MixModeEnum ? MixModeEnum->GetNameStringByValue(static_cast<int64>(Move->MixMode)) : FString());
		Entry["priority"] = static_cast<int32>(Move->Priority);
		return Entry;
	};
	sol::table ActiveMoves = Lua.create_table();
	sol::table QueuedMoves = Lua.create_table();
	{
		int32 Index = 1;
#if UE_VERSION_OLDER_THAN(5, 6, 0)
		for (auto It = SyncState.LayeredMoves.GetActiveMovesIterator(); It; ++It)
		{
			ActiveMoves[Index++] = DescribeMove(*It);
		}
		Index = 1;
		for (auto It = SyncState.LayeredMoves.GetQueuedMovesIterator(); It; ++It)
		{
			QueuedMoves[Index++] = DescribeMove(*It);
		}
#else
		for (const TSharedPtr<FLayeredMoveBase>& Move : SyncState.LayeredMoves.GetActiveMoves())
		{
			ActiveMoves[Index++] = DescribeMove(Move);
		}
		Index = 1;
		for (const TSharedPtr<FLayeredMoveBase>& Move : SyncState.LayeredMoves.GetQueuedMoves())
		{
			QueuedMoves[Index++] = DescribeMove(Move);
		}
#endif
	}
	Result["active_moves"] = ActiveMoves;
	Result["queued_moves"] = QueuedMoves;

	auto DescribeModifier = [&](const TSharedPtr<FMovementModifierBase>& Modifier) -> sol::table
	{
		sol::table Entry = Lua.create_table();
		if (!Modifier.IsValid())
		{
			Entry["type"] = "<invalid>";
			return Entry;
		}
		Entry["type"] = NeoLuaStr::ToStdString(Modifier->GetScriptStruct() ? Modifier->GetScriptStruct()->GetName() : FString());
		Entry["summary"] = NeoLuaStr::ToStdString(Modifier->ToSimpleString());
		Entry["handle"] = ModifierHandleToInt(Modifier->GetHandle());
		Entry["duration_ms"] = Modifier->DurationMs;
		Entry["start_sim_time_ms"] = Modifier->StartSimTimeMs;
		return Entry;
	};
	sol::table Modifiers = Lua.create_table();
	sol::table ActiveModifiers = Lua.create_table();
	sol::table QueuedModifiers = Lua.create_table();
	{
		int32 Index = 1;
		for (auto It = SyncState.MovementModifiers.GetActiveModifiersIterator(); It; ++It)
		{
			ActiveModifiers[Index++] = DescribeModifier(*It);
		}
		Index = 1;
		for (auto It = SyncState.MovementModifiers.GetQueuedModifiersIterator(); It; ++It)
		{
			QueuedModifiers[Index++] = DescribeModifier(*It);
		}
	}
	Modifiers["active"] = ActiveModifiers;
	Modifiers["queued"] = QueuedModifiers;
	Result["modifiers"] = Modifiers;

#if UE_VERSION_OLDER_THAN(5, 8, 0)
	Result["tags"] = Lua.create_table();
	Result["tags_supported"] = false;
#else
	Result["tags"] = TagContainerArray(Lua, Comp->GetGameplayTags());
	Result["tags_supported"] = true;
#endif

	if (const UCharacterMoverComponent* Character = Cast<UCharacterMoverComponent>(Comp))
	{
		sol::table CharacterTable = Lua.create_table();
		CharacterTable["is_crouching"] = Character->IsCrouching();
		CharacterTable["is_flying"] = Character->IsFlying();
		CharacterTable["is_falling"] = Character->IsFalling();
		CharacterTable["is_airborne"] = Character->IsAirborne();
		CharacterTable["is_on_ground"] = Character->IsOnGround();
		CharacterTable["is_swimming"] = Character->IsSwimming();
		CharacterTable["can_jump"] = Character->CanActorJump();
		Result["character"] = CharacterTable;
		Result["is_character_mover"] = true;
	}
	else
	{
		Result["is_character_mover"] = false;
	}
	return Result;
}

// ─── Binding ─────────────────────────────────────────────────────────────────

void NSAIMoverExtension::BindMoverCoreLua(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("mover_support", [](sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["available"] = true;
		Result["plugin_enabled"] = IPluginManager::Get().FindEnabledPlugin(TEXT("Mover")).IsValid();
		Result["engine_version"] = NeoLuaStr::ToStdString(FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION));
		Result["reason"] = "";
		sol::table Features = LuaView.create_table();
		Features["register_move"] = !UE_VERSION_OLDER_THAN(5, 7, 0);
		Features["move_logic_activation"] = !UE_VERSION_OLDER_THAN(5, 7, 0);
		Features["activation_params"] = false;
		Features["cancel_by_tag"] = !UE_VERSION_OLDER_THAN(5, 7, 0);
		Features["has_features_with_tag"] = !UE_VERSION_OLDER_THAN(5, 8, 0);
		Features["gameplay_tags_list"] = !UE_VERSION_OLDER_THAN(5, 8, 0);
		Features["tags_add_remove"] = !UE_VERSION_OLDER_THAN(5, 6, 0);
		Features["next_mode_name"] = !UE_VERSION_OLDER_THAN(5, 8, 0);
		Features["backend_async"] = !UE_VERSION_OLDER_THAN(5, 8, 0);
		Result["features"] = Features;
		return Result;
	});

	Lua.set_function("_mover_resolve", [&Session](sol::object Target, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_find -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		return MakeTargetInfo(LuaView, Resolved);
	});

	Lua.set_function("mover_catalog", [&Session](sol::optional<std::string> KindOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		const FString Kind = NeoLuaStr::ToFStringOpt(KindOpt).ToLower();
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["engine_version"] = NeoLuaStr::ToStdString(FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION));
		const TArray<FString> Kinds = { TEXT("moves"), TEXT("modifiers"), TEXT("effects"), TEXT("modes"), TEXT("move_logic"), TEXT("activation_params"), TEXT("shared_settings") };
		Result["kinds"] = StringArray(LuaView, Kinds);
		Result["supported"] = true;

		const UClass* SettingsInterface = FindObject<UClass>(nullptr, TEXT("/Script/Mover.MovementSettingsInterface"));
		if (Kind.IsEmpty())
		{
			sol::table Counts = LuaView.create_table();
			Counts["moves"] = CountTable(CatalogStructs(LuaView, FLayeredMoveBase::StaticStruct()));
			Counts["modifiers"] = CountTable(CatalogStructs(LuaView, FMovementModifierBase::StaticStruct()));
			Counts["effects"] = CountTable(CatalogStructs(LuaView, FInstantMovementEffect::StaticStruct()));
			Counts["modes"] = CountTable(CatalogClasses(LuaView, UBaseMovementMode::StaticClass(), nullptr, true));
			const UClass* LogicClass = ResolveLayeredMoveLogicClass();
			Counts["move_logic"] = LogicClass ? CountTable(CatalogClasses(LuaView, LogicClass, nullptr, false)) : 0;
			const UScriptStruct* ParamsStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Mover.LayeredMoveActivationParams"));
			Counts["activation_params"] = ParamsStruct ? CountTable(CatalogStructs(LuaView, ParamsStruct, true)) : 0;
			Counts["shared_settings"] = SettingsInterface ? CountTable(CatalogClasses(LuaView, nullptr, SettingsInterface, false)) : 0;
			Result["counts"] = Counts;
			return Result;
		}
		Result["kind"] = NeoLuaStr::ToStdString(Kind);
		if (Kind == TEXT("moves"))
		{
			Result["items"] = CatalogStructs(LuaView, FLayeredMoveBase::StaticStruct());
		}
		else if (Kind == TEXT("modifiers"))
		{
			Result["items"] = CatalogStructs(LuaView, FMovementModifierBase::StaticStruct());
		}
		else if (Kind == TEXT("effects"))
		{
			Result["items"] = CatalogStructs(LuaView, FInstantMovementEffect::StaticStruct());
		}
		else if (Kind == TEXT("modes"))
		{
			Result["items"] = CatalogClasses(LuaView, UBaseMovementMode::StaticClass(), nullptr, true);
		}
		else if (Kind == TEXT("move_logic"))
		{
			const UClass* LogicClass = ResolveLayeredMoveLogicClass();
			if (!LogicClass)
			{
				Result["items"] = LuaView.create_table();
				Result["supported"] = false;
				Result["note"] = "ULayeredMoveLogic requires UE 5.7+ (LayeredMoveBase.h).";
			}
			else
			{
				Result["items"] = CatalogClasses(LuaView, LogicClass, nullptr, false);
			}
		}
		else if (Kind == TEXT("activation_params"))
		{
			const UScriptStruct* ParamsStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Mover.LayeredMoveActivationParams"));
			if (!ParamsStruct)
			{
				Result["items"] = LuaView.create_table();
				Result["supported"] = false;
				Result["note"] = "FLayeredMoveActivationParams requires UE 5.7+ (LayeredMoveBase.h).";
			}
			else
			{
				Result["items"] = CatalogStructs(LuaView, ParamsStruct, true);
				Result["note"] = "Listed for reference (the base LayeredMoveActivationParams is itself a valid payload): contextual activation is not reachable from C++ (UMoverComponent::MakeAndQueueLayeredMove is protected and not exported, MoverComponent.h:894 on 5.8), mover_queue_move({logic=...}) activates with default data.";
			}
		}
		else if (Kind == TEXT("shared_settings"))
		{
			Result["items"] = SettingsInterface ? CatalogClasses(LuaView, nullptr, SettingsInterface, false) : LuaView.create_table();
		}
		else
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_catalog('%s') -> unknown kind"), *Kind));
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("Unknown catalog kind '%s'. Kinds: moves, modifiers, effects, modes, move_logic, activation_params, shared_settings."), *Kind));
		}
		return Result;
	});

	Lua.set_function("mover_info", [&Session](sol::object Target, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_info -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		UMoverComponent* Comp = Resolved.Component;
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		sol::table ComponentInfo = LuaView.create_table();
		ComponentInfo["path"] = NeoLuaStr::ToStdString(Comp->GetPathName());
		ComponentInfo["name"] = NeoLuaStr::ToStdString(Comp->GetName());
		ComponentInfo["class"] = NeoLuaStr::ToStdString(Comp->GetClass()->GetName());
		ComponentInfo["owner"] = Resolved.Actor ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Resolved.Actor->GetName())) : sol::make_object(LuaView, sol::lua_nil);
#if WITH_EDITOR
		ComponentInfo["label"] = Resolved.Actor ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Resolved.Actor->GetActorLabel(false))) : sol::make_object(LuaView, sol::lua_nil);
#endif
		ComponentInfo["is_character_mover"] = Comp->IsA<UCharacterMoverComponent>();
		Result["component"] = ComponentInfo;
		Result["world"] = Resolved.bPIE ? "pie" : "editor";
		Result["pie_instance"] = Resolved.PIEInstance;
		Result["is_playing"] = IsMoverPlaying(Comp);
		Result["backend_class"] = Comp->BackendClass ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Comp->BackendClass->GetName())) : sol::make_object(LuaView, sol::lua_nil);
#if UE_VERSION_OLDER_THAN(5, 8, 0)
		Result["backend_async"] = sol::lua_nil;
#else
		Result["backend_async"] = Comp->IsBackendAsync();
#endif
		Result["starting_mode"] = NeoLuaStr::ToStdString(Comp->StartingMovementMode.ToString());

		TArray<FName> ModeNames;
		Comp->MovementModes.GetKeys(ModeNames);
		ModeNames.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });
		sol::table Modes = LuaView.create_table();
		for (int32 Index = 0; Index < ModeNames.Num(); ++Index)
		{
			Modes[Index + 1] = DescribeMode(LuaView, ModeNames[Index], FindModeByName(Comp, ModeNames[Index]));
		}
		Result["modes"] = Modes;
		Result["mode_count"] = ModeNames.Num();

		sol::table Transitions = LuaView.create_table();
		for (int32 Index = 0; Index < Comp->Transitions.Num(); ++Index)
		{
			sol::table Entry = LuaView.create_table();
			Entry["index"] = Index + 1;
			Entry["class"] = Comp->Transitions[Index] ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Comp->Transitions[Index]->GetClass()->GetName())) : sol::make_object(LuaView, sol::lua_nil);
			Transitions[Index + 1] = Entry;
		}
		Result["transitions"] = Transitions;

		const TArray<UObject*> Settings = ReadSharedSettings(Comp);
		sol::table SettingsTable = LuaView.create_table();
		for (int32 Index = 0; Index < Settings.Num(); ++Index)
		{
			sol::table Entry = LuaView.create_table();
			Entry["class"] = NeoLuaStr::ToStdString(Settings[Index]->GetClass()->GetName());
			Entry["path"] = NeoLuaStr::ToStdString(Settings[Index]->GetPathName());
			SettingsTable[Index + 1] = Entry;
		}
		Result["shared_settings"] = SettingsTable;

		bool bRegisteredSupported = false;
		const TArray<UObject*> Registered = ReadRegisteredMoves(Comp, bRegisteredSupported);
		Result["registered_moves"] = StringArray(LuaView, ObjectClassNames(Registered));
		Result["registered_moves_supported"] = bRegisteredSupported;
		TArray<FString> PendingNames;
		for (UClass* Pending : ReadPendingMoveRegistrations(Comp, false))
		{
			PendingNames.Add(Pending->GetName());
		}
		Result["pending_registration"] = StringArray(LuaView, PendingNames);

		Result["current_mode"] = NeoLuaStr::ToStdString(Comp->GetMovementModeName().ToString());
#if UE_VERSION_OLDER_THAN(5, 8, 0)
		// GetNextMovementModeName exists only from 5.8 (MoverComponent.h:552).
		Result["next_mode"] = NeoLuaStr::ToStdString(Comp->GetMovementModeName().ToString());
		Result["next_mode_supported"] = false;
#else
		Result["next_mode_supported"] = true;
		Result["next_mode"] = NeoLuaStr::ToStdString(Comp->GetNextMovementModeName().ToString());
#endif
		const FVector Velocity = Comp->GetVelocity();
		Result["velocity"] = MakeVectorTable(LuaView, Velocity);
		Result["speed"] = Velocity.Size();
		Result["up_direction"] = MakeVectorTable(LuaView, Comp->GetUpDirection());
		Result["gravity"] = MakeVectorTable(LuaView, Comp->GetGravityAcceleration());
		Result["planar_constraint"] = NeoLuaProperty::ReadStructAsTable(FPlanarConstraint::StaticStruct(), &Comp->GetPlanarConstraint(), LuaView);
		Session.Log(FString::Printf(TEXT("[OK] mover_info(%s) -> %d modes, starting '%s'"), *Comp->GetPathName(), ModeNames.Num(), *Comp->StartingMovementMode.ToString()));
		return Result;
	});

	Lua.set_function("mover_state", [&Session](sol::object Target, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_state -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		return BuildMoverStateTable(LuaView, Resolved);
	});

	Lua.set_function("mover_add_mode", [&Session](sol::object Target, const std::string& Name, const std::string& ModeClassName, sol::optional<sol::object> PropsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_add_mode -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		UMoverComponent* Comp = Resolved.Component;
		const FString ModeName = NeoLuaStr::ToFString(Name);
		if (ModeName.IsEmpty())
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("Mode name must not be empty."));
		}
		UClass* ModeClass = FindMoverClass(NeoLuaStr::ToFString(ModeClassName), UBaseMovementMode::StaticClass());
		if (!ModeClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_add_mode -> unknown mode class '%s'"), UTF8_TO_TCHAR(ModeClassName.c_str())));
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("Unknown movement mode class '%s'. Use mover_catalog('modes')."), UTF8_TO_TCHAR(ModeClassName.c_str())));
		}
		if (ModeClass->HasAnyClassFlags(CLASS_Abstract))
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("Movement mode class %s is abstract and cannot be instantiated."), *ModeClass->GetName()));
		}
		bool bReplace = false;
		sol::table Props;
		if (!ReadReplaceFlag(PropsOpt.has_value() ? PropsOpt.value() : sol::object(sol::lua_nil), bReplace, Props, LuaView, Error))
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}
		if (Comp->MovementModes.Contains(FName(*ModeName)) && !bReplace)
		{
			return MakeFailure(LuaView, TEXT("exists"), FString::Printf(TEXT("A movement mode named '%s' already exists; pass props.replace=true to overwrite it."), *ModeName));
		}
		TArray<FStagedObjectEdit> Edits;
		if (!StageObjectProperties(ModeClass, Props, Edits, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_add_mode -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}

		const TArray<FString> SettingsBefore = ObjectClassNames(ReadSharedSettings(Comp));
		TUniquePtr<FScopedTransaction> Transaction;
		if (!Resolved.bPIE)
		{
			Transaction = MakeUnique<FScopedTransaction>(NSLOCTEXT("NeoStackMover", "AddMovementMode", "Mover: Add Movement Mode"));
		}
		UObject* NewMode = nullptr;
		if (!AddMovementModeAuthored(Comp, FName(*ModeName), ModeClass, Edits, bReplace, NewMode, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_add_mode -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("engine_refused"), Error);
		}
		NotifyMovementModesChanged(Comp);
		const TArray<FString> SettingsAfter = ObjectClassNames(ReadSharedSettings(Comp));
		TArray<FString> Created;
		for (const FString& SettingsName : SettingsAfter)
		{
			if (!SettingsBefore.Contains(SettingsName))
			{
				Created.Add(SettingsName);
			}
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["name"] = NeoLuaStr::ToStdString(ModeName);
		Result["class"] = NeoLuaStr::ToStdString(ModeClass->GetName());
		Result["mode_path"] = NeoLuaStr::ToStdString(NewMode->GetPathName());
		Result["shared_settings"] = StringArray(LuaView, SettingsAfter);
		Result["shared_settings_created"] = StringArray(LuaView, Created);
		Result["mode_count"] = Comp->MovementModes.Num();
		Result["world"] = Resolved.bPIE ? "pie" : "editor";
		Session.Log(FString::Printf(TEXT("[OK] mover_add_mode(%s, '%s', %s) -> %d modes, %d shared settings created"), *Comp->GetName(), *ModeName, *ModeClass->GetName(), Comp->MovementModes.Num(), Created.Num()));
		return Result;
	});

	Lua.set_function("mover_configure_mode", [&Session](sol::object Target, sol::optional<std::string> NameOpt, sol::table Props, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_configure_mode -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		UMoverComponent* Comp = Resolved.Component;
		const FString ModeName = NeoLuaStr::ToFStringOpt(NameOpt);
		FString SettingsName;
		sol::table Stripped = LuaView.create_table();
		for (const auto& Pair : Props)
		{
			if (Pair.first.is<std::string>() && Pair.first.as<std::string>() == "settings")
			{
				if (!Pair.second.is<std::string>())
				{
					return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("props.settings must be a shared settings class name (e.g. 'CommonLegacyMovementSettings')."));
				}
				SettingsName = NeoLuaStr::ToFString(Pair.second.as<std::string>());
				continue;
			}
			Stripped[Pair.first] = Pair.second;
		}
		UObject* EditTarget = nullptr;
		if (!SettingsName.IsEmpty())
		{
			EditTarget = FindSharedSettingsByName(Comp, SettingsName);
			if (!EditTarget)
			{
				return MakeFailure(LuaView, TEXT("not_found"), FString::Printf(TEXT("No shared settings object of class '%s' on %s (shared settings are created when a mode that needs them is added)."), *SettingsName, *Comp->GetName()));
			}
		}
		else
		{
			if (ModeName.IsEmpty())
			{
				return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("Pass a mode name, or props.settings='<SharedSettingsClass>' to edit a shared settings object."));
			}
			EditTarget = FindModeByName(Comp, FName(*ModeName));
			if (!EditTarget)
			{
				return MakeFailure(LuaView, TEXT("not_found"), FString::Printf(TEXT("No movement mode named '%s' on %s."), *ModeName, *Comp->GetName()));
			}
		}
		if (CountTable(Stripped) == 0)
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), TEXT("No properties to apply."));
		}
		TArray<FStagedObjectEdit> Edits;
		if (!StageObjectProperties(EditTarget->GetClass(), Stripped, Edits, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_configure_mode -> %s"), *Error));
			return MakeFailure(LuaView, TEXT("invalid_request"), Error);
		}
		TUniquePtr<FScopedTransaction> Transaction;
		if (!Resolved.bPIE)
		{
			Transaction = MakeUnique<FScopedTransaction>(NSLOCTEXT("NeoStackMover", "ConfigureMovementMode", "Mover: Configure Movement Mode"));
			EditTarget->Modify();
		}
		ApplyObjectEdits(EditTarget, Edits, !Resolved.bPIE);
		TArray<FString> Applied;
		for (const FStagedObjectEdit& Edit : Edits)
		{
			Applied.Add(Edit.Property->GetName());
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["target_path"] = NeoLuaStr::ToStdString(EditTarget->GetPathName());
		Result["target_class"] = NeoLuaStr::ToStdString(EditTarget->GetClass()->GetName());
		Result["applied"] = StringArray(LuaView, Applied);
		Session.Log(FString::Printf(TEXT("[OK] mover_configure_mode(%s) -> %d properties"), *EditTarget->GetPathName(), Applied.Num()));
		return Result;
	});

	Lua.set_function("mover_remove_mode", [&Session](sol::object Target, const std::string& Name, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_remove_mode -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		UMoverComponent* Comp = Resolved.Component;
		const FName ModeName(*NeoLuaStr::ToFString(Name));
		if (!Comp->MovementModes.Contains(ModeName))
		{
			return MakeFailure(LuaView, TEXT("not_found"), FString::Printf(TEXT("No movement mode named '%s' on %s."), *ModeName.ToString(), *Comp->GetName()));
		}
		sol::table Result = LuaView.create_table();
		if (IsMoverPlaying(Comp))
		{
			if (Comp->GetMovementModeName() == ModeName)
			{
				Result["warning"] = "Removed the currently active movement mode; queue another mode first to avoid simulation issues.";
			}
			Comp->RemoveMovementMode(ModeName);
		}
		else
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NeoStackMover", "RemoveMovementMode", "Mover: Remove Movement Mode"));
			Comp->Modify();
			Comp->MovementModes.Remove(ModeName);
			NotifyMovementModesChanged(Comp);
		}
		if (Comp->StartingMovementMode == ModeName)
		{
			Result["warning"] = "StartingMovementMode still names the removed mode; call mover_set_starting_mode.";
		}
		Result["ok"] = true;
		Result["removed"] = true;
		Result["name"] = NeoLuaStr::ToStdString(ModeName.ToString());
		Result["mode_count"] = Comp->MovementModes.Num();
		Session.Log(FString::Printf(TEXT("[OK] mover_remove_mode(%s, '%s') -> %d modes"), *Comp->GetName(), *ModeName.ToString(), Comp->MovementModes.Num()));
		return Result;
	});

	Lua.set_function("mover_set_starting_mode", [&Session](sol::object Target, const std::string& Name, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mover_set_starting_mode -> %s: %s"), *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		UMoverComponent* Comp = Resolved.Component;
		const FName ModeName(*NeoLuaStr::ToFString(Name));
		if (!Comp->MovementModes.Contains(ModeName))
		{
			return MakeFailure(LuaView, TEXT("not_found"), FString::Printf(TEXT("No movement mode named '%s' on %s; add it first with mover_add_mode."), *ModeName.ToString(), *Comp->GetName()));
		}
		const FName Previous = Comp->StartingMovementMode;
		TUniquePtr<FScopedTransaction> Transaction;
		if (!Resolved.bPIE)
		{
			Transaction = MakeUnique<FScopedTransaction>(NSLOCTEXT("NeoStackMover", "SetStartingMode", "Mover: Set Starting Movement Mode"));
			Comp->Modify();
		}
		FProperty* StartingProperty = FindFProperty<FProperty>(UMoverComponent::StaticClass(), GET_MEMBER_NAME_CHECKED(UMoverComponent, StartingMovementMode));
		if (!Resolved.bPIE)
		{
			Comp->PreEditChange(StartingProperty);
		}
		Comp->StartingMovementMode = ModeName;
		if (!Resolved.bPIE)
		{
			FPropertyChangedEvent Event(StartingProperty, EPropertyChangeType::ValueSet);
			UObject* AsObject = Comp;
			AsObject->PostEditChangeProperty(Event);
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["name"] = NeoLuaStr::ToStdString(ModeName.ToString());
		Result["previous"] = NeoLuaStr::ToStdString(Previous.ToString());
		Session.Log(FString::Printf(TEXT("[OK] mover_set_starting_mode(%s) -> '%s' (was '%s')"), *Comp->GetName(), *ModeName.ToString(), *Previous.ToString()));
		return Result;
	});

	auto RegisterMoveImpl = [&Session](sol::object Target, const std::string& LogicClassName, bool bUnregister, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = bUnregister ? TEXT("mover_unregister_move") : TEXT("mover_register_move");
#if UE_VERSION_OLDER_THAN(5, 7, 0)
		(void)Target;
		(void)LogicClassName;
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> unsupported_engine"), Verb));
		return MakeFailure(LuaView, TEXT("unsupported_engine"), TEXT("Layered move registration (ULayeredMoveLogic, K2_RegisterMove) requires UE 5.7 or newer."));
#else
		FMoverTarget Resolved;
		FString Status, Error;
		if (!ResolveMoverTarget(Target, Resolved, Status, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s: %s"), Verb, *Status, *Error));
			return MakeFailure(LuaView, Status, Error);
		}
		UMoverComponent* Comp = Resolved.Component;
		UClass* LogicBase = ResolveLayeredMoveLogicClass();
		if (!LogicBase)
		{
			return MakeFailure(LuaView, TEXT("unsupported_engine"), TEXT("ULayeredMoveLogic is not available in this engine build."));
		}
		UClass* LogicClass = FindMoverClass(NeoLuaStr::ToFString(LogicClassName), LogicBase);
		if (!LogicClass)
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("Unknown layered move logic class '%s'. Use mover_catalog('move_logic')."), UTF8_TO_TCHAR(LogicClassName.c_str())));
		}
		if (LogicClass->HasAnyClassFlags(CLASS_Abstract))
		{
			return MakeFailure(LuaView, TEXT("invalid_request"), FString::Printf(TEXT("Layered move logic class %s is abstract."), *LogicClass->GetName()));
		}
		if (!InvokeClassParamFunction(Comp, bUnregister ? TEXT("K2_UnregisterMove") : TEXT("K2_RegisterMove"), LogicClass, nullptr, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
			return MakeFailure(LuaView, TEXT("unsupported_engine"), Error);
		}
		bool bRegisteredSupported = false;
		const TArray<UObject*> Registered = ReadRegisteredMoves(Comp, bRegisteredSupported);
		TArray<FString> PendingAdd, PendingRemove;
		for (UClass* Pending : ReadPendingMoveRegistrations(Comp, false))
		{
			PendingAdd.Add(Pending->GetName());
		}
		for (UClass* Pending : ReadPendingMoveRegistrations(Comp, true))
		{
			PendingRemove.Add(Pending->GetName());
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["pending"] = true;
		Result["logic_class"] = NeoLuaStr::ToStdString(LogicClass->GetName());
		Result["registered"] = StringArray(LuaView, ObjectClassNames(Registered));
		Result["pending_registration"] = StringArray(LuaView, PendingAdd);
		Result["pending_unregistration"] = StringArray(LuaView, PendingRemove);
		Result["is_playing"] = IsMoverPlaying(Comp);
		Result["note"] = "Registration is flushed on the next simulation tick (UMoverComponent::FlushPendingMoveRegistrations); wait a frame in PIE before queueing an activation.";
		Session.Log(FString::Printf(TEXT("[OK] %s(%s, %s) -> pending (%d registered)"), Verb, *Comp->GetName(), *LogicClass->GetName(), Registered.Num()));
		return Result;
#endif
	};
	Lua.set_function("mover_register_move", [RegisterMoveImpl](sol::object Target, const std::string& LogicClassName, sol::this_state S) -> sol::table
	{
		return RegisterMoveImpl(Target, LogicClassName, false, S);
	});
	Lua.set_function("mover_unregister_move", [RegisterMoveImpl](sol::object Target, const std::string& LogicClassName, sol::this_state S) -> sol::table
	{
		return RegisterMoveImpl(Target, LogicClassName, true, S);
	});
}

void NSAIMoverExtension::BindMoverLua(sol::state& Lua, FLuaSessionData& Session)
{
	BindMoverCoreLua(Lua, Session);
	BindMoverQueueLua(Lua, Session);
	BindMoverVerifyLua(Lua, Session);

	// Handle object over the globals: Mover has no asset type, so the handle is
	// a thin Lua table keyed by the resolved component path.
	Lua.script(R"LUA(
function mover_find(target)
    local resolved = _mover_resolve(target)
    if type(resolved) ~= "table" or not resolved.ok then
        return resolved
    end
    local handle = {
        ok = true,
        target = resolved.component_path,
        component_path = resolved.component_path,
        component_name = resolved.component_name,
        class = resolved.class,
        actor = resolved.actor,
        actor_path = resolved.actor_path,
        label = resolved.label,
        world = resolved.world,
        pie_instance = resolved.pie_instance,
        is_playing = resolved.is_playing,
    }
    function handle:info() return mover_info(self.target) end
    function handle:state() return mover_state(self.target) end
    function handle:help()
        if type(help) == "function" then return help("Mover") end
        return { ok = false, error = "help() is not available in this Lua state" }
    end
    function handle:list(kind, opts)
        kind = tostring(kind or "")
        if kind == "modes" or kind == "transitions" or kind == "shared_settings" or kind == "registered_moves" then
            local info = mover_info(self.target)
            if not info.ok then return info end
            return { ok = true, kind = kind, items = info[kind] or {} }
        elseif kind == "active_moves" or kind == "queued_moves" or kind == "tags" then
            local state = mover_state(self.target)
            if not state.ok then return state end
            return { ok = true, kind = kind, items = state[kind] or {} }
        elseif kind == "modifiers" then
            local state = mover_state(self.target)
            if not state.ok then return state end
            return { ok = true, kind = kind, items = state.modifiers or { active = {}, queued = {} } }
        end
        return { ok = false, status = "invalid_request", error = "Unknown list kind '" .. kind .. "'. Kinds: modes, transitions, shared_settings, registered_moves, active_moves, queued_moves, modifiers, tags." }
    end
    function handle:add(kind, opts)
        opts = opts or {}
        kind = tostring(kind or "")
        if kind == "mode" then
            return mover_add_mode(self.target, opts.name, opts.class, opts.props)
        elseif kind == "move" then
            return mover_queue_move(self.target, opts)
        elseif kind == "modifier" then
            return mover_queue_modifier(self.target, opts)
        elseif kind == "effect" then
            return mover_queue_effect(self.target, opts)
        elseif kind == "tag" then
            return mover_tags(self.target, { add = { opts.tag or opts.name } })
        end
        return { ok = false, status = "invalid_request", error = "Unknown add kind '" .. kind .. "'. Kinds: mode, move, modifier, effect, tag." }
    end
    function handle:configure(id, opts)
        return mover_configure_mode(self.target, id, opts or {})
    end
    function handle:remove(id)
        return mover_remove_mode(self.target, id)
    end
    function handle:set_starting_mode(name) return mover_set_starting_mode(self.target, name) end
    function handle:queue_move(spec) return mover_queue_move(self.target, spec) end
    function handle:queue_modifier(spec) return mover_queue_modifier(self.target, spec) end
    function handle:queue_effect(spec) return mover_queue_effect(self.target, spec) end
    function handle:queue_mode(name, reenter) return mover_queue_mode(self.target, name, reenter) end
    function handle:cancel_modifier(h) return mover_cancel_modifier(self.target, h) end
    function handle:register_move(cls) return mover_register_move(self.target, cls) end
    function handle:unregister_move(cls) return mover_unregister_move(self.target, cls) end
    function handle:tags(opts) return mover_tags(self.target, opts or {}) end
    function handle:sample(opts) return mover_sample(self.target, opts or {}) end
    return handle
end
)LUA");
}

#endif // WITH_NSAI_MOVER_INTEGRATION

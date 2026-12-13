#pragma once

#ifndef WITH_NSAI_MOVER_INTEGRATION
#define WITH_NSAI_MOVER_INTEGRATION 0
#endif

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"

#if WITH_NSAI_MOVER_INTEGRATION
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

class AActor;
class UClass;
class UMoverComponent;
class UScriptStruct;
class UWorld;
class FProperty;
struct FMovementModifierHandle;

namespace NSAIMoverExtension
{
	// ── Registration surface (module + tests) ───────────────────────────────
	const TArray<FLuaFunctionDoc>& GetMoverLuaDocs();
	void BindMoverLua(sol::state& Lua, FLuaSessionData& Session);

	// Per-TU binders composed by BindMoverLua.
	void BindMoverCoreLua(sol::state& Lua, FLuaSessionData& Session);    // LuaBinding_Mover.cpp
	void BindMoverQueueLua(sol::state& Lua, FLuaSessionData& Session);   // LuaBinding_MoverQueue.cpp
	void BindMoverVerifyLua(sol::state& Lua, FLuaSessionData& Session);  // LuaBinding_MoverVerify.cpp

	// ── Target resolution ────────────────────────────────────────────────────
	// Target selector: a component/actor object path string, an actor label
	// string, or the playtest_read_state table shape
	// {actor=|label=|class=|tag=, component=, world='auto'|'editor'|'pie', pie_instance=}.
	struct FMoverTarget
	{
		UMoverComponent* Component = nullptr;
		AActor* Actor = nullptr;
		UWorld* World = nullptr;
		bool bPIE = false;
		int32 PIEInstance = INDEX_NONE;
	};

	// OutStatus: invalid_request | no_pie | no_editor_world | actor_not_found |
	// actor_ambiguous | component_not_found | component_ambiguous
	bool ResolveMoverTarget(const sol::object& Target, FMoverTarget& Out, FString& OutStatus, FString& OutError);

	// True when the component lives in a game world and has begun play, i.e. the
	// backend liaison/simulation exist and Queue* calls are safe.
	bool IsMoverPlaying(const UMoverComponent* Comp);
	// Refuses with status no_pie / no_backend before any Queue* reaches the engine
	// ensure at MoverComponent.cpp:1687 (5.8) or the null ModeFSM on 5.5-5.7.
	bool CanQueueOnMover(const UMoverComponent* Comp, FString& OutStatus, FString& OutError);

	// ── Reflection-driven struct staging ─────────────────────────────────────
	// Owns a reflection-allocated USTRUCT instance (InitializeStruct ran so the
	// C++ constructor and virtual table are valid). Reset() destroys and frees.
	struct FStagedStruct
	{
		UScriptStruct* Struct = nullptr;
		void* Memory = nullptr;

		FStagedStruct() = default;
		FStagedStruct(const FStagedStruct&) = delete;
		FStagedStruct& operator=(const FStagedStruct&) = delete;
		~FStagedStruct() { Reset(); }

		bool IsValid() const { return Struct != nullptr && Memory != nullptr; }
		void Reset();
	};

	// Generic validate-before-allocate staging. Spec must carry `struct = "<Name>"`
	// (leading F optional, or a /Script path) naming a non-abstract child of
	// BaseStruct; every other key must be a reflected field of that struct and
	// must apply cleanly (types, enum names, {x,y,z} vectors, finite numbers).
	// The whole call is refused on the first bad key/value and nothing is retained.
	// bAllowBaseStruct accepts BaseStruct itself (FLayeredMoveActivationParams is
	// usable as-is: LayeredMoveBase.h:31-32, 5.8); the move/modifier/effect bases
	// are abstract and stay refused.
	bool StageStructFromSpec(UScriptStruct* BaseStruct, const sol::table& Spec, const TSet<FString>& ReservedKeys, FStagedStruct& Out, FString& OutError, bool bAllowBaseStruct = false);
	bool StageLayeredMove(const sol::table& Spec, FStagedStruct& Out, FString& OutError);
	bool StageModifier(const sol::table& Spec, FStagedStruct& Out, FString& OutError);
	bool StageInstantEffect(const sol::table& Spec, FStagedStruct& Out, FString& OutError);
	// UE 5.7+ only (FLayeredMoveActivationParams lives in LayeredMoveBase.h); on
	// older engines returns false with OutError = "unsupported_engine".
	bool StageActivationParams(const sol::table& Spec, FStagedStruct& Out, FString& OutError);

	// Object property staging on a transient probe of Class, then apply on the
	// real object. Values are held as Lua references for the duration of a call.
	struct FStagedObjectEdit
	{
		FProperty* Property = nullptr;
		sol::object Value;
	};
	bool StageObjectProperties(UClass* Class, const sol::object& Props, TArray<FStagedObjectEdit>& OutEdits, FString& OutError);
	void ApplyObjectEdits(UObject* Target, const TArray<FStagedObjectEdit>& Edits, bool bEditorNotify);

	// ── Reflection lookups ───────────────────────────────────────────────────
	UScriptStruct* FindMoverStruct(const FString& Name, const UScriptStruct* Base);
	UClass* FindMoverClass(const FString& Name, const UClass* Base);
	// /Script/Mover.LayeredMoveLogic (5.7+); nullptr when the class does not exist.
	UClass* ResolveLayeredMoveLogicClass();
	// Private/transient arrays read through FProperty so the same code runs on 5.5-5.8.
	TArray<UObject*> ReadSharedSettings(const UMoverComponent* Comp);
	TArray<UObject*> ReadRegisteredMoves(const UMoverComponent* Comp, bool& bOutSupported);
	TArray<UClass*> ReadPendingMoveRegistrations(const UMoverComponent* Comp, bool bUnregistration);
	int32 ModifierHandleToInt(const FMovementModifierHandle& Handle);
	// ProcessEvent call of a BlueprintCallable UFUNCTION taking one class
	// parameter (K2_RegisterMove, K2_UnregisterMove, QueueLayeredMoveActivation
	// are not MOVER_API on the MinimalAPI 5.7/5.8 class). bOutReturn receives a
	// bool return value when the function has one.
	bool InvokeClassParamFunction(UObject* Receiver, const TCHAR* FunctionName, UClass* ClassArgument, bool* bOutReturn, FString& OutError);

	// ── Mode authoring shared with the fixture helper ────────────────────────
	// Editor path manipulates the transactable MovementModes map directly
	// (never UMoverComponent::RemoveMovementMode, which ConditionalBeginDestroy()s
	// the mode object at MoverComponent.cpp:2047-2058 and breaks Undo); PIE path
	// first creates any shared settings objects the mode class needs (the
	// simulation calls Mode->OnRegistered synchronously from
	// UMovementModeStateMachine::RegisterMovementMode, MovementModeStateMachine.cpp:41-54,
	// and e.g. UFlyingMode::OnRegistered ensures on a missing
	// UCommonLegacyMovementSettings, FlyingMode.cpp:176-177) and then uses
	// AddMovementModeFromObject so the simulation registers the mode.
	// Caller owns the FScopedTransaction; this function calls Modify().
	bool AddMovementModeAuthored(UMoverComponent* Comp, FName ModeName, UClass* ModeClass, const TArray<FStagedObjectEdit>& Edits, bool bReplace, UObject*& OutMode, FString& OutError);
	// PostEditChangeProperty(MovementModes) so RefreshSharedSettings runs
	// (MoverComponent.cpp:1172-1180) and shared settings objects are created;
	// called on both the editor and the PIE path (on PIE it only reconciles
	// the array, the mode's own settings already exist by then).
	void NotifyMovementModesChanged(UMoverComponent* Comp);

	// ── Result helpers ───────────────────────────────────────────────────────
	sol::table MakeVectorTable(sol::state_view Lua, const FVector& Value);
	sol::table MakeRotatorTable(sol::state_view Lua, const FRotator& Value);
	sol::table MakeFailure(sol::state_view Lua, const FString& Status, const FString& Error);
	sol::table MakeTargetInfo(sol::state_view Lua, const FMoverTarget& Target);
	// PIE-time (or editor-world) snapshot: mode, velocity, moves, modifiers, tags.
	sol::table BuildMoverStateTable(sol::state_view Lua, const FMoverTarget& Target);
}
#endif

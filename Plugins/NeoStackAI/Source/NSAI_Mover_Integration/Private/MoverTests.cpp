// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native automation tests for the Mover 2.0 integration. Self-seeding: the
// fixture actor is spawned into the editor world from engine classes only and
// destroyed on scope exit; nothing depends on another test having run.

#ifndef WITH_NSAI_MOVER_INTEGRATION
#define WITH_NSAI_MOVER_INTEGRATION 0
#endif
#if WITH_NSAI_MOVER_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "MoverExtensionBinding.h"

#include "Misc/EngineVersionComparison.h"
#include "MoverComponent.h"
#include "MovementMode.h"
#include "LayeredMove.h"
#include "MovementModifier.h"
#include "InstantMovementEffect.h"
#include "MoveLibrary/MovementUtilsTypes.h"
#include "DefaultMovementSet/LayeredMoves/BasicLayeredMoves.h"
#include "DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.h"
#include "DefaultMovementSet/MovementModifiers/StanceModifier.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "Backends/MoverStandaloneLiaison.h"

#include "Components/CapsuleComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	struct FMoverTestLua
	{
		sol::state Lua;
		FLuaSessionData Session;
		FAutomationTestBase& Test;
		int32 Stage = 0;

		explicit FMoverTestLua(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			NSAIMoverExtension::BindMoverLua(Lua, Session);
		}

		bool Run(const char* Code)
		{
			++Stage;
			sol::protected_function_result Result = Lua.safe_script(Code, sol::script_pass_on_error);
			if (!Result.valid())
			{
				sol::error Error = Result;
				Test.AddError(FString::Printf(TEXT("Mover stage %d: %s"), Stage, UTF8_TO_TCHAR(Error.what())));
				for (const FString& Trace : Session.Trace)
				{
					Test.AddError(Trace);
				}
				return false;
			}
			return true;
		}
	};

	// Editor-world fixture: transactional actor + capsule root + plain
	// UMoverComponent with the standalone backend and no modes.
	AActor* SpawnMoverFixture(UWorld* World, UMoverComponent*& OutMover)
	{
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags = RF_Transactional;
		Spawn.OverrideLevel = World->PersistentLevel;
		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(FVector(0.0, 0.0, 300.0)), Spawn);
		if (!Actor)
		{
			return nullptr;
		}
		Actor->SetActorLabel(TEXT("NSAI_MoverNativeFixture"));
		UCapsuleComponent* Capsule = NewObject<UCapsuleComponent>(Actor, TEXT("CollisionCapsule"), RF_Transactional);
		Capsule->InitCapsuleSize(34.f, 88.f);
		Actor->SetRootComponent(Capsule);
		Actor->AddInstanceComponent(Capsule);
		Capsule->RegisterComponent();
		UMoverComponent* Mover = NewObject<UMoverComponent>(Actor, UMoverComponent::StaticClass(), TEXT("MoverComponent"), RF_Transactional);
		Mover->BackendClass = UMoverStandaloneLiaisonComponent::StaticClass();
		Actor->AddInstanceComponent(Mover);
		Mover->RegisterComponent();
		OutMover = Mover;
		return Actor;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverCatalogAndStagingTest, "NeoStack.Mover.CatalogAndStaging", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMoverCatalogAndStagingTest::RunTest(const FString& Parameters)
{
	FMoverTestLua Harness(*this);
	sol::state& Lua = Harness.Lua;

	if (!Harness.Run(
		"local s = mover_support(); assert(s.ok and s.available, 'mover_support');"
		"assert(type(s.features) == 'table' and type(s.engine_version) == 'string');"
		"local all = mover_catalog(); assert(all.ok and #all.kinds == 7, 'kind list');"
		"local function names(kind) local r = mover_catalog(kind); assert(r.ok, kind); local n = {}; for _, i in ipairs(r.items) do n[i.name] = i end; return n end;"
		"local moves = names('moves');"
		"assert(moves.LayeredMove_LinearVelocity and moves.LayeredMove_JumpTo and moves.LayeredMove_Launch, 'default layered moves discovered');"
		"assert(moves.LayeredMoveBase == nil, 'base struct excluded');"
		"local fields = {}; for _, f in ipairs(moves.LayeredMove_LinearVelocity.fields) do fields[f.name] = f end;"
		"assert(fields.Velocity and fields.DurationMs and fields.MixMode and fields.Priority, 'linear velocity field schema');"
		"assert(fields.StartSimTimeMs.editable == false, 'transient field is read-only');"
		"assert(type(fields.Velocity.default) == 'table' and type(fields.Velocity.default.x) == 'number', 'struct default read at its own offset');"
		"assert(type(fields.DurationMs.default) == 'number' and type(fields.MixMode.default) == 'string', 'scalar/enum defaults');"
		"local mods = names('modifiers'); assert(mods.StanceModifier and mods.StanceModifier.note, 'stance modifier + note');"
		"local effects = names('effects'); assert(effects.JumpImpulseEffect and effects.TeleportEffect and effects.ApplyVelocityEffect, 'default effects');"
		"local modes = names('modes'); assert(modes.WalkingMode and modes.FallingMode and modes.FlyingMode, 'default modes');"
		"assert(modes.BaseMovementMode == nil, 'abstract base mode excluded');"
		"assert(type(modes.FlyingMode.shared_settings_classes) == 'table', 'mode shared settings listed');"
		"assert(mover_catalog('bogus').ok == false, 'unknown kind refused');"
		"local logic = mover_catalog('move_logic'); assert(logic.ok, 'move_logic kind');"
		"local params = mover_catalog('activation_params'); assert(params.ok, 'activation_params kind');"
		"assert(type(mover_find) == 'function', 'handle constructor bound');"
		"local missing = mover_find('DoesNotExist_' .. tostring(math.random(1e6)));"
		"assert(type(missing) == 'table' and missing.ok == false and type(missing.status) == 'string', 'missing target refused with status');"
		"assert(mover_find({}).status == 'invalid_request', 'empty selector refused');"))
	{
		return false;
	}

#if !UE_VERSION_OLDER_THAN(5, 7, 0)
	if (!Harness.Run("local logic = mover_catalog('move_logic'); assert(logic.supported == true, 'move_logic supported on 5.7+');"
		"local found = false; for _, i in ipairs(logic.items) do if i.name == 'LaunchMoveLogic' then found = true end end; assert(found, 'LaunchMoveLogic discovered')"))
	{
		return false;
	}
#else
	if (!Harness.Run("assert(mover_catalog('move_logic').supported == false, 'move_logic unsupported before 5.7')"))
	{
		return false;
	}
#endif

	// Staging through the internal API the queue verbs use.
	{
		sol::table Spec = Lua.script("return {struct='LayeredMove_LinearVelocity', Velocity={x=300,y=0,z=0}, DurationMs=500, MixMode='OverrideVelocity', Priority=3}");
		NSAIMoverExtension::FStagedStruct Staged;
		FString Error;
		if (!TestTrue(TEXT("linear velocity spec stages"), NSAIMoverExtension::StageLayeredMove(Spec, Staged, Error)))
		{
			AddError(Error);
			return false;
		}
		TestTrue(TEXT("staged struct type"), Staged.Struct == FLayeredMove_LinearVelocity::StaticStruct());
		const FLayeredMove_LinearVelocity* Move = static_cast<const FLayeredMove_LinearVelocity*>(Staged.Memory);
		TestEqual(TEXT("Velocity.X staged"), Move->Velocity.X, 300.0);
		TestEqual(TEXT("Velocity.Z staged"), Move->Velocity.Z, 0.0);
		TestEqual(TEXT("DurationMs staged"), Move->DurationMs, 500.f);
		TestTrue(TEXT("MixMode staged by enum name"), Move->MixMode == EMoveMixMode::OverrideVelocity);
		TestEqual(TEXT("Priority staged"), static_cast<int32>(Move->Priority), 3);
		TestTrue(TEXT("virtual table valid after InitializeStruct"), Move->GetScriptStruct() == FLayeredMove_LinearVelocity::StaticStruct());
		// Base-struct members must keep their constructor defaults: a write at
		// the wrong offset would have clobbered them.
		// StartSimTimeMs is float on 5.5 and double on 5.8 (LayeredMove.h:93 / :98),
		// constructed to LayeredMove_InvalidTime (negative, LayeredMove.cpp:39).
		TestTrue(TEXT("StartSimTimeMs untouched by staging"), static_cast<double>(Move->StartSimTimeMs) < 0.0);
		TestFalse(TEXT("ToSimpleString works on staged move"), Move->ToSimpleString().IsEmpty());
		TSharedPtr<FLayeredMoveBase> Clone(Move->Clone());
		TestTrue(TEXT("Clone keeps type"), Clone.IsValid() && Clone->GetScriptStruct() == FLayeredMove_LinearVelocity::StaticStruct());
		TestEqual(TEXT("Clone keeps velocity"), static_cast<const FLayeredMove_LinearVelocity*>(Clone.Get())->Velocity.X, 300.0);
	}

	const char* RefusalSpecs[] = {
		"return {struct='NotARealMove'}",
		"return {struct='Vector', X=1}",
		"return {struct='LayeredMoveBase', DurationMs=1}",
		"return {struct='LayeredMove_LinearVelocity', Velocity='fast'}",
		"return {struct='LayeredMove_LinearVelocity', NotAField=1}",
		"return {struct='LayeredMove_LinearVelocity', DurationMs=0/0}",
		"return {struct='LayeredMove_LinearVelocity', Velocity={x=math.huge}}",
		"return {struct='LayeredMove_LinearVelocity', StartSimTimeMs=5}",
		"return {Velocity={x=1}}",
	};
	for (const char* SpecCode : RefusalSpecs)
	{
		sol::table Spec = Lua.script(SpecCode);
		NSAIMoverExtension::FStagedStruct Staged;
		FString Error;
		const bool bStaged = NSAIMoverExtension::StageLayeredMove(Spec, Staged, Error);
		TestFalse(FString::Printf(TEXT("refused: %s"), UTF8_TO_TCHAR(SpecCode)), bStaged);
		TestFalse(FString::Printf(TEXT("no allocation retained: %s"), UTF8_TO_TCHAR(SpecCode)), Staged.IsValid());
		TestFalse(FString::Printf(TEXT("refusal carries an error: %s"), UTF8_TO_TCHAR(SpecCode)), Error.IsEmpty());
	}

	{
		sol::table Spec = Lua.script("return {struct='StanceModifier', stance='Crouch', DurationMs=-1}");
		NSAIMoverExtension::FStagedStruct Staged;
		FString Error;
		if (TestTrue(TEXT("stance modifier stages"), NSAIMoverExtension::StageModifier(Spec, Staged, Error)))
		{
			const FStanceModifier* Stance = static_cast<const FStanceModifier*>(Staged.Memory);
			TestTrue(TEXT("ActiveStance set through the typed special case"), Stance->ActiveStance == EStanceMode::Crouch);
			TestEqual(TEXT("modifier DurationMs staged"), Stance->DurationMs, -1.f);
		}
		else
		{
			AddError(Error);
		}
		NSAIMoverExtension::FStagedStruct Missing;
		TestFalse(TEXT("stance modifier without stance refused"), NSAIMoverExtension::StageModifier(Lua.script("return {struct='StanceModifier'}"), Missing, Error));
		TestFalse(TEXT("unknown stance refused"), NSAIMoverExtension::StageModifier(Lua.script("return {struct='StanceModifier', stance='Sit'}"), Missing, Error));
		TestFalse(TEXT("layered move is not a modifier"), NSAIMoverExtension::StageModifier(Lua.script("return {struct='LayeredMove_LinearVelocity'}"), Missing, Error));
		TestFalse(TEXT("refused modifier retains nothing"), Missing.IsValid());
	}

	{
		sol::table Spec = Lua.script("return {struct='JumpImpulseEffect', UpwardsSpeed=600}");
		NSAIMoverExtension::FStagedStruct Staged;
		FString Error;
		if (TestTrue(TEXT("jump impulse effect stages"), NSAIMoverExtension::StageInstantEffect(Spec, Staged, Error)))
		{
			TestEqual(TEXT("UpwardsSpeed staged"), static_cast<const FJumpImpulseEffect*>(Staged.Memory)->UpwardsSpeed, 600.f);
		}
		else
		{
			AddError(Error);
		}
		NSAIMoverExtension::FStagedStruct Bad;
		TestFalse(TEXT("modifier is not an effect"), NSAIMoverExtension::StageInstantEffect(Lua.script("return {struct='StanceModifier'}"), Bad, Error));
	}

	// Object-property staging (mover_add_mode props / mover_configure_mode) on a
	// detached settings object: each edit lands on its own field and leaves the
	// others at their class defaults.
	{
		TArray<NSAIMoverExtension::FStagedObjectEdit> Edits;
		FString Error;
		// MaxSpeed / Acceleration / Deceleration / MaxStepHeight exist on 5.5-5.8
		// (CommonLegacyMovementSettings.h 5.5:42-89, 5.8:59-114).
		const sol::table Props = Lua.script("return {MaxSpeed=1234, Acceleration=2222}");
		if (TestTrue(TEXT("settings props stage"), NSAIMoverExtension::StageObjectProperties(UCommonLegacyMovementSettings::StaticClass(), Props, Edits, Error)))
		{
			TestEqual(TEXT("two edits staged"), Edits.Num(), 2);
			UCommonLegacyMovementSettings* Settings = NewObject<UCommonLegacyMovementSettings>(GetTransientPackage(), NAME_None, RF_Transient);
			const float DefaultMaxStepHeight = Settings->MaxStepHeight;
			const float DefaultDeceleration = Settings->Deceleration;
			NSAIMoverExtension::ApplyObjectEdits(Settings, Edits, false);
			TestEqual(TEXT("MaxSpeed applied"), Settings->MaxSpeed, 1234.f);
			TestEqual(TEXT("Acceleration applied"), Settings->Acceleration, 2222.f);
			TestEqual(TEXT("MaxStepHeight untouched"), Settings->MaxStepHeight, DefaultMaxStepHeight);
			TestEqual(TEXT("Deceleration untouched"), Settings->Deceleration, DefaultDeceleration);
			TestTrue(TEXT("settings object still valid after edits"), IsValid(Settings) && Settings->GetClass() == UCommonLegacyMovementSettings::StaticClass());
		}
		else
		{
			AddError(Error);
		}
		TArray<NSAIMoverExtension::FStagedObjectEdit> Refused;
		TestFalse(TEXT("unknown settings property refused"), NSAIMoverExtension::StageObjectProperties(UCommonLegacyMovementSettings::StaticClass(), Lua.script("return {NotAProperty=1}"), Refused, Error));
		TestFalse(TEXT("NaN settings value refused"), NSAIMoverExtension::StageObjectProperties(UCommonLegacyMovementSettings::StaticClass(), Lua.script("return {MaxSpeed=0/0}"), Refused, Error));
		TestFalse(TEXT("table for float refused"), NSAIMoverExtension::StageObjectProperties(UCommonLegacyMovementSettings::StaticClass(), Lua.script("return {MaxSpeed={x=1}}"), Refused, Error));
		TestEqual(TEXT("refusals retain no edits"), Refused.Num(), 0);
	}

	{
		NSAIMoverExtension::FStagedStruct Params;
		FString Error;
		const bool bStaged = NSAIMoverExtension::StageActivationParams(Lua.script("return {struct='LayeredMoveActivationParams', DurationMs=250}"), Params, Error);
#if UE_VERSION_OLDER_THAN(5, 7, 0)
		TestFalse(TEXT("activation params unsupported before 5.7"), bStaged);
		TestEqual(TEXT("activation params error code"), Error, FString(TEXT("unsupported_engine")));
#else
		TestTrue(TEXT("activation params stage on 5.7+"), bStaged);
		if (!bStaged)
		{
			AddError(Error);
		}
#endif
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverModeAuthoringUndoRedoTest, "NeoStack.Mover.ModeAuthoringUndoRedo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMoverModeAuthoringUndoRedoTest::RunTest(const FString& Parameters)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("NeoStackRunTerrainFixtureTests")))
	{
		AddWarning(TEXT("Not exercised: requires isolated fixture flag"));
		return true;
	}
	UWorld* World = GEditor && !GEditor->PlayWorld ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		AddWarning(TEXT("Not exercised: no editor world (PIE active?)"));
		return true;
	}
	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bLevelDirty = LevelPackage->IsDirty();
	UMoverComponent* Mover = nullptr;
	AActor* Actor = SpawnMoverFixture(World, Mover);
	if (!TestNotNull(TEXT("mover fixture actor"), Actor) || !TestNotNull(TEXT("mover fixture component"), Mover))
	{
		return false;
	}
	TWeakObjectPtr<AActor> WeakActor(Actor);
	ON_SCOPE_EXIT
	{
		if (AActor* Live = WeakActor.Get())
		{
			World->EditorDestroyActor(Live, true);
		}
		LevelPackage->SetDirtyFlag(bLevelDirty);
	};

	FMoverTestLua Harness(*this);
	Harness.Lua["comp"] = TCHAR_TO_UTF8(*Mover->GetPathName());
	Harness.Lua["actor_label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
	TestEqual(TEXT("fixture starts with no modes"), Mover->MovementModes.Num(), 0);

	// Target resolution by component path, actor label and selector table.
	if (!Harness.Run(
		"local a = mover_info(comp); assert(a.ok, a.error); assert(a.world == 'editor' and a.is_playing == false, 'editor world target');"
		"local b = mover_info(actor_label); assert(b.ok and b.component.path == a.component.path, 'label resolves to the same component');"
		"local c = mover_info({label=actor_label, world='editor'}); assert(c.ok and c.component.path == a.component.path, 'selector table resolves');"
		"local d = mover_info({label=actor_label, world='pie'}); assert(d.ok == false and d.status == 'no_pie', 'pie world refused outside PIE');"
		"local h = mover_find(comp); assert(h.ok and h.target == a.component.path, 'handle wraps the component path');"
		"assert(h:list('modes').ok and #h:list('modes').items == 0, 'handle list modes');"
		"assert(h:list('bogus').ok == false, 'handle list refuses unknown kind')"))
	{
		return false;
	}

	if (!Harness.Run(
		"local r = mover_add_mode(comp, 'Flying', 'FlyingMode'); assert(r.ok, r.error); assert(r.mode_count == 1);"
		"r = mover_add_mode(comp, 'Falling', 'FallingMode'); assert(r.ok, r.error); assert(r.mode_count == 2);"
		"local info = mover_info(comp); assert(info.mode_count == 2, 'two modes');"
		"local found = {}; for _, m in ipairs(info.modes) do found[m.name] = m end;"
		"assert(found.Flying and found.Flying.class == 'FlyingMode', 'Flying mode listed');"
		"assert(found.Falling and found.Falling.class == 'FallingMode', 'Falling mode listed');"
		"assert(#info.shared_settings > 0, 'shared settings created by PostEditChangeProperty');"
		"local s = mover_set_starting_mode(comp, 'Flying'); assert(s.ok, s.error); assert(s.previous == 'None', 'previous starting mode');"
		"assert(mover_info(comp).starting_mode == 'Flying', 'starting mode readback')"))
	{
		return false;
	}
	TestEqual(TEXT("MovementModes has two entries"), Mover->MovementModes.Num(), 2);
	TestNotNull(TEXT("RefreshSharedSettings created CommonLegacyMovementSettings"), Mover->FindSharedSettings_Mutable(UCommonLegacyMovementSettings::StaticClass()));
	TestEqual(TEXT("StartingMovementMode set"), Mover->StartingMovementMode, FName(TEXT("Flying")));
	UBaseMovementMode* FlyingMode = Mover->MovementModes.FindRef(FName(TEXT("Flying")));
	TestNotNull(TEXT("Flying mode object"), FlyingMode);
	if (FlyingMode)
	{
		TestTrue(TEXT("mode object is transactional"), FlyingMode->HasAnyFlags(RF_Transactional));
		TestTrue(TEXT("mode object is outered to the component"), FlyingMode->GetOuter() == Mover);
	}

	// Refusals must not touch the map or the dirty flag.
	LevelPackage->SetDirtyFlag(false);
	if (!Harness.Run(
		"assert(mover_add_mode(comp, 'Bad', 'BaseMovementMode').ok == false, 'abstract class refused');"
		"assert(mover_add_mode(comp, 'Bad', 'NotAModeClass').ok == false, 'unknown class refused');"
		"assert(mover_add_mode(comp, 'Bad', 'FlyingMode', {NotAProperty=1}).ok == false, 'unknown property refused');"
		"assert(mover_add_mode(comp, 'Bad', 'FlyingMode', {bSupportsAsync={x=1}}).ok == false, 'type mismatch (table for bool) refused');"
		"local dup = mover_add_mode(comp, 'Flying', 'FlyingMode'); assert(dup.ok == false and dup.status == 'exists', 'duplicate name refused without replace');"
		"assert(mover_add_mode(comp, '', 'FlyingMode').ok == false, 'empty name refused');"
		"assert(mover_set_starting_mode(comp, 'Nope').ok == false, 'unknown starting mode refused');"
		"assert(mover_remove_mode(comp, 'Nope').ok == false, 'unknown remove refused');"
		"assert(mover_configure_mode(comp, 'Flying', {NotAProperty=1}).ok == false, 'unknown mode property refused');"
		"assert(mover_configure_mode(comp, 'Missing', {}).ok == false, 'missing mode refused');"
		"assert(mover_configure_mode(comp, '', {settings='NoSuchSettings', MaxSpeed=1}).ok == false, 'missing settings refused');"
		"assert(mover_configure_mode(comp, '', {settings='CommonLegacyMovementSettings', MaxSpeed=0/0}).ok == false, 'non-finite refused');"
		"assert(mover_configure_mode(comp, '', {settings='CommonLegacyMovementSettings', NotAProperty=5}).ok == false, 'unknown settings property refused')"))
	{
		return false;
	}
	TestEqual(TEXT("refusals leave the mode map"), Mover->MovementModes.Num(), 2);
	TestFalse(TEXT("refusals leave the level clean"), LevelPackage->IsDirty());

	// Shared settings configure + undo.
	UCommonLegacyMovementSettings* Settings = Cast<UCommonLegacyMovementSettings>(Mover->FindSharedSettings_Mutable(UCommonLegacyMovementSettings::StaticClass()));
	if (Settings)
	{
		const float PriorMaxSpeed = Settings->MaxSpeed;
		if (!Harness.Run("local r = mover_configure_mode(comp, '', {settings='CommonLegacyMovementSettings', MaxSpeed=1234}); assert(r.ok, r.error); assert(r.applied[1] == 'MaxSpeed')"))
		{
			return false;
		}
		TestEqual(TEXT("MaxSpeed committed"), Settings->MaxSpeed, 1234.f);
		if (TestTrue(TEXT("Undo settings configure"), GEditor->UndoTransaction()))
		{
			TestEqual(TEXT("Undo restores MaxSpeed"), Settings->MaxSpeed, PriorMaxSpeed);
		}
		if (TestTrue(TEXT("Redo settings configure"), GEditor->RedoTransaction()))
		{
			TestEqual(TEXT("Redo restores MaxSpeed"), Settings->MaxSpeed, 1234.f);
		}
		// Leave the configure undone so the next Undo pops the starting-mode transaction.
		if (TestTrue(TEXT("Undo settings configure again"), GEditor->UndoTransaction()))
		{
			TestEqual(TEXT("second Undo restores MaxSpeed"), Settings->MaxSpeed, PriorMaxSpeed);
		}
	}
	else
	{
		AddWarning(TEXT("Not exercised: CommonLegacyMovementSettings was not created for FlyingMode on this engine"));
	}

	// Undo the starting mode and both adds, then redo.
	if (TestTrue(TEXT("Undo starting mode"), GEditor->UndoTransaction()))
	{
		TestEqual(TEXT("Undo restores StartingMovementMode"), Mover->StartingMovementMode, FName(NAME_None));
	}
	if (TestTrue(TEXT("Undo Falling add"), GEditor->UndoTransaction()))
	{
		TestEqual(TEXT("Undo removes Falling"), Mover->MovementModes.Num(), 1);
	}
	if (TestTrue(TEXT("Undo Flying add"), GEditor->UndoTransaction()))
	{
		TestEqual(TEXT("Undo removes Flying"), Mover->MovementModes.Num(), 0);
	}
	if (TestTrue(TEXT("Redo Flying add"), GEditor->RedoTransaction()) && TestTrue(TEXT("Redo Falling add"), GEditor->RedoTransaction()))
	{
		TestEqual(TEXT("Redo restores both modes"), Mover->MovementModes.Num(), 2);
		UBaseMovementMode* Restored = Mover->MovementModes.FindRef(FName(TEXT("Flying")));
		TestTrue(TEXT("Redo restores a live Flying mode object"), IsValid(Restored) && Restored->IsA<UBaseMovementMode>());
	}
	if (TestTrue(TEXT("Redo starting mode"), GEditor->RedoTransaction()))
	{
		TestEqual(TEXT("Redo restores StartingMovementMode"), Mover->StartingMovementMode, FName(TEXT("Flying")));
	}

	// Remove keeps the object alive for Undo (no ConditionalBeginDestroy).
	UBaseMovementMode* FallingMode = Mover->MovementModes.FindRef(FName(TEXT("Falling")));
	if (!Harness.Run("local r = mover_remove_mode(comp, 'Falling'); assert(r.ok and r.removed, r.error); assert(r.mode_count == 1)"))
	{
		return false;
	}
	TestEqual(TEXT("remove drops the entry"), Mover->MovementModes.Num(), 1);
	TestTrue(TEXT("removed mode object is not destroyed"), IsValid(FallingMode));
	if (TestTrue(TEXT("Undo remove"), GEditor->UndoTransaction()))
	{
		TestEqual(TEXT("Undo restores the entry"), Mover->MovementModes.Num(), 2);
		UBaseMovementMode* Restored = Mover->MovementModes.FindRef(FName(TEXT("Falling")));
		TestTrue(TEXT("Undo restores a valid Falling object"), IsValid(Restored));
	}
	if (!Harness.Run("local r = mover_add_mode(comp, 'Flying', 'FlyingMode', {replace=true}); assert(r.ok, r.error); assert(r.mode_count == 2, 'replace keeps the count')"))
	{
		return false;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoverQueueRefusalsOutsidePlayTest, "NeoStack.Mover.QueueRefusalsOutsidePlay", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMoverQueueRefusalsOutsidePlayTest::RunTest(const FString& Parameters)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("NeoStackRunTerrainFixtureTests")))
	{
		AddWarning(TEXT("Not exercised: requires isolated fixture flag"));
		return true;
	}
	UWorld* World = GEditor && !GEditor->PlayWorld ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		AddWarning(TEXT("Not exercised: no editor world (PIE active?)"));
		return true;
	}
	UPackage* LevelPackage = World->PersistentLevel->GetPackage();
	const bool bLevelDirty = LevelPackage->IsDirty();
	UMoverComponent* Mover = nullptr;
	AActor* Actor = SpawnMoverFixture(World, Mover);
	if (!TestNotNull(TEXT("mover fixture actor"), Actor) || !TestNotNull(TEXT("mover fixture component"), Mover))
	{
		return false;
	}
	TWeakObjectPtr<AActor> WeakActor(Actor);
	ON_SCOPE_EXIT
	{
		if (AActor* Live = WeakActor.Get())
		{
			World->EditorDestroyActor(Live, true);
		}
		LevelPackage->SetDirtyFlag(bLevelDirty);
	};

	FMoverTestLua Harness(*this);
	Harness.Lua["comp"] = TCHAR_TO_UTF8(*Mover->GetPathName());
	if (!Harness.Run("assert(mover_add_mode(comp, 'Flying', 'FlyingMode').ok); assert(mover_set_starting_mode(comp, 'Flying').ok)"))
	{
		return false;
	}
	LevelPackage->SetDirtyFlag(false);

	// Every queue verb refuses before reaching the engine (guards the ensure at
	// MoverComponent.cpp:1687 and the null ModeFSM on older engines).
	if (!Harness.Run(
		"local spec = {struct='LayeredMove_LinearVelocity', Velocity={x=300,y=0,z=0}, DurationMs=1000, MixMode='OverrideVelocity'};"
		"local r = mover_queue_move(comp, spec); assert(r.ok == false and r.status == 'no_pie', 'queue_move refused: ' .. tostring(r.status));"
		"r = mover_queue_modifier(comp, {struct='StanceModifier', stance='Crouch'}); assert(r.ok == false and r.status == 'no_pie', 'queue_modifier refused');"
		"r = mover_queue_effect(comp, {struct='JumpImpulseEffect', UpwardsSpeed=600}); assert(r.ok == false and r.status == 'no_pie', 'queue_effect refused');"
		"r = mover_queue_mode(comp, 'Flying'); assert(r.ok == false and r.status == 'no_pie', 'queue_mode refused');"
		"r = mover_cancel_modifier(comp, 1); assert(r.ok == false and r.status == 'no_pie', 'cancel_modifier refused');"
		"local h = mover_find(comp); r = h:queue_move(spec); assert(r.ok == false and r.status == 'no_pie', 'handle queue refused');"
		"r = mover_queue_move(comp, 'not-a-table'); assert(r.ok == false and r.status == 'invalid_request', 'string spec is invalid_request, not a Lua error');"
		"r = mover_queue_modifier(comp, nil); assert(r.ok == false and r.status == 'invalid_request', 'nil modifier spec is invalid_request');"
		"r = mover_queue_effect(comp, 42); assert(r.ok == false and r.status == 'invalid_request', 'number effect spec is invalid_request');"
		"r = mover_cancel_modifier(comp, 'seven'); assert(r.ok == false and r.status == 'invalid_request', 'string handle is invalid_request');"
		"r = h:queue_move(nil); assert(r.ok == false and r.status == 'invalid_request', 'handle wrapper nil spec is invalid_request');"
		"local st = mover_state(comp); assert(st.ok, st.error); assert(st.is_playing == false, 'not playing');"
		"assert(st.speed == 0, 'velocity zero in editor world'); assert(#st.active_moves == 0 and #st.queued_moves == 0, 'no moves');"
		"assert(type(st.modifiers.active) == 'table' and #st.modifiers.active == 0, 'no modifiers');"
		"assert(type(st.time_step) == 'table' and type(st.floor) == 'table' and st.floor.found == false, 'time step and floor present');"
		"local t = mover_tags(comp, {}); assert(t.ok, t.error); assert(type(t.tags) == 'table', 'tags table');"
		"assert(mover_tags(comp, {add={'Not.A.Registered.Tag.NSAI'}}).ok == false, 'unregistered tag refused')"))
	{
		return false;
	}
	TestEqual(TEXT("refusals leave the mode map"), Mover->MovementModes.Num(), 1);
	TestFalse(TEXT("queue refusals leave the level clean"), LevelPackage->IsDirty());

#if UE_VERSION_OLDER_THAN(5, 7, 0)
	if (!Harness.Run("local r = mover_register_move(comp, 'LaunchMoveLogic'); assert(r.ok == false and r.status == 'unsupported_engine', 'register unsupported before 5.7');"
		"r = mover_cancel_by_tag(comp, 'Mover.Stance.IsCrouching'); assert(r.ok == false and r.status == 'unsupported_engine', 'cancel_by_tag unsupported before 5.7');"
		"r = mover_queue_move(comp, {logic='LaunchMoveLogic'}); assert(r.ok == false, 'logic path refused before 5.7')"))
	{
		return false;
	}
#else
	if (!Harness.Run("local r = mover_register_move(comp, 'LaunchMoveLogic'); assert(r.ok and r.pending, r.error);"
		"assert(#r.pending_registration == 1 and r.pending_registration[1] == 'LaunchMoveLogic', 'pending registration echoed');"
		"assert(mover_register_move(comp, 'NotALogicClass').ok == false, 'unknown logic refused');"
		"assert(mover_register_move(comp, 'LayeredMoveLogic').ok == false, 'abstract logic refused');"
		"local u = mover_unregister_move(comp, 'LaunchMoveLogic'); assert(u.ok, u.error); assert(#u.pending_registration == 0, 'unregister clears the pending add');"
		"r = mover_queue_move(comp, {logic='LaunchMoveLogic'}); assert(r.ok == false and r.status == 'no_pie', 'logic path refused outside PIE');"
		"r = mover_cancel_by_tag(comp, 'Mover.Stance.IsCrouching'); assert(r.ok == false and r.status == 'no_pie', 'cancel_by_tag refused outside PIE')"))
	{
		return false;
	}
	TArray<UClass*> Pending = NSAIMoverExtension::ReadPendingMoveRegistrations(Mover, false);
	TestEqual(TEXT("pending registration cleared natively"), Pending.Num(), 0);
#endif
#if UE_VERSION_OLDER_THAN(5, 8, 0)
	if (!Harness.Run("local r = mover_has_features_with_tag(comp, 'Mover.Stance.IsCrouching'); assert(r.ok == false and r.status == 'unsupported_engine')"))
	{
		return false;
	}
#else
	if (!Harness.Run("local r = mover_has_features_with_tag(comp, 'Mover.Stance.IsCrouching'); assert(r.ok and r.found == false, 'no features outside play')"))
	{
		return false;
	}
#endif
	return true;
}

#endif // WITH_NSAI_MOVER_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

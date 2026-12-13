// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Nested-transaction test for the Sequencer verbs (cr_sequence_add_track /
// cr_sequence_set_euler_keys in LuaBinding_ControlRig.cpp): their post-write
// refusals run nested inside a caller's transaction, must compensate
// explicitly (RemoveTrack / RestoreControlRigTransformParameter) and must not
// cancel the caller's record. Failure branches are reached through the
// dev-only injection hook (NSAIControlRigExtension::TestSupport).
//
// Fixture: an engine Control Rig module duplicated through the Lua surface
// plus an in-memory LevelSequence with one possessable. Without a duplicable
// engine rig the test warns and passes.

#ifndef WITH_NSAI_CONTROLRIG_INTEGRATION
#define WITH_NSAI_CONTROLRIG_INTEGRATION 0
#endif
#if WITH_NSAI_CONTROLRIG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "ControlRigExtensionBinding.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ControlRig.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "LevelSequence.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "ObjectTools.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyElements.h"
#include "ScopedTransaction.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "UObject/Package.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackControlRigNestedRefusalTest,
	"NeoStack.ControlRig.NestedRefusalPreservesOuter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackControlRigNestedRefusalTest::RunTest(const FString& Parameters)
{
	using namespace NSAIControlRigExtension;

	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: GEditor / transaction buffer unavailable"));
		return true;
	}
	if (GEditor->IsTransactionActive() || GUndo)
	{
		AddWarning(TEXT("Not exercised: another editor transaction is active"));
		return true;
	}

	// --- Fixture 1: a standalone Control Rig with one EulerTransform control,
	//     built through the Lua surface outside any outer transaction. ---
	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString RigName = TEXT("CR_NestedProbe_") + Suffix;
	const FString RigPath = TEXT("/Game/_BindingTests/") + RigName;
	const FString ControlName = TEXT("NestedProbeCtrl");
	const FScriptResult RigFixture = FNeoLuaState::ExecuteSyncBlocking(FString::Printf(TEXT(R"LUA(
local rig_path = "%s"
local rig_name = "%s"
local candidates = { "/ControlRig/Modules/Modules58/Root", "/ControlRig/Modules/Root" }
local duplicated = nil
for _, source in ipairs(candidates) do
    local result = duplicate_asset(source, rig_name, "/Game/_BindingTests")
    if result and result.success then duplicated = source break end
end
if not duplicated then return "missing" end
local cr = open_asset(rig_path)
if not cr then return "open-failed" end
if cr.make_standalone and not cr:make_standalone() then return "standalone-failed" end
if not cr:add("control", { name = "%s", control_type = "EulerTransform" }) then
    return "control-failed"
end
if not cr:save() then return "save-failed" end
return "ok"
)LUA"), *RigPath, *RigName, *ControlName));
	// Native deletion on purpose: the Lua delete_asset verb always yields
	// (DeleteAssetLuaCFunc -> AwaitAsync, LuaBinding_Explore.cpp), and
	// FNeoLuaState::ExecuteSyncBlocking cancels a yielding script with a logged
	// error ("script yielded; cancelling"), which the automation framework
	// counts as a test failure. ObjectTools::ForceDeleteObjects (UnrealEd,
	// ObjectTools.h:403) closes referencing editors, clears references and
	// removes the package file synchronously.
	auto DeleteRigFixture = [this, RigPath, RigName]()
	{
		if (GEditor->IsTransactionActive())
		{
			AddWarning(FString::Printf(
				TEXT("rig fixture '%s' left on disk: an editor transaction is still active"), *RigPath));
			return;
		}
		const FString RigObjectPath = RigPath + TEXT(".") + RigName;
		UObject* Rig = FindObject<UObject>(nullptr, *RigObjectPath);
		if (!Rig && FPackageName::DoesPackageExist(RigPath))
		{
			Rig = LoadObject<UObject>(nullptr, *RigObjectPath);
		}
		if (!Rig)
		{
			return;
		}
		TArray<UObject*> ToDelete;
		ToDelete.Add(Rig);
		const int32 Deleted = ObjectTools::ForceDeleteObjects(ToDelete, /*ShowConfirmation=*/false);
		if (Deleted != 1)
		{
			AddWarning(FString::Printf(
				TEXT("rig fixture '%s' was not deleted (ForceDeleteObjects returned %d); leftover under Content/_BindingTests"),
				*RigPath, Deleted));
		}
	};

	if (!RigFixture.bSuccess || RigFixture.ReturnValue != TEXT("ok"))
	{
		AddWarning(FString::Printf(
			TEXT("Not exercised: Control Rig fixture unavailable (%s %s)"),
			*RigFixture.ReturnValue, *RigFixture.Error));
		if (RigFixture.ReturnValue != TEXT("missing"))
		{
			DeleteRigFixture();
		}
		return true;
	}
	// The rig fixture is on disk from here on; delete it on every exit path
	// (including the sequence-fixture failures below).
	ON_SCOPE_EXIT
	{
		TestSupport::SetSequenceFailureForTest(0);
		DeleteRigFixture();
	};

	// --- Fixture 2: an in-memory LevelSequence with one possessable. ---
	const FString SequenceName = TEXT("LS_NestedProbe_") + Suffix;
	const FString SequencePath = TEXT("/Game/_BindingTests/") + SequenceName;
	UPackage* SequencePackage = CreatePackage(*SequencePath);
	ULevelSequence* Sequence = NewObject<ULevelSequence>(
		SequencePackage, *SequenceName, RF_Public | RF_Standalone | RF_Transactional);
	if (!TestNotNull(TEXT("sequence fixture"), Sequence))
	{
		return false;
	}
	Sequence->Initialize();
	FAssetRegistryModule::AssetCreated(Sequence);
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	if (!TestNotNull(TEXT("sequence movie scene"), MovieScene))
	{
		return false;
	}
	MovieScene->SetDisplayRate(FFrameRate(24, 1));
	// UMovieScene has no SetTickResolution; the direct setter is the only
	// public API (Engine/Source/Runtime/MovieScene/Public/MovieScene.h:819 on
	// 5.8, :802 on 5.5). The scene is empty here so no conversion is needed.
	MovieScene->SetTickResolutionDirectly(FFrameRate(24000, 1));
	MovieScene->SetPlaybackRange(TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(24000)));
	const FString BindingName = TEXT("NestedProbe");
	const FGuid BindingGuid = MovieScene->AddPossessable(BindingName, AActor::StaticClass());
	TestTrue(TEXT("possessable binding created"), BindingGuid.IsValid());
	SequencePackage->SetDirtyFlag(false);

	// Scope exits run in reverse declaration order: the sequence is removed
	// first, then the rig asset (declared above) is deleted.
	ON_SCOPE_EXIT
	{
		if (ULevelSequence* Live = FindObject<ULevelSequence>(nullptr, *(SequencePath + TEXT(".") + SequenceName)))
		{
			TWeakObjectPtr<UPackage> WeakPackage = Live->GetPackage();
			ObjectTools::DeleteSingleObject(Live, false);
			if (UPackage* LivePackage = WeakPackage.Get())
			{
				LivePackage->SetDirtyFlag(false);
			}
		}
	};

	// --- A bare Lua state carrying only the Control Rig binding. ---
	FLuaSessionData Session;
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::table, sol::lib::math);
	BindControlRigLua(Lua, Session);
	Lua["sequence_path"] = TCHAR_TO_UTF8(*SequencePath);
	Lua["rig_path"] = TCHAR_TO_UTF8(*RigPath);
	Lua["binding_name"] = TCHAR_TO_UTF8(*BindingName);
	Lua["control_name"] = TCHAR_TO_UTF8(*ControlName);

	auto RunBool = [this, &Lua](const char* Code, bool& bOut) -> bool
	{
		sol::protected_function_result Result = Lua.safe_script(Code, sol::script_pass_on_error);
		if (!Result.valid())
		{
			sol::error Error = Result;
			AddError(FString::Printf(TEXT("Lua failed: %s"), UTF8_TO_TCHAR(Error.what())));
			return false;
		}
		bOut = Result.get<bool>(0);
		return true;
	};
	auto TrackCount = [MovieScene, BindingGuid]() -> int32
	{
		return MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), BindingGuid).Num();
	};
	auto KeyCountFor = [MovieScene, BindingGuid, ControlName]() -> int32
	{
		for (UMovieSceneTrack* Candidate : MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), BindingGuid))
		{
			if (UMovieSceneControlRigParameterTrack* Track = Cast<UMovieSceneControlRigParameterTrack>(Candidate))
			{
				for (UMovieSceneSection* Section : Track->GetAllSections())
				{
					if (UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(Section))
					{
						for (const FTransformParameterNameAndCurves& Curves : CRSection->GetTransformParameterNamesAndCurves())
						{
							if (Curves.ParameterName == FName(*ControlName))
							{
								return Curves.Rotation[0].GetNumKeys();
							}
						}
					}
				}
			}
		}
		return -1;
	};

	const char* AddTrackCode =
		"return cr_sequence_add_track(sequence_path, { binding = binding_name, control_rig = rig_path, start_frame = 0, end_frame = 24 }) ~= nil";
	const char* SetKeysCode =
		"return cr_sequence_set_euler_keys(sequence_path, { binding = binding_name, control_rig = rig_path, control = control_name,"
		" keys = { { frame = 0, rotation = { roll = 0 } }, { frame = 12, rotation = { roll = 20 } } } }) ~= nil";

	const TRange<FFrameNumber> OriginalRange = MovieScene->GetPlaybackRange();
	const FGuid HistoryBefore = GEditor->Trans->GetUndoContext(false).TransactionId;
	{
		FScopedTransaction Outer(FText::FromString(TEXT("NeoStack outer sequence edit")));
		Sequence->Modify();
		MovieScene->Modify();
		MovieScene->SetPlaybackRange(TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(48000)));
		const FGuid OuterId = GUndo ? GUndo->GetContext().TransactionId : FGuid();

		auto CheckOuter = [this, OuterId](const TCHAR* Step)
		{
			TestTrue(FString::Printf(TEXT("%s: outer transaction survives"), Step), GEditor->IsTransactionActive());
			if (const UTransBuffer* Buffer = Cast<UTransBuffer>(GEditor->Trans))
			{
				TestEqual(FString::Printf(TEXT("%s: outer is the only active transaction"), Step), Buffer->ActiveCount, 1);
			}
			TestTrue(FString::Printf(TEXT("%s: outer transaction identity unchanged"), Step),
				GUndo && GUndo->GetContext().TransactionId == OuterId);
		};

		// Stage 1: refusal after the track was added.
		bool bCreated = true;
		TestSupport::SetSequenceFailureForTest(1);
		bool bRan = RunBool(AddTrackCode, bCreated);
		TestSupport::SetSequenceFailureForTest(0);
		if (!bRan) return false;
		TestFalse(TEXT("injected post-AddTrack failure is refused"), bCreated);
		TestEqual(TEXT("refused add_track removes its track"), TrackCount(), 0);
		CheckOuter(TEXT("add_track stage 1"));

		TestSupport::SetSequenceFailureForTest(3);
		bRan = RunBool(AddTrackCode, bCreated);
		TestSupport::SetSequenceFailureForTest(0);
		if (!bRan) return false;
		TestFalse(TEXT("injected post-section failure is refused"), bCreated);
		TestEqual(TEXT("refused add_track after section creation removes its track"), TrackCount(), 0);
		CheckOuter(TEXT("add_track stage 3"));

		// Valid nested add_track inside the same outer transaction.
		if (!RunBool(AddTrackCode, bCreated)) return false;
		TestTrue(TEXT("later nested add_track succeeds"), bCreated);
		TestEqual(TEXT("nested add_track creates one track"), TrackCount(), 1);
		CheckOuter(TEXT("add_track success"));

		// Stage 2: readback mismatch after keys were written.
		if (bCreated)
		{
			bool bKeyed = true;
			TestSupport::SetSequenceFailureForTest(2);
			bRan = RunBool(SetKeysCode, bKeyed);
			TestSupport::SetSequenceFailureForTest(0);
			if (!bRan) return false;
			TestFalse(TEXT("injected readback mismatch is refused"), bKeyed);
			TestEqual(TEXT("refused set_euler_keys restores the parameter (no keys)"), KeyCountFor(), 0);
			CheckOuter(TEXT("set_euler_keys stage 2"));

			if (!RunBool(SetKeysCode, bKeyed)) return false;
			TestTrue(TEXT("later nested set_euler_keys succeeds"), bKeyed);
			TestEqual(TEXT("nested set_euler_keys writes both keys"), KeyCountFor(), 2);
			CheckOuter(TEXT("set_euler_keys success"));
		}
		TestTrue(TEXT("earlier outer edit preserved"),
			MovieScene->GetPlaybackRange() == TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(48000)));
	}
	TestFalse(TEXT("outer scope closes cleanly"), GEditor->IsTransactionActive());
	TestTrue(TEXT("outer edit produced an undo record"),
		GEditor->Trans->GetUndoContext(false).TransactionId != HistoryBefore);
	TestTrue(TEXT("outer Undo succeeds after nested refusals"), GEditor->UndoTransaction(false));
	TestTrue(TEXT("outer Undo restores the playback range"), MovieScene->GetPlaybackRange() == OriginalRange);
	TestEqual(TEXT("outer Undo removes the nested track"), TrackCount(), 0);
	return true;
}

#endif // WITH_NSAI_CONTROLRIG_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native automation tests for the Epic toolsets integration. Self-seeding:
// sandboxes get GUID names, skills are created under the transient
// /Automation/ mount (engine pattern AgentSkillsTest.cpp:42-70), catalogue
// imports go to a GUID-suffixed Saved/ directory. Missing plugins warn and pass.

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#ifndef WITH_NSAI_EPICTOOLSETS_FILESANDBOX
#define WITH_NSAI_EPICTOOLSETS_FILESANDBOX 0
#endif

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "EpicAgentSkillBridge.h"
#include "EpicSkillCatalogue.h"
#include "EpicToolsetCoverage.h"
#include "NeoStackFileSandbox.h"
#include "NSAIEpicToolsetsSettings.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Skills/NeoStackSkill.h"
#include "UObject/Package.h"

namespace
{
	FString NewSuffix()
	{
		return FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(12);
	}

	bool JsonOk(const TSharedPtr<FJsonObject>& Result)
	{
		bool bOk = false;
		return Result.IsValid() && Result->TryGetBoolField(TEXT("ok"), bOk) && bOk;
	}

	FString JsonString(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field)
	{
		FString Value;
		if (Result.IsValid())
		{
			Result->TryGetStringField(Field, Value);
		}
		return Value;
	}

	bool JsonBool(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field)
	{
		bool bValue = false;
		if (Result.IsValid())
		{
			Result->TryGetBoolField(Field, bValue);
		}
		return bValue;
	}

	double JsonNumber(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field)
	{
		double Value = 0.0;
		if (Result.IsValid())
		{
			Result->TryGetNumberField(Field, Value);
		}
		return Value;
	}

	FString Describe(const TSharedPtr<FJsonObject>& Result)
	{
		return FString::Printf(TEXT("ok=%s code=%s error=%s"),
			JsonOk(Result) ? TEXT("true") : TEXT("false"), *JsonString(Result, TEXT("code")), *JsonString(Result, TEXT("error")));
	}

	bool SamePath(const FString& A, const FString& B)
	{
		FString NA = FPaths::ConvertRelativePathToFull(A);
		FString NB = FPaths::ConvertRelativePathToFull(B);
		FPaths::NormalizeFilename(NA);
		FPaths::NormalizeFilename(NB);
		return NA.Equals(NB, ESearchCase::IgnoreCase);
	}

	/** Leaves any active sandbox; false when it is locked (then tests warn and pass). */
	bool EnsureNoActiveSandbox(FAutomationTestBase& Test)
	{
		const TSharedPtr<FJsonObject> Status = NSAIFileSandbox::Status();
		if (!JsonBool(Status, TEXT("active")))
		{
			return true;
		}
		const TSharedPtr<FJsonObject> Leave = NSAIFileSandbox::Leave();
		if (!JsonOk(Leave))
		{
			Test.AddWarning(FString::Printf(TEXT("Not exercised: a locked sandbox '%s' is active (%s)"), *JsonString(Status, TEXT("name")), *JsonString(Leave, TEXT("lock_reason"))));
			return false;
		}
		return true;
	}

	bool IsValidNeoStackSkillName(const FString& Name)
	{
		// Mirrors NeoStackSkillStore::ValidName (SkillInstallStore.cpp:605-610).
		if (Name.IsEmpty() || Name.Len() > 64 || Name[0] == TEXT('-') || Name.EndsWith(TEXT("-")))
		{
			return false;
		}
		for (TCHAR C : Name)
		{
			if (!((C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '-'))
			{
				return false;
			}
		}
		return true;
	}
}

// ───────────────────────────── Sandbox ─────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackEpicToolsetsSandboxLifecycleTest,
	"NeoStack.EpicToolsets.SandboxLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicToolsetsSandboxLifecycleTest::RunTest(const FString&)
{
	FString Reason;
	if (!NSAIFileSandbox::IsAvailable(&Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: FileSandboxCore module not loaded (%s)"), *Reason));
		return true;
	}
	if (!EnsureNoActiveSandbox(*this))
	{
		return true;
	}
	const FString Name = TEXT("NeoStackTest_Sandbox_") + NewSuffix();
	const FString OtherName = TEXT("NeoStackTest_Other_") + NewSuffix();
	ON_SCOPE_EXIT
	{
		NSAIFileSandbox::Leave();
		NSAIFileSandbox::Delete(Name, true);
		NSAIFileSandbox::Delete(OtherName, true);
	};

	const TSharedPtr<FJsonObject> Enter = NSAIFileSandbox::Enter(Name, NSAIFileSandbox::FEnterOptions{ TEXT("NeoStack lifecycle test") });
	TestTrue(FString::Printf(TEXT("Enter creates the sandbox (%s)"), *Describe(Enter)), JsonOk(Enter) && JsonBool(Enter, TEXT("created")));

	TSharedPtr<FJsonObject> Status = NSAIFileSandbox::Status();
	TestTrue(TEXT("Status reports active"), JsonBool(Status, TEXT("active")));
	TestEqual(TEXT("Status reports the sandbox name"), JsonString(Status, TEXT("name")), Name);
	TestEqual(TEXT("Fresh sandbox has no changes"), static_cast<int32>(JsonNumber(Status, TEXT("change_count"))), 0);
	TestTrue(TEXT("Status carries the support keys"), Status->HasField(TEXT("available")) && Status->HasField(TEXT("plugin_enabled")) && Status->HasField(TEXT("engine_version")) && Status->HasField(TEXT("reason")));

	const TSharedPtr<FJsonObject> EnterAgain = NSAIFileSandbox::Enter(Name, NSAIFileSandbox::FEnterOptions());
	TestTrue(FString::Printf(TEXT("Entering the active sandbox again is a no-op (%s)"), *Describe(EnterAgain)), JsonOk(EnterAgain) && JsonBool(EnterAgain, TEXT("already_active")));

	const TSharedPtr<FJsonObject> EnterOther = NSAIFileSandbox::Enter(OtherName, NSAIFileSandbox::FEnterOptions());
	TestTrue(TEXT("Entering a different sandbox without leave_active is refused"), !JsonOk(EnterOther));
	TestEqual(TEXT("Refusal code is another_sandbox_active"), JsonString(EnterOther, TEXT("code")), FString(TEXT("another_sandbox_active")));

	const TSharedPtr<FJsonObject> Changes = NSAIFileSandbox::Changes(true);
	TestTrue(TEXT("Changes succeeds"), JsonOk(Changes));
	TestEqual(TEXT("No changes yet"), static_cast<int32>(JsonNumber(Changes, TEXT("count"))), 0);

	const TSharedPtr<FJsonObject> Leave = NSAIFileSandbox::Leave();
	TestTrue(FString::Printf(TEXT("Leave succeeds (%s)"), *Describe(Leave)), JsonOk(Leave) && JsonBool(Leave, TEXT("was_active")));
	Status = NSAIFileSandbox::Status();
	TestFalse(TEXT("Status reports inactive after Leave"), JsonBool(Status, TEXT("active")));

	const TSharedPtr<FJsonObject> LeaveAgain = NSAIFileSandbox::Leave();
	TestTrue(TEXT("Leave with no sandbox is ok with was_active=false"), JsonOk(LeaveAgain) && !JsonBool(LeaveAgain, TEXT("was_active")));

	const TSharedPtr<FJsonObject> List = NSAIFileSandbox::List();
	TestTrue(TEXT("List succeeds"), JsonOk(List));
	bool bListed = false;
	const TArray<TSharedPtr<FJsonValue>>* Sandboxes = nullptr;
	if (List->TryGetArrayField(TEXT("sandboxes"), Sandboxes) && Sandboxes)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Sandboxes)
		{
			if (JsonString(Value->AsObject(), TEXT("name")) == Name)
			{
				bListed = true;
			}
		}
	}
	TestTrue(TEXT("Left sandbox is preserved on disk and listed"), bListed);

	const TSharedPtr<FJsonObject> Resume = NSAIFileSandbox::Enter(Name, NSAIFileSandbox::FEnterOptions());
	TestTrue(FString::Printf(TEXT("Entering an existing name resumes it (%s)"), *Describe(Resume)), JsonOk(Resume) && JsonBool(Resume, TEXT("resumed")));
	const TSharedPtr<FJsonObject> DeleteActive = NSAIFileSandbox::Delete(Name, false);
	TestTrue(TEXT("Deleting the active sandbox without force is refused"), !JsonOk(DeleteActive) && JsonString(DeleteActive, TEXT("code")) == TEXT("sandbox_active"));
	const TSharedPtr<FJsonObject> DeleteForced = NSAIFileSandbox::Delete(Name, true);
	TestTrue(FString::Printf(TEXT("Forced delete leaves and deletes (%s)"), *Describe(DeleteForced)), JsonOk(DeleteForced) && JsonBool(DeleteForced, TEXT("deleted")));
	TestFalse(TEXT("No sandbox active after forced delete"), JsonBool(NSAIFileSandbox::Status(), TEXT("active")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackEpicToolsetsSandboxPersistDiscardTest,
	"NeoStack.EpicToolsets.SandboxPersistDiscard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicToolsetsSandboxPersistDiscardTest::RunTest(const FString&)
{
	FString Reason;
	if (!NSAIFileSandbox::IsAvailable(&Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: FileSandboxCore module not loaded (%s)"), *Reason));
		return true;
	}
	if (!EnsureNoActiveSandbox(*this))
	{
		return true;
	}

	// Refusals without an active sandbox.
	const TSharedPtr<FJsonObject> PersistNone = NSAIFileSandbox::Persist({}, false);
	TestTrue(TEXT("Persist with no active sandbox is refused"), !JsonOk(PersistNone) && JsonString(PersistNone, TEXT("code")) == TEXT("no_active_sandbox"));
	const TSharedPtr<FJsonObject> DiscardEmptyList = NSAIFileSandbox::Discard({}, /*bExplicitFiles*/ true);
	TestTrue(TEXT("Discard with an explicit empty file list is refused"), !JsonOk(DiscardEmptyList) && JsonString(DiscardEmptyList, TEXT("code")) == TEXT("empty_file_list"));
	const TSharedPtr<FJsonObject> DiscardNone = NSAIFileSandbox::Discard({}, false);
	TestTrue(TEXT("Discard with no active sandbox is refused"), !JsonOk(DiscardNone) && JsonString(DiscardNone, TEXT("code")) == TEXT("no_active_sandbox"));

	const FString Suffix = NewSuffix();
	const FString DiscardSandbox = TEXT("NeoStackTest_Discard_") + Suffix;
	const FString PersistSandbox = TEXT("NeoStackTest_Persist_") + Suffix;
	const FString PackageName = TEXT("/Game/_BindingTests/SandboxCube_") + Suffix;
	FString Filename;
	if (!FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, FPackageName::GetAssetPackageExtension()))
	{
		AddError(TEXT("Could not map the test package to a filename"));
		return false;
	}
	Filename = FPaths::ConvertRelativePathToFull(Filename);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	ON_SCOPE_EXIT
	{
		NSAIFileSandbox::Leave();
		NSAIFileSandbox::Delete(DiscardSandbox, true);
		NSAIFileSandbox::Delete(PersistSandbox, true);
		if (UEditorAssetLibrary::DoesAssetExist(PackageName))
		{
			UEditorAssetLibrary::DeleteAsset(PackageName);
		}
	};

	auto DuplicateAndSave = [&]() -> bool
	{
		UObject* Duplicate = UEditorAssetLibrary::DuplicateAsset(TEXT("/Engine/BasicShapes/Cube"), PackageName);
		if (!Duplicate)
		{
			return false;
		}
		return UEditorAssetLibrary::SaveLoadedAsset(Duplicate, /*bOnlyIfIsDirty*/ false);
	};

	// Discard branch.
	{
		const TSharedPtr<FJsonObject> Enter = NSAIFileSandbox::Enter(DiscardSandbox, NSAIFileSandbox::FEnterOptions{ TEXT("NeoStack discard test") });
		if (!JsonOk(Enter))
		{
			AddError(FString::Printf(TEXT("Enter failed: %s"), *Describe(Enter)));
			return false;
		}
		if (!DuplicateAndSave())
		{
			AddWarning(TEXT("Not exercised: could not duplicate and save /Engine/BasicShapes/Cube inside the sandbox"));
			return true;
		}
		const TSharedPtr<FJsonObject> Changes = NSAIFileSandbox::Changes(true);
		bool bFoundAdded = false;
		const TArray<TSharedPtr<FJsonValue>>* ChangeArray = nullptr;
		if (Changes->TryGetArrayField(TEXT("changes"), ChangeArray) && ChangeArray)
		{
			for (const TSharedPtr<FJsonValue>& Value : *ChangeArray)
			{
				const TSharedPtr<FJsonObject> Change = Value->AsObject();
				if (SamePath(JsonString(Change, TEXT("path")), Filename))
				{
					bFoundAdded = JsonString(Change, TEXT("action")) == TEXT("Added");
					TestEqual(TEXT("Change carries the package name"), JsonString(Change, TEXT("package")), PackageName);
				}
			}
		}
		TestTrue(FString::Printf(TEXT("Saved asset is listed as Added (%d change(s))"), static_cast<int32>(JsonNumber(Changes, TEXT("count")))), bFoundAdded);

		const TSharedPtr<FJsonObject> Discard = NSAIFileSandbox::Discard({}, false);
		TestTrue(FString::Printf(TEXT("Discard all succeeds (%s)"), *Describe(Discard)), JsonOk(Discard) && JsonBool(Discard, TEXT("discarded_all")));
		TestEqual(TEXT("No changes remain after discard"), static_cast<int32>(JsonNumber(NSAIFileSandbox::Changes(false), TEXT("count"))), 0);
		const TSharedPtr<FJsonObject> Leave = NSAIFileSandbox::Leave();
		TestTrue(FString::Printf(TEXT("Leave after discard (%s)"), *Describe(Leave)), JsonOk(Leave));
		TestFalse(TEXT("Discarded asset never reached the real filesystem"), PlatformFile.FileExists(*Filename));
	}

	// Persist branch.
	{
		const TSharedPtr<FJsonObject> Enter = NSAIFileSandbox::Enter(PersistSandbox, NSAIFileSandbox::FEnterOptions{ TEXT("NeoStack persist test") });
		if (!JsonOk(Enter))
		{
			AddError(FString::Printf(TEXT("Enter failed: %s"), *Describe(Enter)));
			return false;
		}
		// Persist-all gathers the changed files first; a clean sandbox has nothing to gather.
		const TSharedPtr<FJsonObject> PersistClean = NSAIFileSandbox::Persist({}, /*bMakeWritable*/ true);
		TestTrue(FString::Printf(TEXT("Persist all on a clean sandbox is refused with no_changes (%s)"), *Describe(PersistClean)),
			!JsonOk(PersistClean) && JsonString(PersistClean, TEXT("code")) == TEXT("no_changes"));
		if (!DuplicateAndSave())
		{
			AddWarning(TEXT("Not exercised: could not duplicate and save the cube for the persist branch"));
			return true;
		}
		const TSharedPtr<FJsonObject> Persist = NSAIFileSandbox::Persist({}, /*bMakeWritable*/ true);
		TestTrue(FString::Printf(TEXT("Persist all succeeds (%s)"), *Describe(Persist)), JsonOk(Persist));
		TestEqual(TEXT("Persist status is Success"), JsonString(Persist, TEXT("status")), FString(TEXT("Success")));
		TestTrue(TEXT("Persist all reports persisted_all and at least one persisted file"),
			JsonBool(Persist, TEXT("persisted_all")) && JsonNumber(Persist, TEXT("requested")) >= 1);
		const TSharedPtr<FJsonObject> Leave = NSAIFileSandbox::Leave();
		TestTrue(FString::Printf(TEXT("Leave after persist (%s)"), *Describe(Leave)), JsonOk(Leave));
		TestTrue(TEXT("Persisted asset exists on the real filesystem"), PlatformFile.FileExists(*Filename));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackEpicToolsetsSandboxAvailabilityShapeTest,
	"NeoStack.EpicToolsets.SandboxAvailabilityShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicToolsetsSandboxAvailabilityShapeTest::RunTest(const FString&)
{
	const TSharedPtr<FJsonObject> Status = NSAIFileSandbox::Status();
	TestTrue(TEXT("sandbox_status always returns ok with the support keys"), JsonOk(Status)
		&& Status->HasField(TEXT("available")) && Status->HasField(TEXT("plugin_enabled"))
		&& Status->HasField(TEXT("engine_version")) && Status->HasField(TEXT("reason")) && Status->HasField(TEXT("active")));
#if !WITH_NSAI_EPICTOOLSETS_FILESANDBOX
	TestFalse(TEXT("Compile-time stub reports available=false"), JsonBool(Status, TEXT("available")));
	const TSharedPtr<FJsonObject> Enter = NSAIFileSandbox::Enter(TEXT("NeoStackTest_Stub"), NSAIFileSandbox::FEnterOptions());
	TestTrue(TEXT("Stub Enter is a structured refusal"), !JsonOk(Enter) && JsonString(Enter, TEXT("code")) == TEXT("unavailable"));
	AddInfo(TEXT("WITH_NSAI_EPICTOOLSETS_FILESANDBOX=0: sandbox verbs are stubs in this build"));
#else
	AddInfo(FString::Printf(TEXT("WITH_NSAI_EPICTOOLSETS_FILESANDBOX=1: FileSandboxCore %s"), JsonBool(Status, TEXT("available")) ? TEXT("loaded") : TEXT("not loaded")));
#endif
	return true;
}

// ───────────────────────────── Skills ─────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackEpicToolsetsSkillCreateUpdateRefusalsTest,
	"NeoStack.EpicToolsets.SkillCreateUpdateRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicToolsetsSkillCreateUpdateRefusalsTest::RunTest(const FString&)
{
	FString Reason;
	if (!NSAIEpicSkills::IsAvailable(&Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Reason));
		return true;
	}
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: no editor transaction buffer"));
		return true;
	}
	UNSAIEpicToolsetsSettings* Settings = GetMutableDefault<UNSAIEpicToolsetsSettings>();
	if (!Settings)
	{
		AddError(TEXT("Settings CDO unavailable"));
		return false;
	}

	const FString MountPoint = TEXT("/Automation/");
	const FString ContentPath = FPaths::AutomationTransientDir();
	IFileManager::Get().MakeDirectory(*ContentPath, true);
	FPackageName::RegisterMountPoint(MountPoint, ContentPath);

	const bool bSavedAllow = Settings->bAllowSkillWriteThrough;
	const TArray<FString> SavedFolders = Settings->SkillWriteFolders;
	const FString SkillName = TEXT("NeoTest_") + NewSuffix();
	FString SkillPath;
	ON_SCOPE_EXIT
	{
		if (!SkillPath.IsEmpty())
		{
			NSAIEpicSkills::FSkillError Ignored;
			NSAIEpicSkills::DeleteSkill(SkillPath, /*bForce*/ true, Ignored);
		}
		if (UEditorAssetLibrary::DoesAssetExist(MountPoint + SkillName))
		{
			UEditorAssetLibrary::DeleteAsset(MountPoint + SkillName);
		}
		Settings->bAllowSkillWriteThrough = bSavedAllow;
		Settings->SkillWriteFolders = SavedFolders;
		FPackageName::UnRegisterMountPoint(MountPoint, ContentPath);
	};

	NSAIEpicSkills::FCreateSkillArgs Args;
	Args.Folder = TEXT("/Automation");
	Args.Name = SkillName;
	Args.Description = TEXT("Testy test");
	Args.Instructions = TEXT("Do important testy things.");

	// Write-through off: refuse before touching anything.
	Settings->bAllowSkillWriteThrough = false;
	{
		NSAIEpicSkills::FSkillError Error;
		FString Path;
		TestFalse(TEXT("CreateSkill refuses while write-through is disabled"), NSAIEpicSkills::CreateSkill(Args, Path, Error));
		TestEqual(TEXT("Refusal code"), Error.Code, FString(TEXT("write_through_disabled")));
	}

	Settings->bAllowSkillWriteThrough = true;
	Settings->SkillWriteFolders = { TEXT("/Automation") };

	// Argument refusals (AgentSkill.cpp:92-104 parity plus the folder policy).
	{
		NSAIEpicSkills::FSkillError Error;
		NSAIEpicSkills::FCreateSkillArgs Bad = Args;
		Bad.Name.Empty();
		TestFalse(TEXT("Empty name is refused"), NSAIEpicSkills::ValidateCreateArgs(Bad, Error));
		TestEqual(TEXT("Empty name code"), Error.Code, FString(TEXT("invalid_name")));

		Error = NSAIEpicSkills::FSkillError();
		Bad = Args;
		Bad.Name = TEXT("Bad/Name");
		TestFalse(TEXT("Name with a slash is refused"), NSAIEpicSkills::ValidateCreateArgs(Bad, Error));

		Error = NSAIEpicSkills::FSkillError();
		Bad = Args;
		Bad.Folder = TEXT("Automation");
		TestFalse(TEXT("Folder without a leading slash is refused"), NSAIEpicSkills::ValidateCreateArgs(Bad, Error));
		TestEqual(TEXT("Folder code"), Error.Code, FString(TEXT("invalid_folder")));

		Error = NSAIEpicSkills::FSkillError();
		Bad = Args;
		Bad.Folder = TEXT("/Game/NotAllowedSkills");
		TestFalse(TEXT("Folder outside SkillWriteFolders is refused"), NSAIEpicSkills::ValidateCreateArgs(Bad, Error));
		TestEqual(TEXT("Folder policy code"), Error.Code, FString(TEXT("folder_not_allowed")));
	}

	// Create.
	{
		NSAIEpicSkills::FSkillError Error;
		if (!NSAIEpicSkills::CreateSkill(Args, SkillPath, Error))
		{
			AddError(FString::Printf(TEXT("CreateSkill failed: %s (%s)"), *Error.Message, *Error.Code));
			return false;
		}
		TestTrue(TEXT("Created path is a generated class path"), SkillPath.EndsWith(TEXT("_C")) && SkillPath.StartsWith(MountPoint));

		NSAIEpicSkills::FSkillRecord Record;
		TestTrue(TEXT("GetSkill resolves the new skill"), NSAIEpicSkills::GetSkill(SkillPath, Record, Error));
		TestEqual(TEXT("Description written to the CDO"), Record.Description, Args.Description);
		TestEqual(TEXT("Instructions written to the CDO"), Record.Instructions, Args.Instructions);
		TestEqual(TEXT("Kind is blueprint"), Record.Kind, FString(TEXT("blueprint")));
		TestTrue(TEXT("Blueprint skill in an allowed folder is writable"), Record.bWritable);
		TestFalse(TEXT("A described skill is not hidden by Epic"), Record.bHiddenByEpic);

		Error = NSAIEpicSkills::FSkillError();
		NSAIEpicSkills::FCreateSkillArgs Duplicate = Args;
		FString DuplicatePath;
		TestFalse(TEXT("Creating the same skill twice is refused"), NSAIEpicSkills::CreateSkill(Duplicate, DuplicatePath, Error));
		TestEqual(TEXT("Duplicate code"), Error.Code, FString(TEXT("asset_exists")));
	}

	// List contains it.
	{
		NSAIEpicSkills::FListOptions Options;
		TArray<NSAIEpicSkills::FSkillRecord> Records;
		NSAIEpicSkills::FSkillError Error;
		TestTrue(TEXT("ListSkills succeeds"), NSAIEpicSkills::ListSkills(Options, Records, Error));
		TestTrue(TEXT("ListSkills contains the new class path"), Records.ContainsByPredicate([&](const NSAIEpicSkills::FSkillRecord& R) { return R.Path == SkillPath; }));
	}

	// Update + Undo/Redo.
	{
		NSAIEpicSkills::FUpdateSkillArgs Update;
		Update.Description = FString(TEXT("Updated description"));
		NSAIEpicSkills::FSkillRecord Record;
		NSAIEpicSkills::FSkillError Error;
		TestTrue(FString::Printf(TEXT("UpdateSkill succeeds (%s)"), *Error.Message), NSAIEpicSkills::UpdateSkill(SkillPath, Update, Record, Error));
		TestEqual(TEXT("Description updated"), Record.Description, FString(TEXT("Updated description")));
		TestEqual(TEXT("Instructions untouched by a description-only update"), Record.Instructions, Args.Instructions);

		TestTrue(TEXT("Undo restores the previous description"), GEditor->UndoTransaction());
		NSAIEpicSkills::GetSkill(SkillPath, Record, Error);
		TestEqual(TEXT("Description after Undo"), Record.Description, Args.Description);
		TestTrue(TEXT("Redo re-applies the update"), GEditor->RedoTransaction());
		NSAIEpicSkills::GetSkill(SkillPath, Record, Error);
		TestEqual(TEXT("Description after Redo"), Record.Description, FString(TEXT("Updated description")));

		Error = NSAIEpicSkills::FSkillError();
		NSAIEpicSkills::FUpdateSkillArgs Nothing;
		TestFalse(TEXT("Update with no fields is refused"), NSAIEpicSkills::UpdateSkill(SkillPath, Nothing, Record, Error));
		TestEqual(TEXT("Nothing-to-change code"), Error.Code, FString(TEXT("nothing_to_change")));
	}

	// Native class refusal (AgentSkill.cpp:156-162 parity).
	{
		NSAIEpicSkills::FUpdateSkillArgs Update;
		Update.Description = FString(TEXT("nope"));
		NSAIEpicSkills::FSkillRecord Record;
		NSAIEpicSkills::FSkillError Error;
		TestFalse(TEXT("Native UAgentSkill refuses updates"), NSAIEpicSkills::UpdateSkill(TEXT("/Script/ToolsetRegistry.AgentSkill"), Update, Record, Error));
		TestEqual(TEXT("Native refusal code"), Error.Code, FString(TEXT("not_editable")));

		// Any Python-defined skill present in the project must refuse too.
		NSAIEpicSkills::FListOptions Options;
		Options.bIncludeHidden = true;
		TArray<NSAIEpicSkills::FSkillRecord> Records;
		NSAIEpicSkills::ListSkills(Options, Records, Error);
		for (const NSAIEpicSkills::FSkillRecord& R : Records)
		{
			if (R.Kind == TEXT("python"))
			{
				Error = NSAIEpicSkills::FSkillError();
				TestFalse(FString::Printf(TEXT("Python skill %s refuses updates"), *R.Path), NSAIEpicSkills::UpdateSkill(R.Path, Update, Record, Error));
				TestEqual(TEXT("Python refusal code"), Error.Code, FString(TEXT("not_editable")));
				break;
			}
		}
	}

	// Folder policy on update/delete.
	{
		Settings->SkillWriteFolders = { TEXT("/Game/Skills") };
		NSAIEpicSkills::FUpdateSkillArgs Update;
		Update.Description = FString(TEXT("blocked"));
		NSAIEpicSkills::FSkillRecord Record;
		NSAIEpicSkills::FSkillError Error;
		TestFalse(TEXT("Update outside the allowed folders is refused"), NSAIEpicSkills::UpdateSkill(SkillPath, Update, Record, Error));
		TestEqual(TEXT("Update folder code"), Error.Code, FString(TEXT("folder_not_allowed")));
		Error = NSAIEpicSkills::FSkillError();
		TestFalse(TEXT("Delete outside the allowed folders is refused"), NSAIEpicSkills::DeleteSkill(SkillPath, false, Error));
		TestEqual(TEXT("Delete folder code"), Error.Code, FString(TEXT("folder_not_allowed")));
		Settings->SkillWriteFolders = { TEXT("/Automation") };
	}

	// Delete.
	{
		NSAIEpicSkills::FSkillError Error;
		TestTrue(FString::Printf(TEXT("DeleteSkill succeeds (%s)"), *Error.Message), NSAIEpicSkills::DeleteSkill(SkillPath, false, Error));
		NSAIEpicSkills::FSkillRecord Record;
		TestFalse(TEXT("Deleted skill no longer resolves"), NSAIEpicSkills::GetSkill(SkillPath, Record, Error));
		SkillPath.Empty();
	}
	return true;
}

// ───────────────────────────── Catalogue ─────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackEpicToolsetsCatalogueImportTest,
	"NeoStack.EpicToolsets.CatalogueImport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicToolsetsCatalogueImportTest::RunTest(const FString&)
{
	NSAIEpicSkills::FSkillRecord Record;
	Record.Path = TEXT("/Game/Skills/My Skill.My Skill_C");
	Record.ClassName = TEXT("My Skill_C");
	Record.PackageName = TEXT("/Game/Skills/My Skill");
	Record.Description = TEXT("Does things: quickly, with \"quotes\"");
	Record.Instructions = TEXT("Step 1: open the thing.\nStep 2: close it.");
	Record.Prompt = Record.Instructions;
	Record.Kind = TEXT("blueprint");

	const FString Name = NSAIEpicSkillCatalogue::SanitiseSkillName(Record.Path);
	TestEqual(TEXT("Sanitised name"), Name, FString(TEXT("epic-my-skill")));
	TestTrue(TEXT("Sanitised name satisfies NeoStackSkillStore::ValidName"), IsValidNeoStackSkillName(Name));
	TestTrue(TEXT("Long names are trimmed to 64 without a trailing dash"),
		IsValidNeoStackSkillName(NSAIEpicSkillCatalogue::SanitiseSkillName(TEXT("/Game/S/") + FString::ChrN(70, TEXT('A')) + TEXT("-B_C"))));
	TestEqual(TEXT("Native class path sanitises"), NSAIEpicSkillCatalogue::SanitiseSkillName(TEXT("/Script/EditorToolset.BlueprintBasicsSkill")), FString(TEXT("epic-blueprintbasicsskill")));

	const FString Text = NSAIEpicSkillCatalogue::BuildSkillMdText(Record, Name);
	FNeoStackSkill Parsed;
	TestTrue(TEXT("Generated SKILL.md parses"), ParseSkillMdText(Text, TEXT("C:/tmp/epic-my-skill/SKILL.md"), Parsed));
	TestEqual(TEXT("Parsed name"), Parsed.Name, Name);
	TestEqual(TEXT("Parsed description keeps the colon and folds quotes"), Parsed.Description, FString(TEXT("Does things: quickly, with 'quotes'")));
	TestTrue(TEXT("Tags carry epic + agentskill"), Parsed.Tags.Contains(TEXT("epic")) && Parsed.Tags.Contains(TEXT("agentskill")));
	TestTrue(TEXT("Body carries the instructions and the class path"), Text.Contains(Record.Instructions) && Text.Contains(Record.Path));

	const FString Root = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("EpicSkillsTest_") + NewSuffix());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };

	NSAIEpicSkillCatalogue::FImportOptions Options;
	Options.Root = Root;

	NSAIEpicSkills::FSkillRecord Twin = Record;
	Twin.Path = TEXT("/Game/Other/My Skill.My Skill_C");
	Twin.PackageName = TEXT("/Game/Other/My Skill");
	NSAIEpicSkills::FSkillRecord Hidden = Record;
	Hidden.Path = TEXT("/Game/Skills/Hidden.Hidden_C");
	Hidden.ClassName = TEXT("Hidden_C");
	Hidden.Description.Empty();
	Hidden.bHiddenByEpic = true;
	Hidden.HiddenReason = TEXT("empty_description");

	NSAIEpicSkillCatalogue::FImportReport Report;
	TestTrue(TEXT("First import succeeds"), NSAIEpicSkillCatalogue::ImportRecords({ Record, Twin, Hidden }, Options, Report));
	TestEqual(TEXT("Two visible skills imported"), Report.Imported.Num(), 2);
	TestEqual(TEXT("Hidden skill skipped"), Report.Skipped.Num(), 1);
	TestTrue(TEXT("Skip reason recorded"), Report.Skipped.Num() == 1 && Report.Skipped[0].Value == TEXT("empty_description"));
	TestTrue(TEXT("Name collision gets a deterministic suffix"),
		Report.Imported.Num() == 2 && Report.Imported[0].Name == TEXT("epic-my-skill") && Report.Imported[1].Name == TEXT("epic-my-skill-2"));
	TestTrue(TEXT("SKILL.md exists on disk"), Report.Imported.Num() > 0 && FPlatformFileManager::Get().GetPlatformFile().FileExists(*Report.Imported[0].SkillMdPath));

	TestTrue(TEXT("Second import (twin removed) succeeds"), NSAIEpicSkillCatalogue::ImportRecords({ Record }, Options, Report));
	TestEqual(TEXT("One skill after re-import"), Report.Imported.Num(), 1);
	TestTrue(TEXT("Stale twin directory pruned"), Report.Pruned.Contains(TEXT("epic-my-skill-2")));

	TArray<FString> Dirs;
	IFileManager::Get().FindFiles(Dirs, *(Root / TEXT("*")), false, true);
	TestEqual(TEXT("Exactly one skill directory remains (no duplicates)"), Dirs.Num(), 1);

	TArray<NSAIEpicSkillCatalogue::FCatalogueEntry> Entries;
	FString ReadError;
	TestTrue(TEXT("ReadCatalogue succeeds"), NSAIEpicSkillCatalogue::ReadCatalogue(Root, Entries, ReadError));
	TestEqual(TEXT("Catalogue lists one entry"), Entries.Num(), 1);
	TestTrue(TEXT("Entry keeps the Epic class path"), Entries.Num() == 1 && Entries[0].Path == Record.Path);
	return true;
}

// ───────────────────────────── Matrix ─────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackEpicToolsetsMatrixStaticTableTest,
	"NeoStack.EpicToolsets.MatrixStaticTableCoversKnownToolsets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicToolsetsMatrixStaticTableTest::RunTest(const FString&)
{
	using namespace NSAIEpicToolsetCoverage;
	const TArray<FString>& Known = GetKnownToolsetPlugins();
	TestEqual(TEXT("27 Experimental/Toolsets plugin directories are listed"), Known.Num(), 27);
	for (const FString& Plugin : Known)
	{
		const bool bHasRow = GetStaticTable().ContainsByPredicate([&Plugin](const FStaticRow& R) { return R.Plugin == Plugin; });
		TestTrue(FString::Printf(TEXT("Static row exists for %s"), *Plugin), bHasRow);
	}

	const FStaticRow* Automation = FindRowForToolsetName(TEXT("AutomationTestToolset.AutomationTestToolset"));
	TestNotNull(TEXT("C++ toolset name resolves by module qualifier"), Automation);
	if (Automation)
	{
		TestEqual(TEXT("ListTests maps to test_list"), FindEquivalent(*Automation, TEXT("ListTests")), FString(TEXT("test_list")));
		TestTrue(TEXT("Unknown tool has no equivalent"), FindEquivalent(*Automation, TEXT("FlyToTheMoon")).IsEmpty());
	}
	const FStaticRow* Editor = FindRowForToolsetName(TEXT("editor_toolset.toolsets.actor.ActorTools"));
	TestTrue(TEXT("Python dotted toolset name resolves by package"), Editor && Editor->Plugin == TEXT("EditorToolset"));
	TestNull(TEXT("Unknown toolset is unmapped"), FindRowForToolsetName(TEXT("Totally.UnknownToolset")));

	static const TCHAR* Forbidden[] = { TEXT("*.Create*"), TEXT("*.Update*"), TEXT("*.Set*"), TEXT("*.Remove*"), TEXT("*.Compile*"), TEXT("*.Run*"), TEXT("*.Delete*"), TEXT("*.Execute*") };
	for (const FStaticRow& R : GetStaticTable())
	{
		for (const FString& Pattern : R.SuggestedAllow)
		{
			TestFalse(FString::Printf(TEXT("%s suggested allow '%s' is read-only"), *R.Plugin, *Pattern), IsMutatingPattern(Pattern));
			for (const TCHAR* Bad : Forbidden)
			{
				TestFalse(FString::Printf(TEXT("%s suggested allow '%s' does not match %s"), *R.Plugin, *Pattern, Bad), Pattern.MatchesWildcard(Bad, ESearchCase::IgnoreCase));
			}
		}
	}
	TestTrue(TEXT("Mutating names are detected"), IsMutatingPattern(TEXT("*.CreateSkill")) && IsMutatingPattern(TEXT("CompileLiveCoding")) && !IsMutatingPattern(TEXT("*EditorToolset*.Get*")));

	// Offline merge: no live registry.
	TSharedPtr<FJsonObject> Offline = BuildMatrix(nullptr, FBuildOptions());
	TestTrue(TEXT("Offline matrix is ok but unavailable"), JsonOk(Offline) && !JsonBool(Offline, TEXT("available")));
	const TArray<TSharedPtr<FJsonValue>>* Missing = nullptr;
	TestTrue(TEXT("Every static row is reported missing offline"), Offline->TryGetArrayField(TEXT("missing_plugins"), Missing) && Missing && Missing->Num() == GetStaticTable().Num());

	// Synthetic live list: one known toolset fully covered, one unknown.
	TSharedPtr<FJsonObject> Live = MakeShared<FJsonObject>();
	Live->SetBoolField(TEXT("available"), true);
	TArray<TSharedPtr<FJsonValue>> Toolsets;
	{
		TSharedPtr<FJsonObject> Toolset = MakeShared<FJsonObject>();
		Toolset->SetStringField(TEXT("name"), TEXT("AutomationTestToolset.AutomationTestToolset"));
		Toolset->SetStringField(TEXT("version"), TEXT("1"));
		Toolset->SetStringField(TEXT("description"), TEXT("tests"));
		TArray<TSharedPtr<FJsonValue>> Tools;
		for (const TCHAR* ToolName : { TEXT("ListTests"), TEXT("RunTests"), TEXT("StopTests") })
		{
			TSharedPtr<FJsonObject> Tool = MakeShared<FJsonObject>();
			Tool->SetStringField(TEXT("name"), ToolName);
			Tool->SetStringField(TEXT("full_name"), FString(TEXT("AutomationTestToolset.AutomationTestToolset.")) + ToolName);
			Tool->SetBoolField(TEXT("execution_allowed"), false);
			Tools.Add(MakeShared<FJsonValueObject>(Tool));
		}
		Toolset->SetArrayField(TEXT("tools"), MoveTemp(Tools));
		Toolsets.Add(MakeShared<FJsonValueObject>(Toolset));
	}
	{
		TSharedPtr<FJsonObject> Toolset = MakeShared<FJsonObject>();
		Toolset->SetStringField(TEXT("name"), TEXT("Studio.CustomTools"));
		Toolset->SetStringField(TEXT("version"), TEXT("1"));
		Toolset->SetStringField(TEXT("description"), TEXT("studio"));
		TArray<TSharedPtr<FJsonValue>> Tools;
		TSharedPtr<FJsonObject> Tool = MakeShared<FJsonObject>();
		Tool->SetStringField(TEXT("name"), TEXT("DoThing"));
		Tool->SetStringField(TEXT("full_name"), TEXT("Studio.CustomTools.DoThing"));
		Tool->SetBoolField(TEXT("execution_allowed"), false);
		Tools.Add(MakeShared<FJsonValueObject>(Tool));
		Toolset->SetArrayField(TEXT("tools"), MoveTemp(Tools));
		Toolsets.Add(MakeShared<FJsonValueObject>(Toolset));
	}
	Live->SetArrayField(TEXT("toolsets"), MoveTemp(Toolsets));

	TSharedPtr<FJsonObject> Matrix = BuildMatrix(Live, FBuildOptions());
	TestTrue(TEXT("Live matrix is available"), JsonOk(Matrix) && JsonBool(Matrix, TEXT("available")));
	const TSharedPtr<FJsonObject>* Summary = nullptr;
	TestTrue(TEXT("Summary present"), Matrix->TryGetObjectField(TEXT("summary"), Summary) && Summary);
	if (Summary)
	{
		TestEqual(TEXT("One full"), static_cast<int32>(JsonNumber(*Summary, TEXT("full"))), 1);
		TestEqual(TEXT("One unmapped"), static_cast<int32>(JsonNumber(*Summary, TEXT("unmapped"))), 1);
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		Matrix->TryGetArrayField(TEXT("toolsets"), Rows);
		const int32 Total = static_cast<int32>(JsonNumber(*Summary, TEXT("full")) + JsonNumber(*Summary, TEXT("partial")) + JsonNumber(*Summary, TEXT("none")) + JsonNumber(*Summary, TEXT("unmapped")));
		TestTrue(TEXT("Summary counts add up to the live toolset rows"), Rows && Rows->Num() == Total);
		if (Rows)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Rows)
			{
				const TSharedPtr<FJsonObject> Entry = Value->AsObject();
				TestTrue(TEXT("Every row has coverage and tool_count"), Entry->HasField(TEXT("coverage")) && Entry->HasField(TEXT("tool_count")));
				if (JsonString(Entry, TEXT("name")) == TEXT("Studio.CustomTools"))
				{
					TestEqual(TEXT("Unknown live toolset is unmapped, not an error"), JsonString(Entry, TEXT("coverage")), FString(TEXT("unmapped")));
				}
			}
		}
	}
	const FString Markdown = RenderMarkdown(Matrix);
	TestTrue(TEXT("Markdown renders"), Markdown.Contains(TEXT("# Epic toolsets coverage matrix")) && Markdown.Contains(TEXT("Studio.CustomTools")));
	return true;
}

#elif WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackEpicToolsetsUnavailableStubTest,
	"NeoStack.EpicToolsets.UnavailableStub",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicToolsetsUnavailableStubTest::RunTest(const FString&)
{
	AddInfo(TEXT("WITH_NSAI_EPICTOOLSETS_INTEGRATION=0: NSAI_EpicToolsets_Integration compiled as an empty stub (engine < 5.8 or ToolsetRegistry plugin absent); no verbs registered."));
	return true;
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

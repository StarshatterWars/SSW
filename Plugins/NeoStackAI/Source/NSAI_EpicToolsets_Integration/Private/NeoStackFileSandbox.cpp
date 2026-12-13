// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoStackFileSandbox.h"

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "NSAIEpicToolsetsSettings.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"

#if WITH_NSAI_EPICTOOLSETS_FILESANDBOX
#include "IFileSandboxCoreModule.h"
#include "ISandboxManager.h"
#include "ISandboxInstance.h"
#include "Data/SandboxMetaData.h"
#include "Interface/IPersistFeedback.h"
#include "Interface/ISandboxLock.h"
#include "Types/EBreakBehavior.h"
#include "Types/Manager/DeleteSandboxByNameArgs.h"
#include "Types/Manager/DeleteSandboxResult.h"
#include "Types/Manager/LeaveSandboxResult.h"
#include "Types/Manager/LoadSandboxByNameArgs.h"
#include "Types/Manager/LoadSandboxError.h"
#include "Types/Manager/NewSandboxArgs.h"
#include "Types/Manager/NewSandboxError.h"
#include "Types/Manager/SandboxCreationResult.h"
#include "Types/Sandbox/PersistArgs.h"
#include "Types/Sandbox/PersistResult.h"
#include "Types/Sandbox/RevertResult.h"
#include "Types/SandboxedFileChangeInfo.h"
#include "Types/SandboxFileChange.h"
#include "Utils/SandboxDirectoryUtils.h"
#endif

namespace NSAIFileSandbox
{
	namespace
	{
		TSharedPtr<FJsonObject> MakeOk()
		{
			TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetBoolField(TEXT("ok"), true);
			return Result;
		}

		TSharedPtr<FJsonObject> MakeFail(const FString& Error, const TCHAR* Code)
		{
			TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetBoolField(TEXT("ok"), false);
			Result->SetStringField(TEXT("error"), Error);
			Result->SetStringField(TEXT("code"), Code);
			return Result;
		}

		bool IsPluginEnabled()
		{
			return IPluginManager::Get().FindEnabledPlugin(TEXT("FileSandbox")).IsValid();
		}

		FString EngineVersionString()
		{
			return FEngineVersion::Current().ToString(EVersionComponent::Patch);
		}

		void AddSupportKeys(const TSharedPtr<FJsonObject>& Result, bool bAvailable, const FString& Reason)
		{
			Result->SetBoolField(TEXT("available"), bAvailable);
			Result->SetBoolField(TEXT("plugin_enabled"), IsPluginEnabled());
			Result->SetStringField(TEXT("engine_version"), EngineVersionString());
			Result->SetStringField(TEXT("reason"), Reason);
		}

		bool IsNeoStackName(const FString& Name)
		{
			const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
			const FString Prefix = Settings ? Settings->SandboxNamePrefix : FString();
			return !Prefix.IsEmpty() && Name.StartsWith(Prefix, ESearchCase::IgnoreCase);
		}

		TSharedPtr<FJsonObject> Unavailable(const FString& Reason)
		{
			TSharedPtr<FJsonObject> Result = MakeFail(Reason, TEXT("unavailable"));
			AddSupportKeys(Result, false, Reason);
			return Result;
		}
	}

	FString PackageNameForFile(const FString& AbsolutePath)
	{
		FString PackageName;
		const FString Extension = FPaths::GetExtension(AbsolutePath, /*bIncludeDot*/ true).ToLower();
		if (Extension != TEXT(".uasset") && Extension != TEXT(".umap") && Extension != TEXT(".uexp") && Extension != TEXT(".ubulk"))
		{
			return FString();
		}
		FString Failure;
		if (FPackageName::TryConvertFilenameToLongPackageName(AbsolutePath, PackageName, &Failure))
		{
			return PackageName;
		}
		return FString();
	}

#if WITH_NSAI_EPICTOOLSETS_FILESANDBOX

	namespace
	{
		const TCHAR* UnavailableReason = TEXT("FileSandboxCore module is not loaded. Enable the FileSandbox plugin (pulled in by ToolsetRegistry on UE 5.8) and restart the editor.");

		struct FAccess
		{
			UE::FileSandboxCore::ISandboxManager* Manager = nullptr;
			UE::FileSandboxCore::ISandboxInstance* Instance = nullptr;
		};

		FAccess GetAccess()
		{
			using namespace UE::FileSandboxCore;
			if (!IFileSandboxCoreModule::IsAvailable())
			{
				return {};
			}
			ISandboxManager* Manager = &IFileSandboxCoreModule::Get().GetSandboxManager();
			return { Manager, Manager->GetActiveSandboxInstance() };
		}

		const TCHAR* ActionName(UE::FileSandboxCore::ESandboxFileChange Action)
		{
			using namespace UE::FileSandboxCore;
			switch (Action)
			{
			case ESandboxFileChange::Added: return TEXT("Added");
			case ESandboxFileChange::Removed: return TEXT("Removed");
			case ESandboxFileChange::Edited: return TEXT("Edited");
			default: return TEXT("None");
			}
		}

		const TCHAR* LeaveCodeName(UE::FileSandboxCore::ELeaveSandboxErrorCode Code)
		{
			using namespace UE::FileSandboxCore;
			return Code == ELeaveSandboxErrorCode::Success ? TEXT("Success") : TEXT("Locked");
		}

		const TCHAR* DeleteCodeName(UE::FileSandboxCore::EDeleteSandboxErrorCode Code)
		{
			using namespace UE::FileSandboxCore;
			switch (Code)
			{
			case EDeleteSandboxErrorCode::Success: return TEXT("Success");
			case EDeleteSandboxErrorCode::InvalidName: return TEXT("InvalidName");
			case EDeleteSandboxErrorCode::InvalidDirectory: return TEXT("InvalidDirectory");
			case EDeleteSandboxErrorCode::IOError: return TEXT("IOError");
			case EDeleteSandboxErrorCode::CannotLeaveSandbox: return TEXT("CannotLeaveSandbox");
			default: return TEXT("Unknown");
			}
		}

		const TCHAR* PersistStatusName(UE::FileSandboxCore::EPersistStatus Status)
		{
			using namespace UE::FileSandboxCore;
			switch (Status)
			{
			case EPersistStatus::Success: return TEXT("Success");
			case EPersistStatus::Failure: return TEXT("Failure");
			default: return TEXT("NotAllowed");
			}
		}

		const TCHAR* SuitabilityName(UE::FileSandboxCore::EDirectorySuitability Suitability)
		{
			using namespace UE::FileSandboxCore;
			switch (Suitability)
			{
			case EDirectorySuitability::Suitable: return TEXT("Suitable");
			case EDirectorySuitability::EmptyName: return TEXT("EmptyName");
			case EDirectorySuitability::NameTooLong: return TEXT("NameTooLong");
			case EDirectorySuitability::DuplicateName: return TEXT("DuplicateName");
			case EDirectorySuitability::InvalidPath: return TEXT("InvalidPath");
			case EDirectorySuitability::DirectoryAlreadyExists: return TEXT("DirectoryAlreadyExists");
			default: return TEXT("Unknown");
			}
		}

		FString LockReason(UE::FileSandboxCore::ISandboxManager* Manager)
		{
			using namespace UE::FileSandboxCore;
			ISandboxLock* Lock = Manager ? Manager->GetActiveLock() : nullptr;
			FText Reason;
			if (Lock && !Lock->CanLeaveSandbox(&Reason))
			{
				return Reason.ToString();
			}
			return FString();
		}

		int32 CountChanges(UE::FileSandboxCore::ISandboxInstance* Instance)
		{
			using namespace UE::FileSandboxCore;
			int32 Count = 0;
			if (Instance)
			{
				Instance->EnumerateFileChanges(
					[&Count](const FSandboxedFileChangeInfo&) -> EBreakBehavior { ++Count; return EBreakBehavior::Continue; },
					EFileEnumerationFlags::None);
			}
			return Count;
		}

		/** Collects per-file persist outcomes so a partial persist is reported, not swallowed. */
		class FCollectingPersistFeedback : public UE::FileSandboxCore::IPersistFeedback
		{
		public:
			TArray<FString> Succeeded;
			TArray<TPair<FString, FString>> Failed;

			virtual void StartFile(const TCHAR*) override {}
			virtual void HandleSuccess(const TCHAR* InFilename) override { Succeeded.Add(InFilename); }
			virtual void HandleError_CheckoutNotAllowed(const TCHAR* InFilename) override { Failed.Emplace(InFilename, TEXT("checkout_not_allowed")); }
			virtual void HandleError_Checkout(const TCHAR* InFilename) override { Failed.Emplace(InFilename, TEXT("checkout_failed")); }
			virtual void HandleError_Revert(const TCHAR* InFilename) override { Failed.Emplace(InFilename, TEXT("revert_failed")); }
			virtual void HandleError_MarkForAdd(const TCHAR* InFilename) override { Failed.Emplace(InFilename, TEXT("mark_for_add_failed")); }
			virtual void HandleError_DeleteSCC(const TCHAR* InFilename) override { Failed.Emplace(InFilename, TEXT("source_control_delete_failed")); }
			virtual void HandleError_MakeWritable(const TCHAR* InFilename) override { Failed.Emplace(InFilename, TEXT("make_writable_failed")); }
			virtual void HandleError_MoveFile(const TCHAR* InToFilename, const TCHAR* InFromFilename) override
			{
				Failed.Emplace(InToFilename, FString::Printf(TEXT("move_failed from %s"), InFromFilename));
			}
			virtual void HandleError_DeleteFile(const TCHAR* InFilename) override { Failed.Emplace(InFilename, TEXT("delete_failed")); }
		};
	}

	bool IsAvailable(FString* OutReason)
	{
		using namespace UE::FileSandboxCore;
		const bool bAvailable = IFileSandboxCoreModule::IsAvailable();
		if (OutReason)
		{
			*OutReason = bAvailable ? FString() : FString(UnavailableReason);
		}
		return bAvailable;
	}

	TSharedPtr<FJsonObject> Status()
	{
		using namespace UE::FileSandboxCore;
		TSharedPtr<FJsonObject> Result = MakeOk();
		FString Reason;
		const bool bAvailable = IsAvailable(&Reason);
		AddSupportKeys(Result, bAvailable, Reason);
		Result->SetBoolField(TEXT("active"), false);
		Result->SetStringField(TEXT("name"), FString());
		Result->SetStringField(TEXT("description"), FString());
		Result->SetStringField(TEXT("root_directory"), FString());
		Result->SetStringField(TEXT("base_directory"), bAvailable ? FPaths::ConvertRelativePathToFull(GetBaseSandboxDirectory()) : FString());
		Result->SetNumberField(TEXT("change_count"), 0);
		Result->SetBoolField(TEXT("can_leave"), true);
		Result->SetStringField(TEXT("lock_reason"), FString());
		Result->SetBoolField(TEXT("neostack"), false);
		Result->SetStringField(TEXT("scope"), TEXT("content mount points only (/Game, /Engine, /<Plugin>); Config, Source and Saved are not sandboxed"));
		if (!bAvailable)
		{
			return Result;
		}
		const FAccess Access = GetAccess();
		if (Access.Instance)
		{
			const FFileSandboxCore_SandboxMetaData& Meta = Access.Instance->GetInitialMetaData();
			Result->SetBoolField(TEXT("active"), true);
			Result->SetStringField(TEXT("name"), Meta.Name);
			Result->SetStringField(TEXT("description"), Meta.Description);
			Result->SetStringField(TEXT("root_directory"), FPaths::ConvertRelativePathToFull(Access.Instance->GetRootDirectory()));
			Result->SetNumberField(TEXT("change_count"), CountChanges(Access.Instance));
			Result->SetBoolField(TEXT("can_leave"), Access.Manager->CanLeaveSandbox());
			Result->SetStringField(TEXT("lock_reason"), LockReason(Access.Manager));
			Result->SetBoolField(TEXT("neostack"), IsNeoStackName(Meta.Name));
		}
		return Result;
	}

	TSharedPtr<FJsonObject> Enter(const FString& InName, const FEnterOptions& Options)
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		FString Name = InName;
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty())
		{
			return MakeFail(TEXT("sandbox_enter(name) requires a non-empty sandbox name."), TEXT("invalid_name"));
		}
		const FAccess Access = GetAccess();
		ISandboxManager* Manager = Access.Manager;
		TSharedPtr<FJsonObject> Result = MakeOk();
		Result->SetStringField(TEXT("name"), Name);

		if (Access.Instance)
		{
			const FString ActiveName = Access.Instance->GetInitialMetaData().Name;
			if (ActiveName == Name)
			{
				// FGlobalSandbox::Enter: same name is a no-op.
				Result->SetBoolField(TEXT("already_active"), true);
				Result->SetBoolField(TEXT("created"), false);
				Result->SetBoolField(TEXT("resumed"), false);
				Result->SetStringField(TEXT("root_directory"), FPaths::ConvertRelativePathToFull(Access.Instance->GetRootDirectory()));
				return Result;
			}
			if (!Options.bLeaveActive)
			{
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(
					TEXT("Sandbox '%s' is already active. Call sandbox_leave() first or pass {leave_active=true}."), *ActiveName),
					TEXT("another_sandbox_active"));
				Fail->SetStringField(TEXT("active_name"), ActiveName);
				return Fail;
			}
			const FLeaveSandboxResult LeaveResult = Manager->LeaveSandbox();
			if (LeaveResult.ErrorCode != ELeaveSandboxErrorCode::Success)
			{
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(
					TEXT("Failed to leave active sandbox '%s' before entering '%s': %s"), *ActiveName, *Name, *LockReason(Manager)),
					TEXT("locked"));
				Fail->SetStringField(TEXT("active_name"), ActiveName);
				Fail->SetStringField(TEXT("lock_reason"), LockReason(Manager));
				return Fail;
			}
			Result->SetStringField(TEXT("previous_name"), ActiveName);
		}

		const FString BaseDirectory = GetBaseSandboxDirectory();
		const bool bExists = FindSandboxByName(Name, BaseDirectory).IsSet();
		if (bExists)
		{
			const FLoadSandboxResult LoadResult = Manager->LoadNamedSandbox(FLoadSandboxByNameArgs(Name, BaseDirectory));
			if (!LoadResult.HasValue())
			{
				const FString ReasonText = LexToString(LoadResult.GetError().Reason);
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(TEXT("Failed to resume sandbox '%s': %s"), *Name, *ReasonText), TEXT("load_failed"));
				Fail->SetStringField(TEXT("reason"), ReasonText);
				return Fail;
			}
			Result->SetBoolField(TEXT("resumed"), true);
			Result->SetBoolField(TEXT("created"), false);
		}
		else
		{
			FText SuitabilityReason;
			const EDirectorySuitability Suitability = DetermineDirectorySuitability(Name, BaseDirectory, &SuitabilityReason);
			if (Suitability != EDirectorySuitability::Suitable)
			{
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(
					TEXT("'%s' is not a valid sandbox name: %s"), *Name,
					*FormatDirectorySuitabilityAsReason(Suitability, Name, BaseDirectory).ToString()),
					TEXT("invalid_name"));
				Fail->SetStringField(TEXT("reason"), SuitabilityName(Suitability));
				return Fail;
			}
			const FNewSandboxResult CreateResult = Manager->CreateNewSandbox(FNewSandboxArgs(Name, Options.Description));
			if (!CreateResult.HasValue())
			{
				const FString ReasonText = LexToString(CreateResult.GetError().Reason);
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(TEXT("Failed to create sandbox '%s': %s"), *Name, *ReasonText), TEXT("create_failed"));
				Fail->SetStringField(TEXT("reason"), ReasonText);
				return Fail;
			}
			Result->SetBoolField(TEXT("created"), true);
			Result->SetBoolField(TEXT("resumed"), false);
		}
		Result->SetBoolField(TEXT("already_active"), false);
		if (ISandboxInstance* Instance = Manager->GetActiveSandboxInstance())
		{
			Result->SetStringField(TEXT("root_directory"), FPaths::ConvertRelativePathToFull(Instance->GetRootDirectory()));
		}
		Result->SetBoolField(TEXT("neostack"), IsNeoStackName(Name));
		return Result;
	}

	TSharedPtr<FJsonObject> Leave()
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		const FAccess Access = GetAccess();
		TSharedPtr<FJsonObject> Result = MakeOk();
		if (!Access.Instance)
		{
			Result->SetBoolField(TEXT("was_active"), false);
			return Result;
		}
		const FString Name = Access.Instance->GetInitialMetaData().Name;
		Result->SetBoolField(TEXT("was_active"), true);
		Result->SetStringField(TEXT("name"), Name);
		const FLeaveSandboxResult LeaveResult = Access.Manager->LeaveSandbox();
		if (LeaveResult.ErrorCode != ELeaveSandboxErrorCode::Success)
		{
			const FString Lock = LockReason(Access.Manager);
			TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(TEXT("Sandbox '%s' is locked and cannot be left: %s"), *Name, *Lock), TEXT("locked"));
			Fail->SetBoolField(TEXT("was_active"), true);
			Fail->SetStringField(TEXT("name"), Name);
			Fail->SetStringField(TEXT("lock_reason"), Lock);
			Fail->SetStringField(TEXT("reason"), LeaveCodeName(LeaveResult.ErrorCode));
			return Fail;
		}
		return Result;
	}

	TSharedPtr<FJsonObject> Changes(bool bTimestamps)
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		const FAccess Access = GetAccess();
		if (!Access.Instance)
		{
			return MakeFail(TEXT("No sandbox is active. Call sandbox_enter(name) first."), TEXT("no_active_sandbox"));
		}
		TSharedPtr<FJsonObject> Result = MakeOk();
		Result->SetStringField(TEXT("name"), Access.Instance->GetInitialMetaData().Name);
		TArray<TSharedPtr<FJsonValue>> ChangesJson;
		Access.Instance->EnumerateFileChanges(
			[&ChangesJson, bTimestamps](const FSandboxedFileChangeInfo& Info) -> EBreakBehavior
			{
				TSharedPtr<FJsonObject> Change = MakeShared<FJsonObject>();
				Change->SetStringField(TEXT("path"), FPaths::ConvertRelativePathToFull(Info.Path));
				Change->SetStringField(TEXT("action"), ActionName(Info.Action));
				const FString PackageName = PackageNameForFile(Info.Path);
				if (!PackageName.IsEmpty())
				{
					Change->SetStringField(TEXT("package"), PackageName);
				}
				if (bTimestamps && Info.Timestamp != FDateTime::MinValue())
				{
					Change->SetStringField(TEXT("timestamp"), Info.Timestamp.ToIso8601());
				}
				ChangesJson.Add(MakeShared<FJsonValueObject>(Change));
				return EBreakBehavior::Continue;
			},
			bTimestamps ? EFileEnumerationFlags::All : EFileEnumerationFlags::None);
		Result->SetNumberField(TEXT("count"), ChangesJson.Num());
		Result->SetArrayField(TEXT("changes"), MoveTemp(ChangesJson));
		return Result;
	}

	TSharedPtr<FJsonObject> Persist(const TArray<FString>& InFiles, bool bMakeWritable)
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		const FAccess Access = GetAccess();
		if (!Access.Instance)
		{
			return MakeFail(TEXT("No sandbox is active; nothing to persist."), TEXT("no_active_sandbox"));
		}
		TArray<FString> Files;
		for (const FString& File : InFiles)
		{
			if (!File.IsEmpty())
			{
				Files.Add(FPaths::ConvertRelativePathToFull(File));
			}
		}
		// FSandboxPlatformFile::PersistSandbox only walks InParams.Files
		// (SandboxPlatformFile.cpp:782), so an empty list persists nothing. Epic's
		// persist-all gathers the changed files first (ISandboxInstance::PersistAll,
		// ISandboxInstance.cpp:14-19; FGlobalSandbox::Persist, SandboxLibrary.cpp:141-160).
		// Do the same but keep the per-file feedback by passing the gathered list.
		const bool bPersistAll = Files.IsEmpty();
		if (bPersistAll)
		{
			Files = Access.Instance->GatherChangedFiles(EFileChangeGatherFlags::None).NonSandboxPaths;
			if (Files.IsEmpty())
			{
				TSharedPtr<FJsonObject> Fail = MakeFail(TEXT("The active sandbox has no changes to persist."), TEXT("no_changes"));
				Fail->SetStringField(TEXT("name"), Access.Instance->GetInitialMetaData().Name);
				Fail->SetBoolField(TEXT("persisted_all"), true);
				Fail->SetArrayField(TEXT("persisted"), {});
				Fail->SetArrayField(TEXT("failed"), {});
				return Fail;
			}
		}
		FCollectingPersistFeedback Feedback;
		FPersistArgs Args;
		Args.Files = Files;
		Args.bShouldMakeWritableIfNoSourceControl = bMakeWritable;
		Args.Feedback = &Feedback;
		const FPersistResult PersistResult = Access.Instance->PersistSandbox(Args);

		TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		const bool bSuccess = PersistResult.PersistStatus == EPersistStatus::Success;
		Result->SetBoolField(TEXT("ok"), bSuccess);
		Result->SetStringField(TEXT("name"), Access.Instance->GetInitialMetaData().Name);
		Result->SetStringField(TEXT("status"), PersistStatusName(PersistResult.PersistStatus));
		Result->SetBoolField(TEXT("persisted_all"), bPersistAll);
		Result->SetNumberField(TEXT("requested"), Files.Num());
		TArray<TSharedPtr<FJsonValue>> Persisted;
		for (const FString& Path : Feedback.Succeeded)
		{
			Persisted.Add(MakeShared<FJsonValueString>(FPaths::ConvertRelativePathToFull(Path)));
		}
		Result->SetArrayField(TEXT("persisted"), MoveTemp(Persisted));
		TArray<TSharedPtr<FJsonValue>> Failed;
		for (const TPair<FString, FString>& Pair : Feedback.Failed)
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("path"), FPaths::ConvertRelativePathToFull(Pair.Key));
			Entry->SetStringField(TEXT("error"), Pair.Value);
			Failed.Add(MakeShared<FJsonValueObject>(Entry));
		}
		Result->SetArrayField(TEXT("failed"), MoveTemp(Failed));
		if (!bSuccess)
		{
			Result->SetStringField(TEXT("code"), PersistResult.PersistStatus == EPersistStatus::NotAllowed ? TEXT("not_allowed") : TEXT("partial_failure"));
			Result->SetStringField(TEXT("error"), FString::Printf(
				TEXT("Persist finished with status %s: %d file(s) persisted, %d failed. Files that failed stay in the sandbox."),
				PersistStatusName(PersistResult.PersistStatus), Feedback.Succeeded.Num(), Feedback.Failed.Num()));
		}
		return Result;
	}

	TSharedPtr<FJsonObject> Discard(const TArray<FString>& InFiles, bool bExplicitFiles)
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		if (bExplicitFiles && InFiles.IsEmpty())
		{
			// FGlobalSandbox::DiscardFiles refuses an empty list so nobody discards everything by accident.
			return MakeFail(TEXT("sandbox_discard({files={}}) was given an empty file list; call sandbox_discard() without files to discard everything."), TEXT("empty_file_list"));
		}
		const FAccess Access = GetAccess();
		if (!Access.Instance)
		{
			return MakeFail(TEXT("No sandbox is active; nothing to discard."), TEXT("no_active_sandbox"));
		}
		TSharedPtr<FJsonObject> Result = MakeOk();
		Result->SetStringField(TEXT("name"), Access.Instance->GetInitialMetaData().Name);
		FRevertResult RevertResult;
		if (InFiles.IsEmpty())
		{
			RevertResult = Access.Instance->RevertAll();
			Result->SetBoolField(TEXT("discarded_all"), true);
		}
		else
		{
			TArray<FString> Files;
			for (const FString& File : InFiles)
			{
				Files.Add(FPaths::ConvertRelativePathToFull(File));
			}
			// UE_EXPERIMENTAL(5.8): per-file revert does not yet cover every case (UE-368478).
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			RevertResult = Access.Instance->RevertSpecified(Files);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			Result->SetBoolField(TEXT("discarded_all"), false);
			Result->SetBoolField(TEXT("best_effort"), true);
			TArray<TSharedPtr<FJsonValue>> Discarded;
			for (const FString& File : Files)
			{
				Discarded.Add(MakeShared<FJsonValueString>(File));
			}
			Result->SetArrayField(TEXT("discarded"), MoveTemp(Discarded));
		}
		Result->SetNumberField(TEXT("packages_hot_reloaded"), RevertResult.PackagesPendingHotReload.Num());
		Result->SetNumberField(TEXT("packages_purged"), RevertResult.PackagesPendingPurge.Num());
		Result->SetNumberField(TEXT("remaining_changes"), CountChanges(Access.Manager->GetActiveSandboxInstance()));
		return Result;
	}

	TSharedPtr<FJsonObject> List()
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		const FAccess Access = GetAccess();
		const FString ActiveName = Access.Instance ? Access.Instance->GetInitialMetaData().Name : FString();
		const FString BaseDirectory = GetBaseSandboxDirectory();
		TSharedPtr<FJsonObject> Result = MakeOk();
		Result->SetStringField(TEXT("base_directory"), FPaths::ConvertRelativePathToFull(BaseDirectory));
		TArray<TSharedPtr<FJsonValue>> Sandboxes;
		ForEachSandbox(
			[&Sandboxes, &ActiveName](const FString& Directory) -> EBreakBehavior
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				const TOptional<FFileSandboxCore_SandboxMetaData> Meta = LoadMetaData(Directory);
				const TOptional<FString> Name = GetSandboxName(Directory);
				const FString ResolvedName = Meta.IsSet() ? Meta->Name : (Name.IsSet() ? Name.GetValue() : FPaths::GetCleanFilename(Directory));
				Entry->SetStringField(TEXT("name"), ResolvedName);
				Entry->SetStringField(TEXT("directory"), FPaths::ConvertRelativePathToFull(Directory));
				Entry->SetStringField(TEXT("description"), Meta.IsSet() ? Meta->Description : FString());
				const FDateTime Modified = GetLastModified(Directory);
				Entry->SetStringField(TEXT("last_modified"), Modified == FDateTime::MinValue() ? FString() : Modified.ToIso8601());
				Entry->SetBoolField(TEXT("active"), !ActiveName.IsEmpty() && ActiveName == ResolvedName);
				Entry->SetBoolField(TEXT("neostack"), IsNeoStackName(ResolvedName));
				Sandboxes.Add(MakeShared<FJsonValueObject>(Entry));
				return EBreakBehavior::Continue;
			},
			BaseDirectory);
		Result->SetNumberField(TEXT("count"), Sandboxes.Num());
		Result->SetArrayField(TEXT("sandboxes"), MoveTemp(Sandboxes));
		Result->SetStringField(TEXT("active_name"), ActiveName);
		return Result;
	}

	TSharedPtr<FJsonObject> Delete(const FString& InName, bool bForce)
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		FString Name = InName;
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty())
		{
			return MakeFail(TEXT("sandbox_delete(name) requires a sandbox name."), TEXT("invalid_name"));
		}
		const FAccess Access = GetAccess();
		TSharedPtr<FJsonObject> Result = MakeOk();
		Result->SetStringField(TEXT("name"), Name);
		if (Access.Instance && Access.Instance->GetInitialMetaData().Name == Name)
		{
			if (!bForce)
			{
				return MakeFail(FString::Printf(TEXT("Sandbox '%s' is active. Call sandbox_leave() first or pass {force=true}."), *Name), TEXT("sandbox_active"));
			}
			const FLeaveSandboxResult LeaveResult = Access.Manager->LeaveSandbox();
			if (LeaveResult.ErrorCode != ELeaveSandboxErrorCode::Success)
			{
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(TEXT("Sandbox '%s' is locked and cannot be left: %s"), *Name, *LockReason(Access.Manager)), TEXT("locked"));
				Fail->SetStringField(TEXT("lock_reason"), LockReason(Access.Manager));
				return Fail;
			}
			Result->SetBoolField(TEXT("left_active"), true);
		}
		const FDeleteSandboxResult DeleteResult = Access.Manager->DeleteNamedSandbox(FDeleteSandboxByNameArgs(Name));
		if (!DeleteResult.IsSuccess())
		{
			TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(TEXT("Failed to delete sandbox '%s': %s"), *Name, DeleteCodeName(DeleteResult.ErrorCode)), TEXT("delete_failed"));
			Fail->SetStringField(TEXT("reason"), DeleteCodeName(DeleteResult.ErrorCode));
			return Fail;
		}
		Result->SetBoolField(TEXT("deleted"), true);
		return Result;
	}

	// ─── Preflight (mirrors the refusal/no-op branches above, mutates nothing) ───

	TSharedPtr<FJsonObject> PreflightEnter(const FString& InName, const FEnterOptions& Options)
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		FString Name = InName;
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty())
		{
			return MakeFail(TEXT("sandbox_enter(name) requires a non-empty sandbox name."), TEXT("invalid_name"));
		}
		const FAccess Access = GetAccess();
		if (Access.Instance)
		{
			const FString ActiveName = Access.Instance->GetInitialMetaData().Name;
			if (ActiveName == Name)
			{
				TSharedPtr<FJsonObject> Result = MakeOk();
				Result->SetStringField(TEXT("name"), Name);
				Result->SetBoolField(TEXT("already_active"), true);
				Result->SetBoolField(TEXT("created"), false);
				Result->SetBoolField(TEXT("resumed"), false);
				Result->SetStringField(TEXT("root_directory"), FPaths::ConvertRelativePathToFull(Access.Instance->GetRootDirectory()));
				return Result;
			}
			if (!Options.bLeaveActive)
			{
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(
					TEXT("Sandbox '%s' is already active. Call sandbox_leave() first or pass {leave_active=true}."), *ActiveName),
					TEXT("another_sandbox_active"));
				Fail->SetStringField(TEXT("active_name"), ActiveName);
				return Fail;
			}
			// leave_active with a different sandbox: the leave itself mutates; isolate.
			return nullptr;
		}
		const FString BaseDirectory = GetBaseSandboxDirectory();
		if (!FindSandboxByName(Name, BaseDirectory).IsSet())
		{
			FText SuitabilityReason;
			const EDirectorySuitability Suitability = DetermineDirectorySuitability(Name, BaseDirectory, &SuitabilityReason);
			if (Suitability != EDirectorySuitability::Suitable)
			{
				TSharedPtr<FJsonObject> Fail = MakeFail(FString::Printf(
					TEXT("'%s' is not a valid sandbox name: %s"), *Name,
					*FormatDirectorySuitabilityAsReason(Suitability, Name, BaseDirectory).ToString()),
					TEXT("invalid_name"));
				Fail->SetStringField(TEXT("reason"), SuitabilityName(Suitability));
				return Fail;
			}
		}
		return nullptr;
	}

	TSharedPtr<FJsonObject> PreflightLeave()
	{
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		if (!GetAccess().Instance)
		{
			TSharedPtr<FJsonObject> Result = MakeOk();
			Result->SetBoolField(TEXT("was_active"), false);
			return Result;
		}
		return nullptr;
	}

	TSharedPtr<FJsonObject> PreflightPersist(const TArray<FString>& InFiles)
	{
		using namespace UE::FileSandboxCore;
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		const FAccess Access = GetAccess();
		if (!Access.Instance)
		{
			return MakeFail(TEXT("No sandbox is active; nothing to persist."), TEXT("no_active_sandbox"));
		}
		bool bAnyFile = false;
		for (const FString& File : InFiles)
		{
			bAnyFile = bAnyFile || !File.IsEmpty();
		}
		if (!bAnyFile && !Access.Instance->GatherChangedFiles(EFileChangeGatherFlags::None).HasChanges())
		{
			TSharedPtr<FJsonObject> Fail = MakeFail(TEXT("The active sandbox has no changes to persist."), TEXT("no_changes"));
			Fail->SetStringField(TEXT("name"), Access.Instance->GetInitialMetaData().Name);
			Fail->SetBoolField(TEXT("persisted_all"), true);
			Fail->SetArrayField(TEXT("persisted"), {});
			Fail->SetArrayField(TEXT("failed"), {});
			return Fail;
		}
		return nullptr;
	}

	TSharedPtr<FJsonObject> PreflightDiscard(const TArray<FString>& InFiles, bool bExplicitFiles)
	{
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		if (bExplicitFiles && InFiles.IsEmpty())
		{
			return MakeFail(TEXT("sandbox_discard({files={}}) was given an empty file list; call sandbox_discard() without files to discard everything."), TEXT("empty_file_list"));
		}
		if (!GetAccess().Instance)
		{
			return MakeFail(TEXT("No sandbox is active; nothing to discard."), TEXT("no_active_sandbox"));
		}
		return nullptr;
	}

	TSharedPtr<FJsonObject> PreflightDelete(const FString& InName, bool bForce)
	{
		FString Reason;
		if (!IsAvailable(&Reason))
		{
			return Unavailable(Reason);
		}
		FString Name = InName;
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty())
		{
			return MakeFail(TEXT("sandbox_delete(name) requires a sandbox name."), TEXT("invalid_name"));
		}
		const FAccess Access = GetAccess();
		if (Access.Instance && Access.Instance->GetInitialMetaData().Name == Name && !bForce)
		{
			return MakeFail(FString::Printf(TEXT("Sandbox '%s' is active. Call sandbox_leave() first or pass {force=true}."), *Name), TEXT("sandbox_active"));
		}
		return nullptr;
	}

#else // !WITH_NSAI_EPICTOOLSETS_FILESANDBOX

	namespace
	{
		const TCHAR* CompiledOutReason = TEXT("FileSandbox plugin not available at build time or engine < 5.8; sandbox verbs are stubs in this build.");
	}

	bool IsAvailable(FString* OutReason)
	{
		if (OutReason)
		{
			*OutReason = CompiledOutReason;
		}
		return false;
	}

	TSharedPtr<FJsonObject> Status()
	{
		TSharedPtr<FJsonObject> Result = MakeOk();
		AddSupportKeys(Result, false, CompiledOutReason);
		Result->SetBoolField(TEXT("active"), false);
		Result->SetStringField(TEXT("name"), FString());
		Result->SetNumberField(TEXT("change_count"), 0);
		Result->SetBoolField(TEXT("can_leave"), true);
		Result->SetStringField(TEXT("lock_reason"), FString());
		Result->SetStringField(TEXT("error"), CompiledOutReason);
		return Result;
	}

	TSharedPtr<FJsonObject> Enter(const FString&, const FEnterOptions&) { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> Leave() { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> Changes(bool) { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> Persist(const TArray<FString>&, bool) { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> Discard(const TArray<FString>&, bool) { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> List() { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> Delete(const FString&, bool) { return Unavailable(CompiledOutReason); }

	// Preflight always answers in the stub build: nothing to isolate.
	TSharedPtr<FJsonObject> PreflightEnter(const FString&, const FEnterOptions&) { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> PreflightLeave() { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> PreflightPersist(const TArray<FString>&) { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> PreflightDiscard(const TArray<FString>&, bool) { return Unavailable(CompiledOutReason); }
	TSharedPtr<FJsonObject> PreflightDelete(const FString&, bool) { return Unavailable(CompiledOutReason); }

#endif // WITH_NSAI_EPICTOOLSETS_FILESANDBOX
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION

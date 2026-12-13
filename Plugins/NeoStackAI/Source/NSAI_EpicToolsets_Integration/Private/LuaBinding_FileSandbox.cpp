// Copyright 2026 Betide Studio. All Rights Reserved.
//
// sandbox_* globals over NSAIFileSandbox (FileSandboxCore). Enter/discard/leave/
// delete hot-reload or purge packages (ISandboxManager.h:76-86,
// SandboxInstance.cpp:223-229), which must not happen while the Lua segment's
// editor transaction is open, so those verbs run through
// FNeoLuaState::RunIsolatedTransaction (checkpoint earlier work, run, reopen a
// fresh rollback window). The checkpoint is irreversible, so every refusal and
// no-op is answered by NSAIFileSandbox::Preflight* first and only calls that
// will actually mutate are isolated. Status/changes/list are plain reads.

#include "EpicToolsetsExtensionBinding.h"

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "EpicToolsetsIsolatedTransaction.h"
#include "EpicToolsetsLuaJson.h"
#include "NeoStackFileSandbox.h"

#include "Lua/LuaStr.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace FileSandboxBindingPrivate
{
	sol::object PushResult(sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb, const TSharedPtr<FJsonObject>& Result)
	{
		using namespace NSAIEpicToolsetsLua;
		bool bOk = false;
		Result->TryGetBoolField(TEXT("ok"), bOk);
		if (bOk)
		{
			Session.Log(FString::Printf(TEXT("[OK] %s"), Verb));
		}
		else
		{
			FString Error;
			Result->TryGetStringField(TEXT("error"), Error);
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		}
		return JsonToLua(Lua, Result);
	}

	bool CheckKnownKeys(const TSharedPtr<FJsonObject>& Opts, std::initializer_list<const TCHAR*> Known, FString& OutBadKey)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Opts->Values)
		{
			bool bKnown = false;
			for (const TCHAR* Key : Known)
			{
				if (Pair.Key.Equals(Key, ESearchCase::IgnoreCase))
				{
					bKnown = true;
					break;
				}
			}
			if (!bKnown)
			{
				OutBadKey = Pair.Key;
				return false;
			}
		}
		return true;
	}

}

namespace NSAIEpicToolsetsExtension
{
	static TArray<FLuaFunctionDoc> FileSandboxDocs = {
		{ TEXT("sandbox_status()"),
		  TEXT("Read-only FileSandbox state: {ok, available, plugin_enabled, engine_version, reason, active, name, description, root_directory, base_directory, change_count, can_leave, lock_reason, neostack, scope}. available=false (never a missing global) when the FileSandbox plugin or engine support is absent. Only content mount points (/Game, /Engine, /<Plugin>) are sandboxed; Config, Source and Saved are not."),
		  TEXT("table") },
		{ TEXT("sandbox_enter(name, opts?)"),
		  TEXT("Create or resume a named FileSandbox (same semantics as Epic's FGlobalSandbox::Enter: existing name resumes, otherwise creates). opts={description=, leave_active=false}. Refuses when a different sandbox is active unless leave_active=true. Resuming hot-reloads open assets, so the call runs in an isolated transaction scope. Returns {ok, name, created, resumed, already_active, previous_name?, root_directory}."),
		  TEXT("table") },
		{ TEXT("sandbox_changes(opts?)"),
		  TEXT("List the active sandbox's effective file changes: {ok, name, count, changes=[{path, package?, action='Added'|'Removed'|'Edited', timestamp?}]}. opts={timestamps=true}."),
		  TEXT("table") },
		{ TEXT("sandbox_persist(opts?)"),
		  TEXT("Apply sandbox changes to the real files. opts={files={...}, make_writable=false}; no files (or files={}) gathers every changed file and persists all of them, refusing with code 'no_changes' when the sandbox is clean. Returns {ok, status='Success'|'Failure'|'NotAllowed', persisted_all, requested, persisted=[...], failed=[{path, error}]}; a partial persist is ok=false with code 'partial_failure'. Refusals never checkpoint the segment transaction."),
		  TEXT("table") },
		{ TEXT("sandbox_discard(opts?)"),
		  TEXT("Revert sandbox changes. No files: RevertAll (engine purges/hot-reloads affected packages). opts={files={...}} reverts only those (UE 5.8 experimental, best effort); an explicit empty files list is refused. The sandbox stays active; call sandbox_leave() to exit. Returns {ok, discarded_all|discarded, packages_hot_reloaded, packages_purged, remaining_changes}."),
		  TEXT("table") },
		{ TEXT("sandbox_leave()"),
		  TEXT("Leave the active sandbox without deleting it (files stay under Intermediate/Sandboxes/<name>). Returns {ok, was_active, name?}; a locked sandbox returns ok=false with code 'locked' and lock_reason."),
		  TEXT("table") },
		{ TEXT("sandbox_list()"),
		  TEXT("List sandboxes on disk: {ok, base_directory, active_name, count, sandboxes=[{name, directory, description, last_modified, active, neostack}]}."),
		  TEXT("table") },
		{ TEXT("sandbox_delete(name, opts?)"),
		  TEXT("Delete a sandbox directory. Refuses the active sandbox unless opts={force=true} (leaves it first). Returns {ok, name, deleted, left_active?} or {ok=false, code, reason}."),
		  TEXT("table") },
	};

	const TArray<FLuaFunctionDoc>& GetFileSandboxLuaDocs()
	{
		return FileSandboxDocs;
	}

	void BindFileSandboxLua(sol::state& Lua, FLuaSessionData& Session)
	{
		using namespace FileSandboxBindingPrivate;
		using namespace NSAIEpicToolsetsLua;
		Lua.set_function("sandbox_status", [&Session](sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			return PushResult(L, Session, TEXT("sandbox_status"), NSAIFileSandbox::Status());
		});

		Lua.set_function("sandbox_enter", [&Session](sol::optional<std::string> NameOpt, sol::optional<sol::object> OptsObj, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			const FString Name = NeoLuaStr::ToFStringOpt(NameOpt);
			if (Name.IsEmpty())
			{
				return PushResult(L, Session, TEXT("sandbox_enter"), MakeErrorJson(TEXT("sandbox_enter(name, opts?) requires a sandbox name string."), TEXT("invalid_name")));
			}
			const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
			FString BadKey;
			if (!CheckKnownKeys(Opts, { TEXT("description"), TEXT("leave_active") }, BadKey))
			{
				return PushResult(L, Session, TEXT("sandbox_enter"), MakeErrorJson(FString::Printf(TEXT("Unknown sandbox_enter key '%s'. Known: description, leave_active."), *BadKey), TEXT("unknown_key")));
			}
			NSAIFileSandbox::FEnterOptions Options;
			Opts->TryGetStringField(TEXT("description"), Options.Description);
			Opts->TryGetBoolField(TEXT("leave_active"), Options.bLeaveActive);
			// Refusals (unavailable, another_sandbox_active, invalid_name) and the
			// same-name no-op never pay for the isolation checkpoint.
			if (const TSharedPtr<FJsonObject> Preflight = NSAIFileSandbox::PreflightEnter(Name, Options))
			{
				return PushResult(L, Session, TEXT("sandbox_enter"), Preflight);
			}
			const TSharedPtr<FJsonObject> Result = RunIsolated(L.lua_state(), TEXT("FileSandbox enter"),
				[&Name, &Options]() { return NSAIFileSandbox::Enter(Name, Options); });
			return PushResult(L, Session, TEXT("sandbox_enter"), Result);
		});

		Lua.set_function("sandbox_changes", [&Session](sol::optional<sol::object> OptsObj, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
			FString BadKey;
			if (!CheckKnownKeys(Opts, { TEXT("timestamps") }, BadKey))
			{
				return PushResult(L, Session, TEXT("sandbox_changes"), MakeErrorJson(FString::Printf(TEXT("Unknown sandbox_changes key '%s'. Known: timestamps."), *BadKey), TEXT("unknown_key")));
			}
			bool bTimestamps = true;
			Opts->TryGetBoolField(TEXT("timestamps"), bTimestamps);
			return PushResult(L, Session, TEXT("sandbox_changes"), NSAIFileSandbox::Changes(bTimestamps));
		});

		Lua.set_function("sandbox_persist", [&Session](sol::optional<sol::object> OptsObj, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
			FString BadKey;
			if (!CheckKnownKeys(Opts, { TEXT("files"), TEXT("make_writable") }, BadKey))
			{
				return PushResult(L, Session, TEXT("sandbox_persist"), MakeErrorJson(FString::Printf(TEXT("Unknown sandbox_persist key '%s'. Known: files, make_writable."), *BadKey), TEXT("unknown_key")));
			}
			// An empty Lua table arrives as an empty JSON object (LuaToJson), so accept it as an empty list.
			if (Opts->HasField(TEXT("files")) && !IsArrayOrEmptyTable(Opts, TEXT("files")))
			{
				return PushResult(L, Session, TEXT("sandbox_persist"), MakeErrorJson(TEXT("files must be an array of absolute file paths."), TEXT("invalid_value")));
			}
			const TArray<FString> Files = ReadStringArray(Opts, TEXT("files"));
			bool bMakeWritable = false;
			Opts->TryGetBoolField(TEXT("make_writable"), bMakeWritable);
			if (const TSharedPtr<FJsonObject> Preflight = NSAIFileSandbox::PreflightPersist(Files))
			{
				return PushResult(L, Session, TEXT("sandbox_persist"), Preflight);
			}
			const TSharedPtr<FJsonObject> Result = RunIsolated(L.lua_state(), TEXT("FileSandbox persist"),
				[&Files, bMakeWritable]() { return NSAIFileSandbox::Persist(Files, bMakeWritable); });
			return PushResult(L, Session, TEXT("sandbox_persist"), Result);
		});

		Lua.set_function("sandbox_discard", [&Session](sol::optional<sol::object> OptsObj, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
			FString BadKey;
			if (!CheckKnownKeys(Opts, { TEXT("files") }, BadKey))
			{
				return PushResult(L, Session, TEXT("sandbox_discard"), MakeErrorJson(FString::Printf(TEXT("Unknown sandbox_discard key '%s'. Known: files."), *BadKey), TEXT("unknown_key")));
			}
			const bool bExplicitFiles = Opts->HasField(TEXT("files"));
			// `files = {}` must reach the empty_file_list refusal, not be rejected as a non-array.
			if (bExplicitFiles && !IsArrayOrEmptyTable(Opts, TEXT("files")))
			{
				return PushResult(L, Session, TEXT("sandbox_discard"), MakeErrorJson(TEXT("files must be an array of absolute file paths."), TEXT("invalid_value")));
			}
			const TArray<FString> Files = ReadStringArray(Opts, TEXT("files"));
			if (const TSharedPtr<FJsonObject> Preflight = NSAIFileSandbox::PreflightDiscard(Files, bExplicitFiles))
			{
				return PushResult(L, Session, TEXT("sandbox_discard"), Preflight);
			}
			const TSharedPtr<FJsonObject> Result = RunIsolated(L.lua_state(), TEXT("FileSandbox discard"),
				[&Files, bExplicitFiles]() { return NSAIFileSandbox::Discard(Files, bExplicitFiles); });
			return PushResult(L, Session, TEXT("sandbox_discard"), Result);
		});

		Lua.set_function("sandbox_leave", [&Session](sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			// No active sandbox is a no-op ({ok, was_active=false}); do not checkpoint for it.
			if (const TSharedPtr<FJsonObject> Preflight = NSAIFileSandbox::PreflightLeave())
			{
				return PushResult(L, Session, TEXT("sandbox_leave"), Preflight);
			}
			const TSharedPtr<FJsonObject> Result = RunIsolated(L.lua_state(), TEXT("FileSandbox leave"),
				[]() { return NSAIFileSandbox::Leave(); });
			return PushResult(L, Session, TEXT("sandbox_leave"), Result);
		});

		Lua.set_function("sandbox_list", [&Session](sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			return PushResult(L, Session, TEXT("sandbox_list"), NSAIFileSandbox::List());
		});

		Lua.set_function("sandbox_delete", [&Session](sol::optional<std::string> NameOpt, sol::optional<sol::object> OptsObj, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			const FString Name = NeoLuaStr::ToFStringOpt(NameOpt);
			if (Name.IsEmpty())
			{
				return PushResult(L, Session, TEXT("sandbox_delete"), MakeErrorJson(TEXT("sandbox_delete(name, opts?) requires a sandbox name string."), TEXT("invalid_name")));
			}
			const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
			FString BadKey;
			if (!CheckKnownKeys(Opts, { TEXT("force") }, BadKey))
			{
				return PushResult(L, Session, TEXT("sandbox_delete"), MakeErrorJson(FString::Printf(TEXT("Unknown sandbox_delete key '%s'. Known: force."), *BadKey), TEXT("unknown_key")));
			}
			bool bForce = false;
			Opts->TryGetBoolField(TEXT("force"), bForce);
			if (const TSharedPtr<FJsonObject> Preflight = NSAIFileSandbox::PreflightDelete(Name, bForce))
			{
				return PushResult(L, Session, TEXT("sandbox_delete"), Preflight);
			}
			const TSharedPtr<FJsonObject> Result = RunIsolated(L.lua_state(), TEXT("FileSandbox delete"),
				[&Name, bForce]() { return NSAIFileSandbox::Delete(Name, bForce); });
			return PushResult(L, Session, TEXT("sandbox_delete"), Result);
		});
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION

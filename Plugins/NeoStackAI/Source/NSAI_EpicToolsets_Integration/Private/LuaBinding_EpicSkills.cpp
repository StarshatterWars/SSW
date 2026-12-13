// Copyright 2026 Betide Studio. All Rights Reserved.
//
// epic_skills() handle, epic_toolsets_support() and epic_toolsets_settings().
// Reads always work; add/configure go through the gated native replica of
// Epic's CreateSkill/UpdateSkill (EpicAgentSkillBridge.cpp) so the CDO edit
// sits inside the segment transaction and Undo restores it. remove() deletes
// an asset, which may reset the undo buffer (ObjectTools.cpp:3500-3504), so it
// runs through RunIsolated after its refusals have been answered.

#include "EpicToolsetsExtensionBinding.h"

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "EpicAgentSkillBridge.h"
#include "EpicSkillCatalogue.h"
#include "EpicToolsetsIsolatedTransaction.h"
#include "EpicToolsetsLuaJson.h"
#include "NSAIEpicToolsetsSettings.h"
#include "NeoStackFileSandbox.h"

#include "Engine/Blueprint.h"
#include "Interfaces/IPluginManager.h"
#include "Lua/LuaStr.h"
#include "Misc/EngineVersion.h"
#include "UObject/UObjectGlobals.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIEpicToolsetsExtension
{
	const TCHAR* ExtensionId = TEXT("neostack.epic_toolsets");
}

namespace EpicSkillsBindingPrivate
{
	TSharedPtr<FJsonObject> SkillToJson(const NSAIEpicSkills::FSkillRecord& Record)
	{
		TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("path"), Record.Path);
		Json->SetStringField(TEXT("class_name"), Record.ClassName);
		Json->SetStringField(TEXT("package"), Record.PackageName);
		Json->SetStringField(TEXT("description"), Record.Description);
		Json->SetStringField(TEXT("instructions"), Record.Instructions);
		Json->SetStringField(TEXT("prompt"), Record.Prompt);
		Json->SetStringField(TEXT("kind"), Record.Kind);
		Json->SetBoolField(TEXT("writable"), Record.bWritable);
		Json->SetBoolField(TEXT("hidden_by_epic"), Record.bHiddenByEpic);
		if (!Record.HiddenReason.IsEmpty())
		{
			Json->SetStringField(TEXT("hidden_reason"), Record.HiddenReason);
		}
		return Json;
	}

	TSharedPtr<FJsonObject> ErrorToJson(const NSAIEpicSkills::FSkillError& Error)
	{
		using namespace NSAIEpicToolsetsLua;
		return MakeErrorJson(Error.Message, Error.Code);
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

	TSharedPtr<FJsonObject> BuildSupport()
	{
		using namespace NSAIEpicToolsetsLua;
		TSharedPtr<FJsonObject> Result = MakeOk();
		FString Reason;
		const bool bAvailable = NSAIEpicSkills::IsAvailable(&Reason);
		Result->SetBoolField(TEXT("available"), bAvailable);
		Result->SetBoolField(TEXT("plugin_enabled"), IPluginManager::Get().FindEnabledPlugin(TEXT("ToolsetRegistry")).IsValid());
		Result->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
		Result->SetStringField(TEXT("reason"), Reason);
		Result->SetBoolField(TEXT("agent_skill_class_resolved"), bAvailable);
		FString SandboxReason;
		Result->SetBoolField(TEXT("file_sandbox_available"), NSAIFileSandbox::IsAvailable(&SandboxReason));
		Result->SetStringField(TEXT("file_sandbox_reason"), SandboxReason);
		Result->SetBoolField(TEXT("file_sandbox_compiled"), WITH_NSAI_EPICTOOLSETS_FILESANDBOX != 0);
		const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
		Result->SetBoolField(TEXT("write_through_enabled"), Settings && Settings->bAllowSkillWriteThrough);
		SetStringArray(Result, TEXT("skill_write_folders"), Settings ? Settings->GetNormalisedSkillWriteFolders() : TArray<FString>());
		Result->SetStringField(TEXT("catalogue_root"), NSAIEpicSkillCatalogue::GetDefaultRoot());
		Result->SetStringField(TEXT("extension_id"), NSAIEpicToolsetsExtension::ExtensionId);
		return Result;
	}

	TSharedPtr<FJsonObject> SettingsToJson()
	{
		using namespace NSAIEpicToolsetsLua;
		const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
		TSharedPtr<FJsonObject> Result = MakeOk();
		if (!Settings)
		{
			return MakeErrorJson(TEXT("NeoStack Epic Toolsets settings are unavailable."), TEXT("unavailable"));
		}
		Result->SetBoolField(TEXT("allow_skill_write_through"), Settings->bAllowSkillWriteThrough);
		SetStringArray(Result, TEXT("skill_write_folders"), Settings->GetNormalisedSkillWriteFolders());
		Result->SetBoolField(TEXT("import_epic_skills"), Settings->bImportEpicSkillsIntoCatalogue);
		Result->SetStringField(TEXT("sandbox_name_prefix"), Settings->SandboxNamePrefix);
		Result->SetBoolField(TEXT("auto_sandbox_segments"), Settings->bAutoSandboxSegments);
		Result->SetBoolField(TEXT("persist_on_commit"), Settings->bPersistOnCommit);
		Result->SetStringField(TEXT("section"), TEXT("Editor Preferences > Plugins > NeoStack Epic Toolsets"));
		return Result;
	}

	const char* EpicSkillsHelpText =
		"epic_skills() — Epic UAgentSkill assets (UE 5.8 ToolsetRegistry) through reflection.\n"
		"\n"
		"info()                         — availability, counts, write policy, catalogue root\n"
		"list(kind?, opts?)             — kind 'epic' (default): live UAgentSkill classes {path, description, instructions, prompt, kind, writable, hidden_by_epic};\n"
		"                                 opts.include_hidden=true also returns skills Epic's ListSkills omits.\n"
		"                                 kind 'catalogue': imported read-only SKILL.md mirrors {name, path, skill_md, description}\n"
		"get(path | {paths})            — full records for one or more class paths (/Game/Skills/MySkill.MySkill_C)\n"
		"add({folder, name, description, instructions, save=false})\n"
		"                               — create a Blueprint skill natively (mirrors AgentSkillToolset.CreateSkill).\n"
		"                                 Refuses unless Editor Preferences > Plugins > NeoStack Epic Toolsets allows write-through\n"
		"                                 and folder is one of the allowed skill folders. Returns {ok, path}.\n"
		"configure(path, {description=, instructions=, save=false})\n"
		"                               — edit the CDO inside the segment transaction (Undo restores it). Native/Python skills refuse.\n"
		"remove(path, {force=false})    — delete the Blueprint skill asset (same policy as add).\n"
		"import({include_hidden=false, root=, prune=true})\n"
		"                               — regenerate Saved/NeoStackAI/EpicSkills/<name>/SKILL.md mirrors and index.json.\n"
		"help()                         — this text\n"
		"\n"
		"Globals: epic_toolsets_support(), epic_toolsets_settings(opts?), ue_tool('skill_list') (Epic's own ListSkills),\n"
		"sandbox_* (file sandbox), epic_toolsets_matrix().\n";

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

	TSharedPtr<FJsonObject> ApplySettings(const TSharedPtr<FJsonObject>& Opts)
	{
		using namespace NSAIEpicToolsetsLua;
		FString BadKey;
		if (!CheckKnownKeys(Opts, { TEXT("allow_skill_write_through"), TEXT("skill_write_folders"), TEXT("import_epic_skills"), TEXT("sandbox_name_prefix"), TEXT("save") }, BadKey))
		{
			return MakeErrorJson(FString::Printf(TEXT("Unknown epic_toolsets_settings key '%s'. Known: allow_skill_write_through, skill_write_folders, import_epic_skills, sandbox_name_prefix, save."), *BadKey), TEXT("unknown_key"));
		}
		UNSAIEpicToolsetsSettings* Settings = GetMutableDefault<UNSAIEpicToolsetsSettings>();
		if (!Settings)
		{
			return MakeErrorJson(TEXT("NeoStack Epic Toolsets settings are unavailable."), TEXT("unavailable"));
		}
		// Stage every value before writing any of them. Reads are type-exact
		// (ReadBoolOpt / ReadStringOpt): a string "yes" for a boolean refuses the
		// whole call instead of being coerced.
		TOptional<bool> Allow, Import, bSave;
		TOptional<FString> Prefix;
		TOptional<TArray<FString>> Folders;
		bool bTemp = false;
		FString StringTemp;
		FString TypeError;
		if (Opts->HasField(TEXT("allow_skill_write_through")))
		{
			if (!ReadBoolOpt(Opts, TEXT("allow_skill_write_through"), bTemp, TypeError)) return MakeErrorJson(TypeError, TEXT("invalid_value"));
			Allow = bTemp;
		}
		if (Opts->HasField(TEXT("import_epic_skills")))
		{
			if (!ReadBoolOpt(Opts, TEXT("import_epic_skills"), bTemp, TypeError)) return MakeErrorJson(TypeError, TEXT("invalid_value"));
			Import = bTemp;
		}
		if (Opts->HasField(TEXT("save")))
		{
			if (!ReadBoolOpt(Opts, TEXT("save"), bTemp, TypeError)) return MakeErrorJson(TypeError, TEXT("invalid_value"));
			bSave = bTemp;
		}
		if (Opts->HasField(TEXT("sandbox_name_prefix")))
		{
			if (!ReadStringOpt(Opts, TEXT("sandbox_name_prefix"), StringTemp, TypeError)) return MakeErrorJson(TypeError, TEXT("invalid_value"));
			Prefix = StringTemp;
		}
		if (Opts->HasField(TEXT("skill_write_folders")))
		{
			// `{}` arrives as an empty JSON object (LuaToJson); it means "clear the list".
			TArray<FString> Values;
			if (!ReadStringArrayOpt(Opts, TEXT("skill_write_folders"), Values, TypeError)) return MakeErrorJson(TEXT("skill_write_folders must be an array of package folders such as '/Game/Skills'."), TEXT("invalid_value"));
			for (const FString& Folder : Values)
			{
				if (!Folder.StartsWith(TEXT("/")))
				{
					return MakeErrorJson(FString::Printf(TEXT("skill_write_folders entry '%s' must start with '/'."), *Folder), TEXT("invalid_value"));
				}
			}
			Folders = Values;
		}
		Settings->Modify();
		if (Allow.IsSet()) Settings->bAllowSkillWriteThrough = Allow.GetValue();
		if (Import.IsSet()) Settings->bImportEpicSkillsIntoCatalogue = Import.GetValue();
		if (Prefix.IsSet()) Settings->SandboxNamePrefix = Prefix.GetValue();
		if (Folders.IsSet()) Settings->SkillWriteFolders = Folders.GetValue();
		if (bSave.IsSet() && bSave.GetValue())
		{
			Settings->SaveConfig();
		}
		TSharedPtr<FJsonObject> Result = SettingsToJson();
		Result->SetBoolField(TEXT("saved"), bSave.IsSet() && bSave.GetValue());
		return Result;
	}

	void BindEpicSkillsHandle(sol::state& Lua, FLuaSessionData& Session)
	{
		using namespace NSAIEpicToolsetsLua;
		Lua.set_function("epic_skills", [&Session](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Handle = LuaView.create_table();
			Handle["_help_text"] = EpicSkillsHelpText;
			Handle["_kind"] = "epic_skills";

			Handle.set_function("help", [](sol::table Self, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const std::string Text = Self.get_or<std::string>("_help_text", "");
				return sol::make_object(L, Text);
			});

			Handle.set_function("info", [&Session](sol::table, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				TSharedPtr<FJsonObject> Result = BuildSupport();
				NSAIEpicSkills::FListOptions Options;
				Options.bIncludeHidden = true;
				TArray<NSAIEpicSkills::FSkillRecord> Records;
				NSAIEpicSkills::FSkillError Error;
				int32 Hidden = 0, Writable = 0;
				if (NSAIEpicSkills::ListSkills(Options, Records, Error))
				{
					for (const NSAIEpicSkills::FSkillRecord& R : Records)
					{
						Hidden += R.bHiddenByEpic ? 1 : 0;
						Writable += R.bWritable ? 1 : 0;
					}
					Result->SetNumberField(TEXT("skill_count"), Records.Num() - Hidden);
					Result->SetNumberField(TEXT("hidden_count"), Hidden);
					Result->SetNumberField(TEXT("writable_count"), Writable);
				}
				else
				{
					Result->SetStringField(TEXT("error"), Error.Message);
				}
				TArray<NSAIEpicSkillCatalogue::FCatalogueEntry> Entries;
				FString CatalogueError;
				NSAIEpicSkillCatalogue::ReadCatalogue(FString(), Entries, CatalogueError);
				Result->SetNumberField(TEXT("catalogue_count"), Entries.Num());
				return PushResult(L, Session, TEXT("epic_skills:info"), Result);
			});

			Handle.set_function("list", [&Session](sol::table, sol::optional<std::string> KindOpt, sol::optional<sol::object> OptsObj, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const FString Kind = NeoLuaStr::ToFStringOpt(KindOpt, TEXT("epic")).ToLower();
				const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
				if (Kind == TEXT("catalogue") || Kind == TEXT("catalog"))
				{
					FString Root;
					Opts->TryGetStringField(TEXT("root"), Root);
					TArray<NSAIEpicSkillCatalogue::FCatalogueEntry> Entries;
					FString Error;
					if (!NSAIEpicSkillCatalogue::ReadCatalogue(Root, Entries, Error))
					{
						return PushResult(L, Session, TEXT("epic_skills:list('catalogue')"), MakeErrorJson(Error, TEXT("catalogue_unreadable")));
					}
					TSharedPtr<FJsonObject> Result = MakeOk();
					Result->SetStringField(TEXT("kind"), TEXT("catalogue"));
					Result->SetStringField(TEXT("root"), Root.IsEmpty() ? NSAIEpicSkillCatalogue::GetDefaultRoot() : Root);
					Result->SetStringField(TEXT("source_id"), NSAIEpicSkillCatalogue::SourceId);
					Result->SetBoolField(TEXT("read_only"), true);
					TArray<TSharedPtr<FJsonValue>> Skills;
					for (const NSAIEpicSkillCatalogue::FCatalogueEntry& Entry : Entries)
					{
						Skills.Add(MakeShared<FJsonValueObject>(NSAIEpicSkillCatalogue::EntryToJson(Entry)));
					}
					Result->SetNumberField(TEXT("count"), Skills.Num());
					Result->SetArrayField(TEXT("skills"), MoveTemp(Skills));
					return PushResult(L, Session, TEXT("epic_skills:list('catalogue')"), Result);
				}
				if (Kind != TEXT("epic"))
				{
					return PushResult(L, Session, TEXT("epic_skills:list"), MakeErrorJson(FString::Printf(TEXT("Unknown list kind '%s'; use 'epic' or 'catalogue'."), *Kind), TEXT("unknown_kind")));
				}
				NSAIEpicSkills::FListOptions Options;
				Opts->TryGetBoolField(TEXT("include_hidden"), Options.bIncludeHidden);
				TArray<NSAIEpicSkills::FSkillRecord> Records;
				NSAIEpicSkills::FSkillError Error;
				if (!NSAIEpicSkills::ListSkills(Options, Records, Error))
				{
					return PushResult(L, Session, TEXT("epic_skills:list('epic')"), ErrorToJson(Error));
				}
				TSharedPtr<FJsonObject> Result = MakeOk();
				Result->SetStringField(TEXT("kind"), TEXT("epic"));
				Result->SetBoolField(TEXT("read_only"), !NSAIEpicSkills::IsWriteThroughEnabled());
				TArray<TSharedPtr<FJsonValue>> Skills;
				for (const NSAIEpicSkills::FSkillRecord& R : Records)
				{
					Skills.Add(MakeShared<FJsonValueObject>(SkillToJson(R)));
				}
				Result->SetNumberField(TEXT("count"), Skills.Num());
				Result->SetArrayField(TEXT("skills"), MoveTemp(Skills));
				return PushResult(L, Session, TEXT("epic_skills:list('epic')"), Result);
			});

			// Arguments are optional so a missing or mistyped value returns {ok=false, code}
			// instead of raising a sol argument error (SOL_ALL_SAFETIES_ON).
			Handle.set_function("get", [&Session](sol::table, sol::optional<sol::object> PathOrPathsOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				TArray<FString> Paths;
				const sol::object PathOrPaths = PathOrPathsOpt.value_or(sol::object());
				if (PathOrPaths.valid() && PathOrPaths.is<std::string>())
				{
					Paths.Add(NeoLuaStr::ToFString(PathOrPaths.as<std::string>()));
				}
				else if (PathOrPaths.valid() && PathOrPaths.is<sol::table>())
				{
					for (auto& Pair : PathOrPaths.as<sol::table>())
					{
						if (Pair.second.is<std::string>())
						{
							Paths.AddUnique(NeoLuaStr::ToFString(Pair.second.as<std::string>()));
						}
					}
				}
				if (Paths.IsEmpty())
				{
					return PushResult(L, Session, TEXT("epic_skills:get"), MakeErrorJson(TEXT("get(path | {paths}) needs at least one class path."), TEXT("invalid_path")));
				}
				TSharedPtr<FJsonObject> Result = MakeOk();
				TArray<TSharedPtr<FJsonValue>> Skills;
				TArray<TSharedPtr<FJsonValue>> Missing;
				for (const FString& Path : Paths)
				{
					NSAIEpicSkills::FSkillRecord Record;
					NSAIEpicSkills::FSkillError Error;
					if (NSAIEpicSkills::GetSkill(Path, Record, Error))
					{
						Skills.Add(MakeShared<FJsonValueObject>(SkillToJson(Record)));
					}
					else
					{
						TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
						Entry->SetStringField(TEXT("path"), Path);
						Entry->SetStringField(TEXT("error"), Error.Message);
						Entry->SetStringField(TEXT("code"), Error.Code);
						Missing.Add(MakeShared<FJsonValueObject>(Entry));
					}
				}
				if (Skills.IsEmpty())
				{
					Result->SetBoolField(TEXT("ok"), false);
					Result->SetStringField(TEXT("error"), TEXT("No skill resolved for the given path(s)."));
					Result->SetStringField(TEXT("code"), TEXT("not_found"));
				}
				else
				{
					Result->SetObjectField(TEXT("skill"), Skills[0]->AsObject());
				}
				Result->SetArrayField(TEXT("skills"), MoveTemp(Skills));
				Result->SetArrayField(TEXT("missing"), MoveTemp(Missing));
				return PushResult(L, Session, TEXT("epic_skills:get"), Result);
			});

			Handle.set_function("add", [&Session](sol::table, sol::optional<sol::object> OptsObj, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				if (!OptsObj.has_value() || !OptsObj->is<sol::table>())
				{
					return PushResult(L, Session, TEXT("epic_skills:add"), MakeErrorJson(TEXT("add({folder, name, description, instructions, save}) needs an options table."), TEXT("invalid_args")));
				}
				const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value());
				FString BadKey;
				if (!CheckKnownKeys(Opts, { TEXT("folder"), TEXT("name"), TEXT("description"), TEXT("instructions"), TEXT("save") }, BadKey))
				{
					return PushResult(L, Session, TEXT("epic_skills:add"), MakeErrorJson(FString::Printf(TEXT("Unknown add() key '%s'. Known: folder, name, description, instructions, save."), *BadKey), TEXT("unknown_key")));
				}
				NSAIEpicSkills::FCreateSkillArgs Args;
				Args.Folder = TEXT("/Game/Skills");
				Opts->TryGetStringField(TEXT("folder"), Args.Folder);
				Opts->TryGetStringField(TEXT("name"), Args.Name);
				Opts->TryGetStringField(TEXT("description"), Args.Description);
				Opts->TryGetStringField(TEXT("instructions"), Args.Instructions);
				Opts->TryGetBoolField(TEXT("save"), Args.bSave);
				FString Path;
				NSAIEpicSkills::FSkillError Error;
				// Segment rollback removes assets listed here (same list core create_asset uses).
				// Path may be a generated-class path (success, save_failed) or the Blueprint
				// path itself (cleanup skipped inside a transaction).
				auto RegisterForRollback = [&Session](const FString& InPath)
				{
					if (InPath.IsEmpty())
					{
						return;
					}
					if (UClass* Created = FindObject<UClass>(nullptr, *InPath))
					{
						if (UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(Created))
						{
							Session.CreatedAssetsThisSegment.AddUnique(Blueprint->GetPathName());
							return;
						}
					}
					if (UBlueprint* Blueprint = FindObject<UBlueprint>(nullptr, *InPath))
					{
						Session.CreatedAssetsThisSegment.AddUnique(Blueprint->GetPathName());
					}
				};
				if (!NSAIEpicSkills::CreateSkill(Args, Path, Error))
				{
					TSharedPtr<FJsonObject> Fail = ErrorToJson(Error);
					if (!Path.IsEmpty())
					{
						Fail->SetStringField(TEXT("path"), Path);
						RegisterForRollback(Path);
					}
					return PushResult(L, Session, TEXT("epic_skills:add"), Fail);
				}
				RegisterForRollback(Path);
				NSAIEpicSkills::FSkillRecord Record;
				NSAIEpicSkills::FSkillError ReadError;
				TSharedPtr<FJsonObject> Result = MakeOk();
				Result->SetStringField(TEXT("path"), Path);
				Result->SetBoolField(TEXT("saved"), Args.bSave);
				if (NSAIEpicSkills::GetSkill(Path, Record, ReadError))
				{
					Result->SetObjectField(TEXT("skill"), SkillToJson(Record));
				}
				return PushResult(L, Session, TEXT("epic_skills:add"), Result);
			});

			Handle.set_function("configure", [&Session](sol::table, sol::optional<std::string> PathOpt, sol::optional<sol::object> OptsObj, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const FString PathStr = NeoLuaStr::ToFStringOpt(PathOpt);
				if (PathStr.IsEmpty())
				{
					return PushResult(L, Session, TEXT("epic_skills:configure"), MakeErrorJson(TEXT("configure(path, opts) needs a skill class path string."), TEXT("invalid_path")));
				}
				if (!OptsObj.has_value() || !OptsObj->is<sol::table>())
				{
					return PushResult(L, Session, TEXT("epic_skills:configure"), MakeErrorJson(TEXT("configure(path, {description=, instructions=, save}) needs an options table."), TEXT("invalid_args")));
				}
				const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value());
				FString BadKey;
				if (!CheckKnownKeys(Opts, { TEXT("description"), TEXT("instructions"), TEXT("save") }, BadKey))
				{
					return PushResult(L, Session, TEXT("epic_skills:configure"), MakeErrorJson(FString::Printf(TEXT("Unknown configure() key '%s'. Known: description, instructions, save."), *BadKey), TEXT("unknown_key")));
				}
				NSAIEpicSkills::FUpdateSkillArgs Args;
				FString Value;
				if (Opts->HasField(TEXT("description")))
				{
					if (!Opts->TryGetStringField(TEXT("description"), Value)) return PushResult(L, Session, TEXT("epic_skills:configure"), MakeErrorJson(TEXT("description must be a string."), TEXT("invalid_value")));
					Args.Description = Value;
				}
				if (Opts->HasField(TEXT("instructions")))
				{
					if (!Opts->TryGetStringField(TEXT("instructions"), Value)) return PushResult(L, Session, TEXT("epic_skills:configure"), MakeErrorJson(TEXT("instructions must be a string."), TEXT("invalid_value")));
					Args.Instructions = Value;
				}
				Opts->TryGetBoolField(TEXT("save"), Args.bSave);
				NSAIEpicSkills::FSkillRecord Record;
				NSAIEpicSkills::FSkillError Error;
				if (!NSAIEpicSkills::UpdateSkill(PathStr, Args, Record, Error))
				{
					return PushResult(L, Session, TEXT("epic_skills:configure"), ErrorToJson(Error));
				}
				TSharedPtr<FJsonObject> Result = MakeOk();
				Result->SetStringField(TEXT("path"), Record.Path);
				Result->SetBoolField(TEXT("saved"), Args.bSave);
				Result->SetObjectField(TEXT("skill"), SkillToJson(Record));
				return PushResult(L, Session, TEXT("epic_skills:configure"), Result);
			});

			Handle.set_function("remove", [&Session](sol::table, sol::optional<std::string> PathOpt, sol::optional<sol::object> OptsObj, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const FString Path = NeoLuaStr::ToFStringOpt(PathOpt);
				if (Path.IsEmpty())
				{
					return PushResult(L, Session, TEXT("epic_skills:remove"), MakeErrorJson(TEXT("remove(path, opts?) needs a skill class path string."), TEXT("invalid_path")));
				}
				const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
				FString BadKey;
				if (!CheckKnownKeys(Opts, { TEXT("force") }, BadKey))
				{
					return PushResult(L, Session, TEXT("epic_skills:remove"), MakeErrorJson(FString::Printf(TEXT("Unknown remove() key '%s'. Known: force."), *BadKey), TEXT("unknown_key")));
				}
				bool bForce = false;
				Opts->TryGetBoolField(TEXT("force"), bForce);
				// Refusals (not found, native/Python, folder policy) answer before the
				// isolation checkpoint; only a deletable skill pays for it.
				NSAIEpicSkills::FSkillError Error;
				if (!NSAIEpicSkills::PreflightDeleteSkill(Path, bForce, Error))
				{
					return PushResult(L, Session, TEXT("epic_skills:remove"), ErrorToJson(Error));
				}
				// Asset deletion may reset the undo buffer (ObjectTools.cpp:2538-2547,
				// 3500-3504), which UE 5.8 turns into a cancel of the open segment
				// transaction, so the delete runs with that transaction closed and a
				// fresh rollback window reopened afterwards (core delete_asset pattern).
				const TSharedPtr<FJsonObject> Result = RunIsolated(L.lua_state(), TEXT("Epic AgentSkill delete"),
					[&Path, bForce]() -> TSharedPtr<FJsonObject>
					{
						NSAIEpicSkills::FSkillError DeleteError;
						if (!NSAIEpicSkills::DeleteSkill(Path, bForce, DeleteError))
						{
							return ErrorToJson(DeleteError);
						}
						TSharedPtr<FJsonObject> Ok = MakeOk();
						Ok->SetStringField(TEXT("path"), Path);
						Ok->SetBoolField(TEXT("deleted"), true);
						return Ok;
					});
				return PushResult(L, Session, TEXT("epic_skills:remove"), Result);
			});

			Handle.set_function("import", [&Session](sol::table, sol::optional<sol::object> OptsObj, sol::this_state S2) -> sol::object
			{
				sol::state_view L(S2);
				const TSharedPtr<FJsonObject> Opts = LuaTableToJsonObject(L, OptsObj.value_or(sol::object()));
				FString BadKey;
				if (!CheckKnownKeys(Opts, { TEXT("include_hidden"), TEXT("root"), TEXT("prune") }, BadKey))
				{
					return PushResult(L, Session, TEXT("epic_skills:import"), MakeErrorJson(FString::Printf(TEXT("Unknown import() key '%s'. Known: include_hidden, root, prune."), *BadKey), TEXT("unknown_key")));
				}
				NSAIEpicSkillCatalogue::FImportOptions Options;
				Opts->TryGetBoolField(TEXT("include_hidden"), Options.bIncludeHidden);
				Opts->TryGetStringField(TEXT("root"), Options.Root);
				Opts->TryGetBoolField(TEXT("prune"), Options.bPrune);
				NSAIEpicSkillCatalogue::FImportReport Report;
				const bool bOk = NSAIEpicSkillCatalogue::ImportAll(Options, Report);
				TSharedPtr<FJsonObject> Result = bOk ? MakeOk() : MakeErrorJson(Report.Error, TEXT("import_failed"));
				Result->SetStringField(TEXT("root"), Report.Root);
				Result->SetStringField(TEXT("source_id"), NSAIEpicSkillCatalogue::SourceId);
				TArray<TSharedPtr<FJsonValue>> Imported;
				for (const NSAIEpicSkillCatalogue::FCatalogueEntry& Entry : Report.Imported)
				{
					Imported.Add(MakeShared<FJsonValueObject>(NSAIEpicSkillCatalogue::EntryToJson(Entry)));
				}
				Result->SetNumberField(TEXT("imported_count"), Imported.Num());
				Result->SetArrayField(TEXT("imported"), MoveTemp(Imported));
				TArray<TSharedPtr<FJsonValue>> Skipped;
				for (const TPair<FString, FString>& Pair : Report.Skipped)
				{
					TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
					Entry->SetStringField(TEXT("path"), Pair.Key);
					Entry->SetStringField(TEXT("reason"), Pair.Value);
					Skipped.Add(MakeShared<FJsonValueObject>(Entry));
				}
				Result->SetArrayField(TEXT("skipped"), MoveTemp(Skipped));
				SetStringArray(Result, TEXT("pruned"), Report.Pruned);
				return PushResult(L, Session, TEXT("epic_skills:import"), Result);
			});

			return sol::make_object(LuaView, Handle);
		});
	}
}

namespace NSAIEpicToolsetsExtension
{
	static TArray<FLuaFunctionDoc> EpicSkillsDocs = {
		{ TEXT("epic_skills()"),
		  TEXT("Handle over Epic UAgentSkill assets (UE 5.8 ToolsetRegistry) via reflection: info(), help(), list('epic'|'catalogue', opts?), get(path|{paths}), add({folder, name, description, instructions, save}), configure(path, {description=, instructions=, save}), remove(path, {force}), import({include_hidden, root, prune}). Writes are refused unless Editor Preferences > Plugins > NeoStack Epic Toolsets allows write-through and the folder is allow-listed; Epic's own CreateSkill/UpdateSkill stay blocked in ue_tool."),
		  TEXT("handle") },
		{ TEXT("epic_toolsets_support()"),
		  TEXT("Capability probe: {ok, available, plugin_enabled, engine_version, reason, agent_skill_class_resolved, file_sandbox_available, write_through_enabled, skill_write_folders, catalogue_root}. Never throws; available=false on engines < 5.8 or without the ToolsetRegistry plugin."),
		  TEXT("table") },
		{ TEXT("epic_toolsets_settings(opts?)"),
		  TEXT("Read (no args) or stage-then-apply the NeoStack Epic Toolsets editor preferences: {allow_skill_write_through=bool, skill_write_folders={'/Game/Skills'}, import_epic_skills=bool, sandbox_name_prefix='neostack-', save=false}. Unknown keys or wrong types refuse the whole call. save=true writes EditorPerProjectUserSettings."),
		  TEXT("table") },
	};

	const TArray<FLuaFunctionDoc>& GetEpicSkillsLuaDocs()
	{
		return EpicSkillsDocs;
	}

	void BindEpicSkillsLua(sol::state& Lua, FLuaSessionData& Session)
	{
		using namespace EpicSkillsBindingPrivate;
		using namespace NSAIEpicToolsetsLua;
		Lua.set_function("epic_toolsets_support", [&Session](sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			return PushResult(L, Session, TEXT("epic_toolsets_support"), BuildSupport());
		});

		Lua.set_function("epic_toolsets_settings", [&Session](sol::optional<sol::object> OptsObj, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			if (!OptsObj.has_value() || !OptsObj->is<sol::table>())
			{
				return PushResult(L, Session, TEXT("epic_toolsets_settings"), SettingsToJson());
			}
			return PushResult(L, Session, TEXT("epic_toolsets_settings"), ApplySettings(LuaTableToJsonObject(L, OptsObj.value())));
		});

		BindEpicSkillsHandle(Lua, Session);
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION

// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Reflection-only access to Epic's UAgentSkill assets (UE 5.8, ToolsetRegistry
// plugin). The class is resolved by path (/Script/ToolsetRegistry.AgentSkill,
// AgentSkill.h:28-56) and its Description / Instructions FStrProperty CDO values
// are read and written through FProperty so this module never links the
// NoRedist ToolsetRegistry module. Create/Update/Delete replicate
// UAgentSkillToolset::CreateSkill/UpdateSkill (AgentSkill.cpp:88-169) natively
// inside a NeoStack transaction, gated by UNSAIEpicToolsetsSettings.

#pragma once

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "CoreMinimal.h"

class UClass;
class UObject;

namespace NSAIEpicSkills
{
	/** One UAgentSkill subclass as seen through reflection. */
	struct FSkillRecord
	{
		/** Class path, e.g. /Game/Skills/MySkill.MySkill_C or /Script/EditorToolset.SomeSkill. */
		FString Path;
		FString ClassName;
		FString PackageName;
		FString Description;
		FString Instructions;
		/** GeneratePrompt(Instructions) when the BlueprintNativeEvent is callable; else Instructions. */
		FString Prompt;
		/** blueprint | native | python (transient uclass) | unknown */
		FString Kind;
		/** Blueprint-backed and inside an allowed write folder (policy permitting). */
		bool bWritable = false;
		/** Epic's ListSkills would omit it: empty Description or filtered by UToolsetRegistrySettings. */
		bool bHiddenByEpic = false;
		/** empty_description | filtered | "" */
		FString HiddenReason;
	};

	/** Structured refusal / failure. Code is a stable snake_case token for Lua callers. */
	struct FSkillError
	{
		FString Code;
		FString Message;
		bool IsSet() const { return !Code.IsEmpty(); }
		void Set(const TCHAR* InCode, const FString& InMessage) { Code = InCode; Message = InMessage; }
	};

	struct FCreateSkillArgs
	{
		FString Folder;
		FString Name;
		FString Description;
		FString Instructions;
		bool bSave = false;
	};

	struct FUpdateSkillArgs
	{
		TOptional<FString> Description;
		TOptional<FString> Instructions;
		bool bSave = false;
	};

	struct FListOptions
	{
		/** Also return skills Epic hides (empty description / settings filter), flagged bHiddenByEpic. */
		bool bIncludeHidden = false;
		/** Load Blueprint classes found only in the asset registry (Epic's ListSkills does). */
		bool bLoadUnloaded = true;
	};

	/** True when /Script/ToolsetRegistry.AgentSkill resolves (loads the module by name on demand). */
	bool IsAvailable(FString* OutReason = nullptr);
	UClass* ResolveAgentSkillClass(FString& OutError);

	/** blueprint | native | python | unknown for a UAgentSkill subclass. */
	FString ClassifyKind(const UClass* SkillClass);

	/** Mirrors UAgentSkillToolset::ListSkills (AgentSkill.cpp:26-58) with optional hidden entries. */
	bool ListSkills(const FListOptions& Options, TArray<FSkillRecord>& OutSkills, FSkillError& OutError);

	/** Loads one skill class by path and reads its CDO. */
	bool GetSkill(const FString& Path, FSkillRecord& OutSkill, FSkillError& OutError);

	/** Native replica of CreateSkill (AgentSkill.cpp:88-131) under the write-through policy. */
	bool CreateSkill(const FCreateSkillArgs& Args, FString& OutPath, FSkillError& OutError);

	/** Native replica of UpdateSkill (AgentSkill.cpp:133-169): Modify + PostEditChangeProperty in a transaction. */
	bool UpdateSkill(const FString& Path, const FUpdateSkillArgs& Args, FSkillRecord& OutSkill, FSkillError& OutError);

	/**
	 * Deletes the Blueprint asset backing a skill through the non-force engine
	 * path (ObjectTools::DeleteObjects). Refuses native/transient classes,
	 * disallowed folders, and (code "transaction_active") any call made while an
	 * editor transaction is open, because asset deletion may reset the undo
	 * buffer. Lua reaches it through RunIsolated so the segment transaction is
	 * closed first. The engine delete only clears the asset flags
	 * (ObjectTools.cpp:3526-3533); the Blueprint shell is then renamed into the
	 * transient package (TRASH_<name>) and GetSkill/ListSkills treat any
	 * Blueprint that is no longer IsAsset() as deleted.
	 */
	bool DeleteSkill(const FString& Path, bool bForce, FSkillError& OutError);

	/** Every DeleteSkill check except the deletion itself; lets Lua refuse before isolating the transaction. */
	bool PreflightDeleteSkill(const FString& Path, bool bForce, FSkillError& OutError);

	/** Policy helpers exposed for tests. */
	bool IsWriteThroughEnabled();
	bool ValidateCreateArgs(const FCreateSkillArgs& Args, FSkillError& OutError);

	/** Epic's pattern semantics (NamePatternFilter): "/regex/" or case-insensitive substring. */
	bool MatchesEpicPattern(const FString& Value, const FString& Pattern);
	bool IsSkillPathAllowedByEpic(const FString& Path, const TArray<FString>& Blocked, const TArray<FString>& Allowed);
	/** Reads UToolsetRegistrySettings AgentSkillBlockedNames / AgentSkillAllowedNames by reflection. */
	void ReadEpicSkillFilters(TArray<FString>& OutBlocked, TArray<FString>& OutAllowed);
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION

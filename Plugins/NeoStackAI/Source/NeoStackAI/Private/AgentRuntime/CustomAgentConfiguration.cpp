// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/CustomAgentConfiguration.h"

#include "ACPSettings.h"
#include "ACPTypes.h"
#include "ACPCustomAgentDraft.h"
#include "ACPRegistryClient.h"
#include "AgentRuntime/CustomAgentDraftPersistence.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace NeoStackCustomAgents
{
FString CustomProviderId(const FString& AgentName)
{
	FString Id;
	for (const TCHAR Char : AgentName.ToLower())
	{
		if (Id.Len() >= 128) break;
		const bool bValid = (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('0') && Char <= TEXT('9'))
			|| Char == TEXT('-') || Char == TEXT('_') || Char == TEXT('.');
		Id.AppendChar(bValid ? Char : TEXT('-'));
	}
	if (Id.IsEmpty()) Id = TEXT("agent");
	if (Id == TEXT("claude-code") || Id == TEXT("codex")) Id += TEXT("-custom");
	return Id;
}

bool BuildApplyRows(const FACPCustomAgentDraft& Draft, const TArray<FACPAgentConfig>& Configs,
	const TArray<FString>& InstalledIds, const TArray<FACPRegistryAgent>& Registry, const FString& Platform,
	TFunctionRef<bool(const FString&)> FileExists, TArray<TSharedPtr<FJsonValue>>& OutRows,
	TArray<FString>& OutIds, FString& Error)
{
	OutRows.Reset(); OutIds.Reset(); Error.Reset();
	if (!ValidateDraft(Draft, Error)) return false;
	if (Configs.Num() > 128 || InstalledIds.Num() > 128 || Registry.Num() > 128)
	{ Error = TEXT("Too many configured agents to apply in one bounded request."); return false; }
	TArray<TSharedPtr<FJsonValue>> Rows;
	TSet<FString> Ids;
	int64 Characters = 0;
	auto CheckLaunchValues = [&](const TArray<FString>& Arguments, const TMap<FString, FString>& Environment)
	{
		if (Arguments.Num() > 64 || Environment.Num() > 128) return false;
		for (const FString& Value : Arguments) { Characters += Value.Len(); if (Value.Len() > 8192) return false; }
		for (const auto& Pair : Environment)
		{
			Characters += Pair.Key.Len() + Pair.Value.Len();
			if (Pair.Key.IsEmpty() || Pair.Key.Len() > 256 || Pair.Key.Contains(TEXT("=")) || Pair.Value.Len() > 8192) return false;
		}
		return Characters <= 512 * 1024;
	};
	for (const auto& Config : Configs)
	{
		if (Config.bIsBuiltIn || Config.RegistryId == TEXT("neostack") || Config.RegistryId == TEXT("openrouter")) continue;
		if (IsManagedProvider(Config.RegistryId))
		{
			if (!Draft.AgentPathOverrides.FindRef(Config.RegistryId).IsEmpty())
			{ Error = TEXT("A saved executable override targets a managed built-in adapter, which does not support that override. Remove it before applying."); return false; }
			continue;
		}
		FString Id = Config.RegistryId.IsEmpty() ? CustomProviderId(Config.AgentName) : Config.RegistryId;
		if (Ids.Contains(Id) || Id == TEXT("claude-code") || Id == TEXT("codex"))
		{ Error = TEXT("Two configured agents resolve to the same runtime provider ID. Rename the custom adapter before applying."); return false; }
		TSharedPtr<FJsonObject> Row;
		if (Config.AgentName.IsEmpty() || Config.AgentName.Len() > 512 || Config.ExecutablePath.Len() > 8192)
		{ Error = TEXT("An agent identity or executable exceeds the supported apply bounds."); return false; }
		if (Config.RegistryId.IsEmpty())
		{
			if (!CheckLaunchValues(Config.Arguments, Config.EnvironmentVariables))
			{ Error = TEXT("Custom launch arguments or environment exceed the bounded apply limits."); return false; }
			Row = MakeRuntimeRow(Config, Id);
		}
		else
		{
			const auto* Agent = Registry.FindByPredicate([&](const FACPRegistryAgent& Candidate) { return Candidate.Id == Id; });
			if (!Agent) { Error = TEXT("Required registry metadata is unavailable. Refresh the agent catalog before applying."); return false; }
			Row = MakeShared<FJsonObject>();
			FString Version = Agent->Version;
			TArray<FString> Arguments = Config.Arguments;
			TMap<FString, FString> Environment = Config.EnvironmentVariables;
			FString Package = Agent->Distribution.NpxPackage;
			int32 At = INDEX_NONE;
			if (Package.FindLastChar(TEXT('@'), At) && At > 0) { Version = Package.Mid(At + 1); Package.LeftInline(At); }
			const bool bNpx = !Package.IsEmpty() && !Version.IsEmpty() && Version != TEXT("latest");
			if (bNpx)
			{
				Row->SetStringField(TEXT("package"), Package);
				if (Arguments.IsEmpty()) Arguments = Agent->Distribution.NpxArgs;
				if (Environment.IsEmpty()) Environment = Agent->Distribution.NpxEnv;
			}
			else if (const auto* Binary = Agent->Distribution.BinaryTargets.Find(Platform))
			{
				Version = Agent->Version;
				if (Binary->Archive.IsEmpty() || Binary->Cmd.IsEmpty())
				{ Error = TEXT("An enabled registry agent has incomplete binary metadata. Refresh its catalog entry before applying."); return false; }
				FString Command = Binary->Cmd.Replace(TEXT("\\"), TEXT("/")); Command.RemoveFromStart(TEXT("./"));
				Row->SetStringField(TEXT("archive"), Binary->Archive); Row->SetStringField(TEXT("command"), Command);
				if (!Binary->Sha256.IsEmpty()) Row->SetStringField(TEXT("sha256"), Binary->Sha256);
				if (Arguments.IsEmpty()) Arguments = Binary->Args;
				if (Environment.IsEmpty()) Environment = Binary->Env;
			}
			else { Error = TEXT("An enabled agent has no supported registry distribution for this platform."); return false; }
			if (Version.IsEmpty() || Version == TEXT("latest")) { Error = TEXT("An enabled registry agent lacks a pinned version."); return false; }
			if (Id == TEXT("grok-build") && !Arguments.Contains(TEXT("--no-leader")))
			{
				if (Arguments.IsEmpty()) Arguments = {TEXT("agent"), TEXT("--no-leader"), TEXT("stdio")};
				else { const int32 AgentAt = Arguments.IndexOfByKey(TEXT("agent")); Arguments.Insert(TEXT("--no-leader"), AgentAt == INDEX_NONE ? 0 : AgentAt + 1); }
			}
			Row->SetStringField(TEXT("version"), Version);
			if (!CheckLaunchValues(Arguments, Environment))
			{ Error = TEXT("Registry launch arguments or environment exceed the bounded apply limits."); return false; }
			TArray<TSharedPtr<FJsonValue>> JsonArgs;
			for (const FString& Argument : Arguments) JsonArgs.Add(MakeShared<FJsonValueString>(Argument));
			Row->SetArrayField(TEXT("arguments"), JsonArgs);
			auto JsonEnv = MakeShared<FJsonObject>();
			for (const auto& Pair : Environment) JsonEnv->SetStringField(Pair.Key, Pair.Value);
			Row->SetObjectField(TEXT("environment"), JsonEnv);
		}
		if (!Row) { Error = TEXT("A configured custom adapter has no executable. Complete it before applying."); return false; }
		if (const FString* Override = Draft.AgentPathOverrides.Find(Id); Override && !Override->IsEmpty())
		{
			if (!FileExists(*Override)) { Error = TEXT("An active saved executable override is missing. Correct or remove it before applying; no fallback was applied."); return false; }
			Row->SetStringField(TEXT("executable"), *Override);
		}
		Row->SetStringField(TEXT("id"), Id); Row->SetStringField(TEXT("name"), Config.AgentName);
		Rows.Add(MakeShared<FJsonValueObject>(Row)); Ids.Add(Id);
		if (Rows.Num() > 62) { Error = TEXT("The runtime supports at most 62 extra providers alongside its built-in agents."); return false; }
	}
	for (const FString& Id : InstalledIds)
	{
		if (!IsManagedProvider(Id) && !Ids.Contains(Id))
		{ Error = TEXT("An enabled registry agent is missing from the current configuration. Refresh the catalog before applying."); return false; }
	}
	OutRows = MoveTemp(Rows); OutIds = Ids.Array(); OutIds.Sort();
	return true;
}

bool BuildRuntimeConfig(const FACPAgentSettingsEntry& Entry, const FString& ProjectDirectory, FACPAgentConfig& Out)
{
	Out = FACPAgentConfig();
	if (Entry.AgentName.IsEmpty() || Entry.ExecutablePath.FilePath.IsEmpty())
	{
		return false;
	}
	Out.AgentName = Entry.AgentName;
	Out.ExecutablePath = Entry.ExecutablePath.FilePath;
	Out.Arguments = Entry.Arguments;
	Out.EnvironmentVariables = Entry.EnvironmentVariables;
	// Session cwd still belongs to session.start; adapter process cwd is not an
	// extra-agent field. Do not imply that the preserved legacy value is applied.
	Out.WorkingDirectory = ProjectDirectory;
	Out.Status = EACPAgentStatus::Available;
	return true;
}

TSharedPtr<FJsonObject> MakeRuntimeRow(const FACPAgentConfig& Config, const FString& ProviderId)
{
	if (Config.ExecutablePath.IsEmpty() || ProviderId.IsEmpty()) return nullptr;
	const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("id"), ProviderId);
	Row->SetStringField(TEXT("name"), Config.AgentName);
	Row->SetStringField(TEXT("package"), FString());
	Row->SetStringField(TEXT("version"), TEXT("0.0.0-local"));
	Row->SetStringField(TEXT("executable"), Config.ExecutablePath);
	if (!Config.Arguments.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Arguments;
		Arguments.Reserve(Config.Arguments.Num());
		for (const FString& Argument : Config.Arguments) Arguments.Add(MakeShared<FJsonValueString>(Argument));
		Row->SetArrayField(TEXT("arguments"), Arguments);
	}
	if (!Config.EnvironmentVariables.IsEmpty())
	{
		const TSharedPtr<FJsonObject> Environment = MakeShared<FJsonObject>();
		for (const auto& Pair : Config.EnvironmentVariables) Environment->SetStringField(Pair.Key, Pair.Value);
		Row->SetObjectField(TEXT("environment"), Environment);
	}
	return Row;
}

FString DescribeStoredOnlyFields(const FACPAgentSettingsEntry& Entry)
{
	TArray<FString> Fields;
	if (!Entry.WorkingDirectory.Path.IsEmpty()) Fields.Add(TEXT("Working directory"));
	if (!Entry.ApiKey.IsEmpty()) Fields.Add(TEXT("API key"));
	if (!Entry.ModelId.IsEmpty()) Fields.Add(TEXT("Model ID"));
	return Fields.IsEmpty() ? FString() : TEXT("Stored legacy fields are not used by the shared runtime: ") + FString::Join(Fields, TEXT(", ")) + TEXT(".");
}

bool IsManagedProvider(const FString& RegistryId)
{
	return RegistryId == TEXT("claude-acp") || RegistryId == TEXT("codex-acp");
}

FString DescribePathOverride(const FString& RegistryId, bool bConfigured, const TOptional<bool>& bFileFound)
{
	if (!bConfigured) return FString();
	if (IsManagedProvider(RegistryId))
	{
		return TEXT("The saved executable override is not supported for this managed provider and is not applied.");
	}
	if (!bFileFound.IsSet())
	{
		return TEXT("An ACP executable override is configured but has not been checked. A missing file falls back to the registry distribution.");
	}
	return bFileFound.GetValue()
		? TEXT("Override executable file found. ACP compatibility and launch are not verified.")
		: TEXT("Override executable file was not found. The runtime will use the registry distribution instead.");
}
}

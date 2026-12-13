// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#include "EpicMCPBuiltinTools.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "EpicMCPCommon.h"
#include "EpicMCPPublisher.h"
#include "EpicMCPStatus.h"
#include "Extensions/NeoStackExtensionRegistry.h"
#include "Extensions/NeoStackIntegrationManager.h"
#include "Lua/LuaBindingRegistry.h"
#include "Misc/FileHelper.h"
#include "Skills/NeoStackSkillRegistry.h"

namespace NSAIEpicMCPBuiltin
{
	namespace
	{
		/** SKILL.md files are small; refuse anything that is not. */
		constexpr int64 MaxSkillBytes = 512 * 1024;

		const TCHAR* IntegrationStateName(ENeoStackIntegrationState State)
		{
			switch (State)
			{
			case ENeoStackIntegrationState::InvalidManifest: return TEXT("invalid_manifest");
			case ENeoStackIntegrationState::MigrationPending: return TEXT("migration_pending");
			case ENeoStackIntegrationState::DisabledByOverride: return TEXT("disabled_by_override");
			case ENeoStackIntegrationState::BackingPluginMissing: return TEXT("backing_plugin_missing");
			case ENeoStackIntegrationState::BackingPluginDisabled: return TEXT("backing_plugin_disabled");
			case ENeoStackIntegrationState::DependencyUnavailable: return TEXT("dependency_unavailable");
			case ENeoStackIntegrationState::ModuleUnavailable: return TEXT("module_unavailable");
			case ENeoStackIntegrationState::LoadFailed: return TEXT("load_failed");
			case ENeoStackIntegrationState::RestartRequired: return TEXT("restart_required");
			case ENeoStackIntegrationState::Active: return TEXT("active");
			default: return TEXT("unknown");
			}
		}

		const TCHAR* ExtensionStateName(ENeoStackExtensionState State)
		{
			switch (State)
			{
			case ENeoStackExtensionState::Registered: return TEXT("registered");
			case ENeoStackExtensionState::Active: return TEXT("active");
			case ENeoStackExtensionState::Unavailable: return TEXT("unavailable");
			case ENeoStackExtensionState::Incompatible: return TEXT("incompatible");
			case ENeoStackExtensionState::Failed: return TEXT("failed");
			default: return TEXT("unknown");
			}
		}

		TSharedPtr<FJsonValue> StringArray(const TArray<FString>& Values)
		{
			TArray<TSharedPtr<FJsonValue>> Array;
			for (const FString& Value : Values)
			{
				Array.Add(MakeShared<FJsonValueString>(Value));
			}
			return MakeShared<FJsonValueArray>(Array);
		}

		bool IsEpicOriginSkill(const FNeoStackSkill& Skill)
		{
			return Skill.SourceId.Equals(NSAIEpicMCP::EpicSkillSourceId, ESearchCase::IgnoreCase);
		}
	}

	TSharedRef<FJsonObject> MakeObjectSchema(
		const TArray<TTuple<FString, FString, FString>>& Properties,
		const TArray<FString>& Required)
	{
		TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("type"), TEXT("object"));
		TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
		for (const TTuple<FString, FString, FString>& Property : Properties)
		{
			TSharedPtr<FJsonObject> Prop = MakeShared<FJsonObject>();
			Prop->SetStringField(TEXT("type"), Property.Get<1>());
			Prop->SetStringField(TEXT("description"), Property.Get<2>());
			Props->SetObjectField(Property.Get<0>(), Prop);
		}
		Schema->SetObjectField(TEXT("properties"), Props);
		if (Required.Num() > 0)
		{
			Schema->SetField(TEXT("required"), StringArray(Required));
		}
		return Schema;
	}

	FString RenderHelpText(const FString& Domain)
	{
		// Mirrors LuaBinding_Help.cpp so the published tool and help() agree.
		const TArray<FLuaBinding>& All = FLuaBindingRegistry::Get().GetAll();
		if (Domain.IsEmpty())
		{
			TArray<FString> GlobalDomains;
			TArray<FString> AssetDomains;
			for (const FLuaBinding& Binding : All)
			{
				if (Binding.Name == TEXT("Help"))
				{
					continue;
				}
				(Binding.Functions.Num() > 0 ? GlobalDomains : AssetDomains).Add(Binding.Name);
			}
			GlobalDomains.Sort();
			AssetDomains.Sort();

			FString Result = TEXT("=== Global Functions ===\n");
			Result += TEXT("Call neostack_help with {domain} to see signatures and parameters.\n\n");
			for (const FString& Name : GlobalDomains)
			{
				Result += FString::Printf(TEXT("  %s\n"), *Name);
			}
			Result += TEXT("\n=== Asset-Specific Methods ===\n");
			Result += TEXT("These enrich the table returned by open_asset() inside neostack_execute_script.\n\n");
			for (const FString& Name : AssetDomains)
			{
				Result += FString::Printf(TEXT("  %s\n"), *Name);
			}
			return Result;
		}

		for (const FLuaBinding& Binding : All)
		{
			if (!Binding.Name.Equals(Domain, ESearchCase::IgnoreCase))
			{
				continue;
			}
			if (Binding.Functions.Num() == 0)
			{
				return FString::Printf(
					TEXT("'%s' is an asset enrichment: its methods live on the table returned by open_asset(path) (a:help(), a:info(), a:list(...), a:add(...), a:configure(...))."),
					*Binding.Name);
			}
			FString Result = FString::Printf(TEXT("Functions in '%s':\n"), *Binding.Name);
			for (const FLuaFunctionDoc& Func : Binding.Functions)
			{
				Result += FString::Printf(TEXT("\n  %s\n    %s\n"), *Func.Signature, *Func.Description);
				if (!Func.Returns.IsEmpty())
				{
					Result += FString::Printf(TEXT("    Returns: %s\n"), *Func.Returns);
				}
			}
			return Result;
		}
		return FString::Printf(TEXT("Unknown domain '%s'. Call neostack_help without a domain to list them."), *Domain);
	}

	TSharedRef<FJsonObject> BuildSkillList()
	{
		TArray<TSharedPtr<FJsonValue>> Skills;
		for (const FNeoStackSkill& Skill : FNeoStackSkillRegistry::Get().GetAll())
		{
			if (!Skill.IsValid() || IsEpicOriginSkill(Skill))
			{
				continue;
			}
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Skill.Name);
			Entry->SetStringField(TEXT("description"), Skill.Description);
			Entry->SetStringField(TEXT("source"), Skill.SourceId);
			Entry->SetStringField(TEXT("source_display_name"), Skill.SourceDisplayName);
			Entry->SetField(TEXT("tags"), StringArray(Skill.Tags));
			Entry->SetStringField(TEXT("uri"), FString(NSAIEpicMCP::SkillUriPrefix) + Skill.Name);
			Skills.Add(MakeShared<FJsonValueObject>(Entry));
		}
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(TEXT("skills"), Skills);
		Result->SetNumberField(TEXT("count"), Skills.Num());
		return Result;
	}

	bool ReadSkillMarkdown(const FString& SkillName, FString& OutText, FString& OutError)
	{
		FNeoStackSkill Skill;
		if (SkillName.IsEmpty() || !FNeoStackSkillRegistry::Get().FindByName(SkillName, Skill) || !Skill.IsValid())
		{
			OutError = FString::Printf(TEXT("Unknown skill '%s'."), *SkillName);
			return false;
		}
		if (IsEpicOriginSkill(Skill))
		{
			OutError = FString::Printf(TEXT("Skill '%s' originates from Epic AgentSkills and is not re-exported."), *SkillName);
			return false;
		}
		const int64 Size = IFileManager::Get().FileSize(*Skill.SkillMdAbsPath);
		if (Size < 0)
		{
			OutError = FString::Printf(TEXT("Skill file for '%s' is missing on disk."), *SkillName);
			return false;
		}
		if (Size > MaxSkillBytes)
		{
			OutError = FString::Printf(TEXT("Skill file for '%s' exceeds the %lld byte readback limit."), *SkillName, MaxSkillBytes);
			return false;
		}
		if (!FFileHelper::LoadFileToString(OutText, *Skill.SkillMdAbsPath))
		{
			OutError = FString::Printf(TEXT("Skill file for '%s' could not be read."), *SkillName);
			return false;
		}
		return true;
	}

	TSharedRef<FJsonObject> BuildIntegrationList()
	{
		TArray<TSharedPtr<FJsonValue>> Integrations;
		TSet<FString> Seen;

		// Folded integrations first: the manager knows about entries that never loaded.
		for (const FNeoStackIntegrationRuntimeStatus& Status : FNeoStackIntegrationManager::Get().GetStatuses())
		{
			const FString& Id = Status.Descriptor.ExtensionId;
			if (Id.IsEmpty())
			{
				continue;
			}
			Seen.Add(Id.ToLower());
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("extensionId"), Id);
			FNeoStackExtensionDescriptor Descriptor;
			const bool bRegistered = FNeoStackExtensionRegistry::Get().FindExtension(Id, Descriptor);
			Entry->SetStringField(TEXT("displayName"), bRegistered && !Descriptor.DisplayName.IsEmpty() ? Descriptor.DisplayName : Id);
			Entry->SetStringField(TEXT("moduleName"), Status.Descriptor.ModuleName.ToString());
			Entry->SetStringField(TEXT("state"), IntegrationStateName(Status.State));
			Entry->SetBoolField(TEXT("active"), Status.bActive);
			Entry->SetStringField(TEXT("statusMessage"), bRegistered && !Descriptor.StatusMessage.IsEmpty() ? Descriptor.StatusMessage : Status.FailureMessage);
			Entry->SetField(TEXT("tags"), StringArray(bRegistered ? Descriptor.Tags : TArray<FString>()));
			Entry->SetField(TEXT("requiredPlugins"), StringArray(Status.Descriptor.RequiredPlugins));
			Integrations.Add(MakeShared<FJsonValueObject>(Entry));
		}

		// Then anything registered directly (core-owned or third-party extensions).
		for (const FNeoStackExtensionDescriptor& Descriptor : FNeoStackExtensionRegistry::Get().GetAllExtensions())
		{
			if (Descriptor.ExtensionId.IsEmpty() || Seen.Contains(Descriptor.ExtensionId.ToLower()))
			{
				continue;
			}
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("extensionId"), Descriptor.ExtensionId);
			Entry->SetStringField(TEXT("displayName"), Descriptor.DisplayName.IsEmpty() ? Descriptor.ExtensionId : Descriptor.DisplayName);
			Entry->SetStringField(TEXT("moduleName"), Descriptor.ModuleName);
			Entry->SetStringField(TEXT("state"), ExtensionStateName(Descriptor.State));
			Entry->SetBoolField(TEXT("active"), Descriptor.State == ENeoStackExtensionState::Active);
			Entry->SetStringField(TEXT("statusMessage"), Descriptor.StatusMessage);
			Entry->SetField(TEXT("tags"), StringArray(Descriptor.Tags));
			Entry->SetField(TEXT("requiredPlugins"), StringArray({}));
			Integrations.Add(MakeShared<FJsonValueObject>(Entry));
		}

		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(TEXT("integrations"), Integrations);
		Result->SetNumberField(TEXT("count"), Integrations.Num());
		return Result;
	}

	TSharedPtr<FNSAIPublishedTool> MakeNativeTool(const FString& SourceKey, FString& OutError)
	{
		const FString Key = SourceKey.ToLower();
		const FString Name = FEpicMCPPublisher::PublishedNameForKey(Key);

		if (Key == TEXT("help"))
		{
			return FNSAIPublishedTool::MakeNative(
				Key, Name,
				TEXT("NeoStack: list the Lua domains available inside neostack_execute_script, or the signatures of one domain. Read-only."),
				MakeObjectSchema({ MakeTuple(FString(TEXT("domain")), FString(TEXT("string")), FString(TEXT("Optional domain name from the top-level list, e.g. 'Blueprint'."))) }),
				nullptr,
				[](const TSharedPtr<FJsonObject>& Params) -> FModelContextProtocolToolResult
				{
					FString Domain;
					Params->TryGetStringField(TEXT("domain"), Domain);
					return UE::ModelContextProtocol::MakeTextResult(RenderHelpText(Domain.TrimStartAndEnd()));
				});
		}
		if (Key == TEXT("list_skills"))
		{
			TSharedRef<FJsonObject> Output = MakeObjectSchema({
				MakeTuple(FString(TEXT("skills")), FString(TEXT("array")), FString(TEXT("Skill entries {name, description, source, source_display_name, tags[], uri}."))),
				MakeTuple(FString(TEXT("count")), FString(TEXT("number")), FString(TEXT("Number of skills.")))
			});
			return FNSAIPublishedTool::MakeNative(
				Key, Name,
				TEXT("NeoStack: list the Agent Skills (SKILL.md) shipped by NeoStack and its enabled integrations. Read-only. Use neostack_get_skill or the neostack://skills/<name> resource to read one."),
				MakeObjectSchema({}),
				Output,
				[](const TSharedPtr<FJsonObject>&) -> FModelContextProtocolToolResult
				{
					const TSharedRef<FJsonObject> List = BuildSkillList();
					return NSAIEpicMCP::MakeStructuredResult(List, FString::Printf(TEXT("%d NeoStack skill(s) available."), static_cast<int32>(List->GetNumberField(TEXT("count")))));
				});
		}
		if (Key == TEXT("get_skill"))
		{
			return FNSAIPublishedTool::MakeNative(
				Key, Name,
				TEXT("NeoStack: return the full SKILL.md markdown of one NeoStack Agent Skill by name. Read-only."),
				MakeObjectSchema({ MakeTuple(FString(TEXT("name")), FString(TEXT("string")), FString(TEXT("Skill name as listed by neostack_list_skills."))) }, { TEXT("name") }),
				nullptr,
				[](const TSharedPtr<FJsonObject>& Params) -> FModelContextProtocolToolResult
				{
					FString SkillName;
					Params->TryGetStringField(TEXT("name"), SkillName);
					FString Text;
					FString Error;
					if (!ReadSkillMarkdown(SkillName.TrimStartAndEnd(), Text, Error))
					{
						return UE::ModelContextProtocol::MakeErrorResult(Error);
					}
					return UE::ModelContextProtocol::MakeTextResult(Text);
				});
		}
		if (Key == TEXT("list_integrations"))
		{
			TSharedRef<FJsonObject> Output = MakeObjectSchema({
				MakeTuple(FString(TEXT("integrations")), FString(TEXT("array")), FString(TEXT("Entries {extensionId, displayName, moduleName, state, active, statusMessage, tags[], requiredPlugins[]}."))),
				MakeTuple(FString(TEXT("count")), FString(TEXT("number")), FString(TEXT("Number of integrations.")))
			});
			return FNSAIPublishedTool::MakeNative(
				Key, Name,
				TEXT("NeoStack: list NeoStack integrations (folded engine-plugin bridges) with their runtime state. Read-only."),
				MakeObjectSchema({}),
				Output,
				[](const TSharedPtr<FJsonObject>&) -> FModelContextProtocolToolResult
				{
					const TSharedRef<FJsonObject> List = BuildIntegrationList();
					return NSAIEpicMCP::MakeStructuredResult(List, FString::Printf(TEXT("%d NeoStack integration(s)."), static_cast<int32>(List->GetNumberField(TEXT("count")))));
				});
		}
		if (Key == TEXT("status"))
		{
			return FNSAIPublishedTool::MakeNative(
				Key, Name,
				TEXT("NeoStack: coexistence report between NeoStack's MCP server and Epic's MCP server (ports, published tools, port conflict). Read-only."),
				MakeObjectSchema({}),
				nullptr,
				[](const TSharedPtr<FJsonObject>&) -> FModelContextProtocolToolResult
				{
					return NSAIEpicMCP::MakeStructuredResult(NSAIEpicMCPStatus::Build());
				});
		}

		OutError = FString::Printf(TEXT("unknown source key '%s' (known: %s)"), *SourceKey, *FString::Join(FEpicMCPPublisher::GetKnownSourceKeys(), TEXT(", ")));
		return nullptr;
	}
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION

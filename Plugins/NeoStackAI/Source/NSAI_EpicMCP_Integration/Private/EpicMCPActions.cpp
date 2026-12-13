// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#include "EpicMCPActions.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "Async/Async.h"
#include "EpicMCPCommon.h"
#include "EpicMCPConsumer.h"
#include "EpicMCPPublisher.h"
#include "EpicMCPStatus.h"
#include "Misc/Optional.h"

namespace NSAIEpicMCPActions
{
	namespace
	{
		void FinishObject(const FActionComplete& OnComplete, const TSharedRef<FJsonObject>& Object)
		{
			bool bOk = false;
			Object->TryGetBoolField(TEXT("ok"), bOk);
			OnComplete(bOk, MakeShared<FJsonValueObject>(Object));
		}

		/**
		 * Reads a string-or-string-array field. Returns an unset optional when the field is
		 * absent; a present field (array, string, or the empty table Lua's {} becomes) is an
		 * explicit list even when empty. Sets OutError on a wrong type or a non-string element.
		 */
		TOptional<TArray<FString>> ReadStringList(const TSharedPtr<FJsonObject>& Args, const TCHAR* Field, FString& OutError)
		{
			if (!Args->HasField(Field))
			{
				return TOptional<TArray<FString>>();
			}
			TArray<FString> Out;
			const TSharedPtr<FJsonValue> Value = Args->TryGetField(Field);
			if (!Value.IsValid() || Value->IsNull())
			{
				return TOptional<TArray<FString>>();
			}
			switch (Value->Type)
			{
			case EJson::String:
			{
				const FString Single = Value->AsString().TrimStartAndEnd();
				if (!Single.IsEmpty())
				{
					Out.Add(Single);
				}
				return Out;
			}
			case EJson::Array:
			{
				for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
				{
					FString Text;
					if (!Element.IsValid() || !Element->TryGetString(Text))
					{
						OutError = FString::Printf(TEXT("'%s' must be an array of strings."), Field);
						return TOptional<TArray<FString>>();
					}
					Text.TrimStartAndEndInline();
					if (!Text.IsEmpty())
					{
						Out.Add(Text);
					}
				}
				return Out;
			}
			case EJson::Object:
			{
				// NeoLuaJson::LuaToJson serialises an empty Lua table as {}: explicit empty list.
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (Value->TryGetObject(Object) && Object && Object->IsValid() && (*Object)->Values.Num() == 0)
				{
					return Out;
				}
				OutError = FString::Printf(TEXT("'%s' must be an array of strings."), Field);
				return TOptional<TArray<FString>>();
			}
			default:
				OutError = FString::Printf(TEXT("'%s' must be an array of strings."), Field);
				return TOptional<TArray<FString>>();
			}
		}

		/**
		 * Validate-before-dispatch: every known option present in Args must carry its declared
		 * JSON type; the whole call is refused on the first mismatch instead of silently falling
		 * back to a default. Returns the error text or empty when valid.
		 */
		FString ValidateOptions(const TSharedPtr<FJsonObject>& Args)
		{
			struct FTypedKey { const TCHAR* Name; EJson Type; const TCHAR* Expect; };
			static const FTypedKey Keys[] = {
				{ TEXT("action"), EJson::String, TEXT("a string") },
				{ TEXT("tool_name"), EJson::String, TEXT("a string") },
				{ TEXT("uri"), EJson::String, TEXT("a string") },
				{ TEXT("arguments_json"), EJson::String, TEXT("a JSON string") },
				{ TEXT("include_schema"), EJson::Boolean, TEXT("a boolean") },
				{ TEXT("skill_resources"), EJson::Boolean, TEXT("a boolean") },
				{ TEXT("max_bytes"), EJson::Number, TEXT("a number") },
				{ TEXT("timeout_seconds"), EJson::Number, TEXT("a number") },
			};
			for (const FTypedKey& Key : Keys)
			{
				if (!Args->HasField(Key.Name))
				{
					continue;
				}
				const TSharedPtr<FJsonValue> Value = Args->TryGetField(Key.Name);
				if (!Value.IsValid() || Value->IsNull())
				{
					continue;
				}
				if (Value->Type != Key.Type)
				{
					return FString::Printf(TEXT("'%s' must be %s."), Key.Name, Key.Expect);
				}
			}
			if (Args->HasField(TEXT("arguments")))
			{
				const TSharedPtr<FJsonValue> Value = Args->TryGetField(TEXT("arguments"));
				if (Value.IsValid() && !Value->IsNull() && Value->Type != EJson::Object)
				{
					// An empty Lua table also arrives as {} (object), so only non-objects are wrong.
					return TEXT("'arguments' must be an object.");
				}
			}
			double Number = 0.0;
			if (Args->TryGetNumberField(TEXT("max_bytes"), Number) && Number < 0.0)
			{
				return TEXT("'max_bytes' must be >= 0.");
			}
			if (Args->TryGetNumberField(TEXT("timeout_seconds"), Number) && Number < 0.0)
			{
				return TEXT("'timeout_seconds' must be >= 0.");
			}
			return FString();
		}
	}

	const TArray<FString>& ActionNames()
	{
		static const TArray<FString> Names = {
			TEXT("status"), TEXT("list"), TEXT("describe"), TEXT("call"), TEXT("resources"),
			TEXT("read_resource"), TEXT("publish"), TEXT("unpublish"), TEXT("help")
		};
		return Names;
	}

	FString HelpText()
	{
		return TEXT(
			"epic_mcp(action, opts?) - interop with Epic's in-editor MCP server (UE 5.8 ModelContextProtocol plugin).\n"
			"\n"
			"  status                         -> {ok, available, plugin_enabled, module_loaded, engine_version, reason,\n"
			"                                     server_running, port, configured_port, url_path, auto_start, tool_search_enabled,\n"
			"                                     tool_count, published_tools, publish_enabled, resource_provider_registered,\n"
			"                                     neostack_port, neostack_running, port_conflict}\n"
			"  list {include_schema=false}    -> {ok, tools={{name, description, source, execution_allowed, policy_reason?, input_schema?}}}\n"
			"                                    source: epic_meta | tool_library | neostack | other. Discovery is never policy-gated.\n"
			"  describe {tool_name}           -> {ok, name, description, source, input_schema, output_schema?, execution_allowed, policy_reason?}\n"
			"  call {tool_name, arguments?, timeout_seconds?}\n"
			"                                 -> {ok, tool_name, is_error, text, structured?, content, elapsed_seconds, error?}\n"
			"                                    Allow-listed (NeoStack AI - Epic MCP settings), single-flight, timed out by ticker.\n"
			"                                    call_tool and *neostack*/*execute_script* names are refused by default; toolset\n"
			"                                    execution belongs to ue_tool('call') / the ue_toolsets MCP tool.\n"
			"  resources                      -> {ok, resources={{uri, name?, title?, description?, mime_type?, provider}}}\n"
			"  read_resource {uri, max_bytes?}-> {ok, uri, mime_type?, text?, blob_base64?, truncated}\n"
			"  publish {tools?, skill_resources?}\n"
			"                                 -> {ok, published={...}, rejected={{name, reason}}}. Session-only override of the\n"
			"                                    opt-in setting; keys: execute_script, help, list_skills, get_skill, list_integrations, status.\n"
			"                                    tools absent = the configured Published Tools list; tools present (even {}) = exactly\n"
			"                                    that list, so {tools={}, skill_resources=true} registers resources only.\n"
			"                                    Wrongly typed options (include_schema='yes', timeout_seconds='x', arguments=5, ...)\n"
			"                                    refuse the whole call with {ok=false, error}.\n"
			"  unpublish                      -> {ok, removed=n, resource_provider_removed}\n"
			"  help                           -> this text\n"
			"\n"
			"NeoStack's own MCP server (default port 9315) and Epic's (default 8000, path /mcp) are independent; both read\n"
			"-ModelContextProtocolPort=, so status.port_conflict flags a shared port. Epic's server has no bearer auth, which is\n"
			"why publishing defaults to off.");
	}

	void Run(const TSharedPtr<FJsonObject>& InArgs, FActionComplete OnComplete)
	{
		if (!IsInGameThread())
		{
			AsyncTask(ENamedThreads::GameThread, [InArgs, OnComplete = MoveTemp(OnComplete)]() mutable
			{
				Run(InArgs, MoveTemp(OnComplete));
			});
			return;
		}

		const TSharedPtr<FJsonObject> Args = InArgs.IsValid() ? InArgs : MakeShared<FJsonObject>();

		// Refuse the whole call on the first wrongly typed option.
		const FString OptionError = ValidateOptions(Args);
		if (!OptionError.IsEmpty())
		{
			FinishObject(OnComplete, NSAIEpicMCP::MakeErrorObject(OptionError));
			return;
		}

		FString Action;
		Args->TryGetStringField(TEXT("action"), Action);
		Action = Action.TrimStartAndEnd().ToLower();
		if (Action.IsEmpty())
		{
			Action = TEXT("status");
		}

		// Lazy initialization for every action: the module's StartupModule may have run before
		// Epic's ModelContextProtocol module was loaded, and OnPostEngineInit cannot be relied on
		// (it fires before PostEngineInit-phase modules load, LaunchEngineLoop.cpp:4835/4863).
		// Initialize() is idempotent and a no-op while Epic's module is absent.
		{
			FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
			if (!Publisher.IsInitialized())
			{
				Publisher.Initialize();
			}
		}

		if (Action == TEXT("help"))
		{
			OnComplete(true, MakeShared<FJsonValueString>(HelpText()));
			return;
		}
		if (Action == TEXT("status"))
		{
			FinishObject(OnComplete, NSAIEpicMCPStatus::Build());
			return;
		}
		if (Action == TEXT("list"))
		{
			bool bIncludeSchema = false;
			Args->TryGetBoolField(TEXT("include_schema"), bIncludeSchema);
			FinishObject(OnComplete, NSAIEpicMCPConsumer::List(bIncludeSchema));
			return;
		}
		if (Action == TEXT("describe"))
		{
			FString ToolName;
			Args->TryGetStringField(TEXT("tool_name"), ToolName);
			FinishObject(OnComplete, NSAIEpicMCPConsumer::Describe(ToolName.TrimStartAndEnd()));
			return;
		}
		if (Action == TEXT("resources"))
		{
			FinishObject(OnComplete, NSAIEpicMCPConsumer::Resources());
			return;
		}
		if (Action == TEXT("read_resource"))
		{
			FString Uri;
			Args->TryGetStringField(TEXT("uri"), Uri);
			double MaxBytes = 0.0;
			Args->TryGetNumberField(TEXT("max_bytes"), MaxBytes);
			FinishObject(OnComplete, NSAIEpicMCPConsumer::ReadResource(Uri.TrimStartAndEnd(), static_cast<int32>(MaxBytes)));
			return;
		}
		if (Action == TEXT("call"))
		{
			FString ToolName;
			Args->TryGetStringField(TEXT("tool_name"), ToolName);
			TSharedPtr<FJsonObject> Arguments;
			const TSharedPtr<FJsonObject>* ArgumentsObject = nullptr;
			if (Args->TryGetObjectField(TEXT("arguments"), ArgumentsObject) && ArgumentsObject && ArgumentsObject->IsValid())
			{
				Arguments = *ArgumentsObject;
			}
			FString ArgumentsJson;
			if (!Arguments.IsValid() && Args->TryGetStringField(TEXT("arguments_json"), ArgumentsJson) && !ArgumentsJson.IsEmpty())
			{
				const TSharedPtr<FJsonValue> Parsed = NSAIEpicMCP::ParseJsonValue(ArgumentsJson);
				const TSharedPtr<FJsonObject>* ParsedObject = nullptr;
				if (!Parsed.IsValid() || !Parsed->TryGetObject(ParsedObject) || !ParsedObject || !ParsedObject->IsValid())
				{
					FinishObject(OnComplete, NSAIEpicMCP::MakeErrorObject(TEXT("'arguments_json' must be a JSON object.")));
					return;
				}
				Arguments = *ParsedObject;
			}
			double Timeout = 0.0;
			Args->TryGetNumberField(TEXT("timeout_seconds"), Timeout);
			NSAIEpicMCPConsumer::Call(ToolName.TrimStartAndEnd(), Arguments, static_cast<float>(Timeout),
				[OnComplete](const TSharedRef<FJsonObject>& Result)
				{
					FinishObject(OnComplete, Result);
				});
			return;
		}
		if (Action == TEXT("publish"))
		{
			FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
			if (!NSAIEpicMCP::GetEpicModule())
			{
				TSharedRef<FJsonObject> Unavailable = NSAIEpicMCP::MakeErrorObject(
					TEXT("Epic MCP is unavailable: enable the experimental ModelContextProtocol plugin (UE 5.8+) and restart the editor."));
				Unavailable->SetBoolField(TEXT("available"), false);
				FinishObject(OnComplete, Unavailable);
				return;
			}
			// A present 'tools' field (array, string, or empty table) is the explicit list, so
			// {tools={}, skill_resources=true} registers resources without publishing any tool;
			// only an absent field falls back to the configured PublishedTools list.
			FString ToolsError;
			const TOptional<TArray<FString>> RequestedTools = ReadStringList(Args, TEXT("tools"), ToolsError);
			if (!ToolsError.IsEmpty())
			{
				FinishObject(OnComplete, NSAIEpicMCP::MakeErrorObject(ToolsError));
				return;
			}
			Publisher.SetSessionPublishOverride(true);
			TArray<FEpicMCPPublishRejection> Rejected;
			const TArray<FString> Published = RequestedTools.IsSet()
				? Publisher.Publish(RequestedTools.GetValue(), Rejected)
				: Publisher.PublishConfigured(Rejected);
			bool bSkillResources = false;
			Args->TryGetBoolField(TEXT("skill_resources"), bSkillResources);
			if (bSkillResources)
			{
				Publisher.RegisterSkillResourceProvider();
			}
			UE_LOG(LogNSAIEpicMCP, Warning,
				TEXT("epic_mcp('publish'): %d NeoStack tool(s) now served by Epic's MCP server for this session (%s)."),
				Published.Num(), *FString::Join(Published, TEXT(", ")));

			TSharedRef<FJsonObject> Result = NSAIEpicMCP::MakeOkObject();
			TArray<TSharedPtr<FJsonValue>> PublishedValues;
			for (const FString& Name : Published)
			{
				PublishedValues.Add(MakeShared<FJsonValueString>(Name));
			}
			TArray<TSharedPtr<FJsonValue>> RejectedValues;
			for (const FEpicMCPPublishRejection& Rejection : Rejected)
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("name"), Rejection.Name);
				Entry->SetStringField(TEXT("reason"), Rejection.Reason);
				RejectedValues.Add(MakeShared<FJsonValueObject>(Entry));
			}
			Result->SetArrayField(TEXT("published"), PublishedValues);
			Result->SetArrayField(TEXT("rejected"), RejectedValues);
			Result->SetBoolField(TEXT("resource_provider_registered"), Publisher.IsSkillResourceProviderRegistered());
			Result->SetNumberField(TEXT("published_count"), Publisher.GetPublishedCount());
			FinishObject(OnComplete, Result);
			return;
		}
		if (Action == TEXT("unpublish"))
		{
			FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
			const int32 Removed = Publisher.Unpublish();
			const bool bProviderRemoved = Publisher.UnregisterSkillResourceProvider();
			Publisher.SetSessionPublishOverride(false);
			TSharedRef<FJsonObject> Result = NSAIEpicMCP::MakeOkObject();
			Result->SetNumberField(TEXT("removed"), Removed);
			Result->SetBoolField(TEXT("resource_provider_removed"), bProviderRemoved);
			FinishObject(OnComplete, Result);
			return;
		}

		FinishObject(OnComplete, NSAIEpicMCP::MakeErrorObject(FString::Printf(
			TEXT("Unknown epic_mcp action '%s'. Actions: %s."), *Action, *FString::Join(ActionNames(), TEXT(", ")))));
	}
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION

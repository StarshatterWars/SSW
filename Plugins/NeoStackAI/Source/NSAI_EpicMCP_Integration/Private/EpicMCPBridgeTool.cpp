// Copyright 2026 Betide Studio. All Rights Reserved.

#include "EpicMCPBridgeTool.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/EngineVersion.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION
#include "EpicMCPActions.h"
#include "EpicMCPCommon.h"
#endif

FString FEpicMCPBridgeTool::MakeUnavailableJson()
{
	TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetBoolField(TEXT("ok"), false);
	Object->SetBoolField(TEXT("available"), false);
	Object->SetBoolField(TEXT("plugin_enabled"), false);
	Object->SetBoolField(TEXT("module_loaded"), false);
	Object->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
#if WITH_NSAI_EPICMCP_INTEGRATION
	Object->SetStringField(TEXT("reason"), TEXT("The experimental ModelContextProtocol plugin is not enabled in this project."));
#else
	Object->SetStringField(TEXT("reason"), TEXT("Epic MCP interop needs UE 5.8+ with the experimental ModelContextProtocol plugin; this build compiled without it."));
#endif
	Object->SetStringField(TEXT("error"), Object->GetStringField(TEXT("reason")));
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Object, Writer);
	return Out;
}

FString FEpicMCPBridgeTool::GetDescription() const
{
	return TEXT(
		"Interop with Epic's in-editor MCP server (UE 5.8 experimental ModelContextProtocol plugin). "
		"Actions: status (coexistence report: ports, published tools, port conflict), list/describe (discover Epic MCP tools: "
		"list_toolsets/describe_toolset/call_tool meta tools, MCP Tool Library functions, published NeoStack tools), "
		"call (allow-listed execution of an Epic MCP tool; call_tool and NeoStack-owned names are refused, use ue_toolsets for toolsets), "
		"resources/read_resource (Epic MCP resource providers, including neostack://skills/<name>), "
		"publish/unpublish (session-only publication of NeoStack tools into Epic's server), help. "
		"Returns JSON text; 'ok' is false with 'error' on refusal. Requires the ModelContextProtocol plugin; otherwise available=false. "
		"Every action is confirmation-gated because the tool's classification is per tool, not per action, and call/publish/unpublish "
		"mutate what Epic's unauthenticated server runs or serves; discovery without a prompt is available from Lua via epic_mcp('list').");
}

TSharedPtr<FJsonObject> FEpicMCPBridgeTool::GetInputSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();

	auto AddProp = [&Props](const TCHAR* Name, const TCHAR* Type, const TCHAR* Description)
	{
		TSharedPtr<FJsonObject> Prop = MakeShared<FJsonObject>();
		Prop->SetStringField(TEXT("type"), Type);
		Prop->SetStringField(TEXT("description"), Description);
		Props->SetObjectField(Name, Prop);
		return Prop;
	};

	TSharedPtr<FJsonObject> ActionProp = AddProp(TEXT("action"), TEXT("string"),
		TEXT("status | list | describe | call | resources | read_resource | publish | unpublish | help"));
	TArray<TSharedPtr<FJsonValue>> Enum;
	for (const TCHAR* Name : { TEXT("status"), TEXT("list"), TEXT("describe"), TEXT("call"), TEXT("resources"),
		TEXT("read_resource"), TEXT("publish"), TEXT("unpublish"), TEXT("help") })
	{
		Enum.Add(MakeShared<FJsonValueString>(Name));
	}
	ActionProp->SetArrayField(TEXT("enum"), Enum);

	AddProp(TEXT("tool_name"), TEXT("string"), TEXT("Epic MCP tool name for describe/call (case-insensitive)."));
	AddProp(TEXT("arguments"), TEXT("object"), TEXT("Arguments object passed to the Epic tool for call."));
	AddProp(TEXT("uri"), TEXT("string"), TEXT("Resource uri for read_resource, e.g. neostack://skills/neostack-hello."));
	TSharedPtr<FJsonObject> ToolsProp = AddProp(TEXT("tools"), TEXT("array"),
		TEXT("publish: source keys to publish (execute_script, help, list_skills, get_skill, list_integrations, status). Absent = the configured Published Tools list; present (even empty) = exactly this list, so [] with skill_resources=true registers resources only."));
	TSharedPtr<FJsonObject> ToolsItems = MakeShared<FJsonObject>();
	ToolsItems->SetStringField(TEXT("type"), TEXT("string"));
	ToolsProp->SetObjectField(TEXT("items"), ToolsItems);
	AddProp(TEXT("include_schema"), TEXT("boolean"), TEXT("list: include input/output schemas (default false)."));
	AddProp(TEXT("max_bytes"), TEXT("number"), TEXT("read_resource: readback cap (default 262144, max 4194304)."));
	AddProp(TEXT("timeout_seconds"), TEXT("number"), TEXT("call: override the configured caller timeout (1-300)."));
	AddProp(TEXT("skill_resources"), TEXT("boolean"), TEXT("publish: also register the neostack://skills resource provider."));

	Schema->SetObjectField(TEXT("properties"), Props);
	TArray<TSharedPtr<FJsonValue>> Required;
	Required.Add(MakeShared<FJsonValueString>(TEXT("action")));
	Schema->SetArrayField(TEXT("required"), Required);
	return Schema;
}

void FEpicMCPBridgeTool::Execute(const TSharedPtr<FJsonObject>& Args, const FResultCallback& OnComplete)
{
#if WITH_NSAI_EPICMCP_INTEGRATION
	NSAIEpicMCPActions::Run(Args, [OnComplete](bool bOk, const TSharedRef<FJsonValue>& Result)
	{
		FString Text;
		if (Result->Type == EJson::String)
		{
			Text = Result->AsString();
		}
		else if (Result->Type == EJson::Object)
		{
			Text = NSAIEpicMCP::SerializeJson(Result->AsObject().ToSharedRef());
		}
		else
		{
			Text = NSAIEpicMCP::SerializeJsonValue(Result);
		}
		OnComplete(bOk ? FToolResult::Ok(Text) : FToolResult::Fail(Text));
	});
#else
	OnComplete(FToolResult::Fail(MakeUnavailableJson()));
#endif
}

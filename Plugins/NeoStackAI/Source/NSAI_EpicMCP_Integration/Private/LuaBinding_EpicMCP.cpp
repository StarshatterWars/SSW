// Copyright 2026 Betide Studio. All Rights Reserved.
//
// epic_mcp(action, opts?) -> table | string
// Async Lua facade over the same action dispatcher as the epic_mcp MCP tool. The
// coroutine yields through AwaitAsync while an Epic tool runs, so the editor never
// blocks; cancelling the script drops the continuation and the consumer's ticker
// timeout still releases the single-flight guard.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "EpicMCPExtensionBinding.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EpicMCPActions.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/LuaJsonConvert.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	int EpicMCPLuaCFunc(lua_State* L)
	{
		if (!lua_isstring(L, 1))
		{
			return luaL_error(L, "epic_mcp(action, opts?) requires an action string");
		}

		TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		if (lua_istable(L, 2))
		{
			Args = NeoLuaJson::LuaTableToJsonObject(L, 2);
		}
		else if (lua_isstring(L, 2))
		{
			// Positional convenience: epic_mcp("describe", "list_toolsets") / epic_mcp("read_resource", uri).
			const FString Action = FString(UTF8_TO_TCHAR(lua_tostring(L, 1))).ToLower();
			const TCHAR* Key = Action == TEXT("read_resource") ? TEXT("uri") : TEXT("tool_name");
			Args->SetStringField(Key, UTF8_TO_TCHAR(lua_tostring(L, 2)));
		}
		Args->SetStringField(TEXT("action"), UTF8_TO_TCHAR(lua_tostring(L, 1)));

		return UE::NeoStack::Lua::AwaitAsync(L,
			[Args](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				NSAIEpicMCPActions::Run(Args,
					[Continuation = MoveTemp(Continuation)](bool bOk, const TSharedRef<FJsonValue>& Result) mutable
					{
						const TSharedPtr<FJsonValue> Held = Result;
						Continuation([bOk, Held](lua_State* CoroL) -> int
						{
							if (Held->Type == EJson::String)
							{
								lua_pushstring(CoroL, TCHAR_TO_UTF8(*Held->AsString()));
								return 1;
							}
							NeoLuaJson::PushJson(CoroL, Held);
							if (lua_istable(CoroL, -1))
							{
								lua_pushboolean(CoroL, bOk);
								lua_setfield(CoroL, -2, "ok");
								return 1;
							}
							lua_pop(CoroL, 1);
							lua_createtable(CoroL, 0, 2);
							lua_pushboolean(CoroL, bOk);
							lua_setfield(CoroL, -2, "ok");
							lua_pushstring(CoroL, TCHAR_TO_UTF8(*Held->AsString()));
							lua_setfield(CoroL, -2, bOk ? "result" : "error");
							return 1;
						});
					});
			});
	}
}

namespace NSAIEpicMCPExtension
{
	const TArray<FLuaFunctionDoc>& GetEpicMCPLuaDocs()
	{
		static const TArray<FLuaFunctionDoc> Docs = {
			{ TEXT("epic_mcp(\"status\")"),
			  TEXT("Coexistence report between NeoStack's MCP server and Epic's UE 5.8 ModelContextProtocol server: "
			       "available, plugin_enabled, module_loaded, engine_version, reason, server_running, port, configured_port, "
			       "url_path, auto_start, tool_search_enabled, tool_count, published_tools, publish_enabled, "
			       "resource_provider_registered, neostack_port, neostack_running, port_conflict. Works (available=false) "
			       "when the plugin is disabled."),
			  TEXT("table") },
			{ TEXT("epic_mcp(\"list\", {include_schema=false}?)"),
			  TEXT("Discovery over Epic's registered MCP tools: {name, description, source=epic_meta|tool_library|neostack|other, "
			       "execution_allowed, policy_reason?, input_schema?, output_schema?}. Never policy-gated. This is Epic's flat "
			       "MCP tool list, not toolset enumeration (use ue_tool('list') for toolsets)."),
			  TEXT("table {ok, available, tools, count}") },
			{ TEXT("epic_mcp(\"describe\", {tool_name=string})"),
			  TEXT("One Epic MCP tool with its full input/output JSON schema and NeoStack's execution verdict. tool_name is case-insensitive."),
			  TEXT("table {ok, name, description, source, input_schema, output_schema?, execution_allowed, policy_reason?}") },
			{ TEXT("epic_mcp(\"call\", {tool_name=string, arguments=table?, timeout_seconds=number?})"),
			  TEXT("Async allow-listed execution of an Epic MCP tool (NeoStack AI - Epic MCP settings; defaults allow only "
			       "list_toolsets and describe_toolset). call_tool and *neostack*/*execute_script* names are refused: toolset "
			       "execution belongs to ue_tool('call'). Single-flight with ue_toolsets; a ticker timeout requests CancelAsync."),
			  TEXT("table {ok, tool_name, is_error, text, structured?, content, elapsed_seconds, error?, policy_reason?}") },
			{ TEXT("epic_mcp(\"resources\")"),
			  TEXT("Lists every Epic MCP resource provider's descriptors, including neostack://skills/<name> when the NeoStack provider is registered."),
			  TEXT("table {ok, resources={{uri, name?, title?, description?, mime_type?, provider=neostack|other}}, count, provider_count}") },
			{ TEXT("epic_mcp(\"read_resource\", {uri=string, max_bytes=number?})"),
			  TEXT("Reads a listed resource through its owning provider with bounded readback (default 256 KB, max 4 MB)."),
			  TEXT("table {ok, uri, mime_type?, text?, blob_base64?, truncated, provider}") },
			{ TEXT("epic_mcp(\"publish\", {tools={\"execute_script\", ...}?, skill_resources=bool?})"),
			  TEXT("Session-only override of the opt-in publish setting: adds neostack_<key> tools to Epic's server "
			       "(keys: execute_script, help, list_skills, get_skill, list_integrations, status) and optionally the "
			       "neostack://skills resource provider. tools absent = the configured Published Tools list; tools present "
			       "(even {}) = exactly that list, so {tools={}, skill_resources=true} registers resources only. Epic's server "
			       "has no bearer auth; publish deliberately. Wrongly typed options refuse the whole call."),
			  TEXT("table {ok, published, rejected={{name, reason}}, resource_provider_registered, published_count}") },
			{ TEXT("epic_mcp(\"unpublish\")"),
			  TEXT("Removes every NeoStack-published tool and the skill resource provider from Epic's server and clears the session override."),
			  TEXT("table {ok, removed, resource_provider_removed}") },
			{ TEXT("epic_mcp(\"help\")"),
			  TEXT("Action reference for epic_mcp as a string (also available through help('EpicMCP'))."),
			  TEXT("string") }
		};
		return Docs;
	}

	void BindEpicMCPLua(sol::state& Lua, FLuaSessionData& /*Session*/)
	{
		lua_State* L = Lua.lua_state();
		lua_pushcclosure(L, &EpicMCPLuaCFunc, 0);
		lua_setglobal(L, "epic_mcp");
	}
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION

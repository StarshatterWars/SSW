// Copyright 2026 Betide Studio. All Rights Reserved.
//
// ue_tool(action, opts?) -> table
// Async Lua facade over the same hardened FUEToolsetsBridgeTool used by MCP.
// Await cancellation drops the continuation only; UE 5.8 does not expose
// cancellation for the underlying ToolsetRegistry future.

#include "Lua/LuaBindingRegistry.h"

#ifndef WITH_UE_TOOLSET_REGISTRY
#define WITH_UE_TOOLSET_REGISTRY 0
#endif

#if WITH_UE_TOOLSET_REGISTRY

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tools/UEToolsetsBridgeTool.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	TSharedPtr<FJsonValue> LuaToJson(lua_State* L, int32 Index, int32 Depth = 0)
	{
		if (Depth > 32)
		{
			return MakeShared<FJsonValueNull>();
		}
		Index = lua_absindex(L, Index);
		switch (lua_type(L, Index))
		{
		case LUA_TNIL:
			return MakeShared<FJsonValueNull>();
		case LUA_TBOOLEAN:
			return MakeShared<FJsonValueBoolean>(lua_toboolean(L, Index) != 0);
		case LUA_TNUMBER:
			return MakeShared<FJsonValueNumber>(lua_tonumber(L, Index));
		case LUA_TSTRING:
			return MakeShared<FJsonValueString>(UTF8_TO_TCHAR(lua_tostring(L, Index)));
		case LUA_TTABLE:
			break;
		default:
			return MakeShared<FJsonValueString>(
				FString::Printf(TEXT("<unsupported Lua %s>"), UTF8_TO_TCHAR(luaL_typename(L, Index))));
		}

		const int32 ArrayLength = static_cast<int32>(lua_rawlen(L, Index));
		bool bArray = ArrayLength > 0;
		if (bArray)
		{
			int32 Count = 0;
			lua_pushnil(L);
			while (lua_next(L, Index) != 0)
			{
				if (!lua_isinteger(L, -2))
				{
					bArray = false;
				}
				++Count;
				lua_pop(L, 1);
			}
			bArray = bArray && Count == ArrayLength;
		}

		if (bArray)
		{
			TArray<TSharedPtr<FJsonValue>> Values;
			Values.Reserve(ArrayLength);
			for (int32 ArrayIndex = 1; ArrayIndex <= ArrayLength; ++ArrayIndex)
			{
				lua_rawgeti(L, Index, ArrayIndex);
				Values.Add(LuaToJson(L, -1, Depth + 1));
				lua_pop(L, 1);
			}
			return MakeShared<FJsonValueArray>(MoveTemp(Values));
		}

		TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
		lua_pushnil(L);
		while (lua_next(L, Index) != 0)
		{
			if (lua_type(L, -2) == LUA_TSTRING)
			{
				Object->SetField(UTF8_TO_TCHAR(lua_tostring(L, -2)), LuaToJson(L, -1, Depth + 1));
			}
			lua_pop(L, 1);
		}
		return MakeShared<FJsonValueObject>(Object);
	}

	void PushJson(lua_State* L, const TSharedPtr<FJsonValue>& Value, int32 Depth = 0)
	{
		if (!Value.IsValid() || Depth > 32)
		{
			lua_pushnil(L);
			return;
		}
		switch (Value->Type)
		{
		case EJson::Null:
			lua_pushnil(L);
			break;
		case EJson::String:
		{
			FString String;
			Value->TryGetString(String);
			lua_pushstring(L, TCHAR_TO_UTF8(*String));
			break;
		}
		case EJson::Number:
		{
			double Number = 0.0;
			Value->TryGetNumber(Number);
			lua_pushnumber(L, Number);
			break;
		}
		case EJson::Boolean:
		{
			bool bValue = false;
			Value->TryGetBool(bValue);
			lua_pushboolean(L, bValue);
			break;
		}
		case EJson::Array:
		{
			const TArray<TSharedPtr<FJsonValue>>& Array = Value->AsArray();
			lua_createtable(L, Array.Num(), 0);
			for (int32 Index = 0; Index < Array.Num(); ++Index)
			{
				PushJson(L, Array[Index], Depth + 1);
				lua_rawseti(L, -2, Index + 1);
			}
			break;
		}
		case EJson::Object:
		{
			lua_newtable(L);
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Value->AsObject()->Values)
			{
				PushJson(L, Pair.Value, Depth + 1);
				lua_setfield(L, -2, TCHAR_TO_UTF8(*Pair.Key));
			}
			break;
		}
		default:
			lua_pushnil(L);
			break;
		}
	}

	void CopyStringField(lua_State* L, int32 TableIndex, const char* Key, const TSharedPtr<FJsonObject>& Args)
	{
		lua_getfield(L, TableIndex, Key);
		if (lua_isstring(L, -1))
		{
			Args->SetStringField(UTF8_TO_TCHAR(Key), UTF8_TO_TCHAR(lua_tostring(L, -1)));
		}
		lua_pop(L, 1);
	}

	int UEToolLuaCFunc(lua_State* L)
	{
		if (!lua_isstring(L, 1))
		{
			return luaL_error(L, "ue_tool(action, opts?) requires an action string");
		}

		TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("action"), UTF8_TO_TCHAR(lua_tostring(L, 1)));
		if (lua_istable(L, 2))
		{
			const int32 OptsIndex = lua_absindex(L, 2);
			for (const char* Key : { "toolset_name", "tool_name", "arguments_json", "skill_path" })
			{
				CopyStringField(L, OptsIndex, Key, Args);
			}
			for (const char* Key : { "arguments", "skill_paths" })
			{
				lua_getfield(L, OptsIndex, Key);
				if (lua_istable(L, -1))
				{
					Args->SetField(UTF8_TO_TCHAR(Key), LuaToJson(L, -1));
				}
				lua_pop(L, 1);
			}
		}
		else if (lua_isstring(L, 2))
		{
			const FString Action = Args->GetStringField(TEXT("action"));
			Args->SetStringField(
				Action.Equals(TEXT("describe"), ESearchCase::IgnoreCase) ? TEXT("toolset_name") : TEXT("skill_path"),
				UTF8_TO_TCHAR(lua_tostring(L, 2)));
		}

		TSharedRef<FUEToolsetsBridgeTool> Tool = MakeShared<FUEToolsetsBridgeTool>();
		return UE::NeoStack::Lua::AwaitAsync(L,
			[Tool, Args](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				Tool->Execute(Args,
					[Tool, Continuation = MoveTemp(Continuation)](const FToolResult& Result) mutable
					{
						const bool bSuccess = Result.bSuccess;
						const FString Output = Result.Output;
						Continuation([bSuccess, Output](lua_State* CoroL) -> int
						{
							TSharedPtr<FJsonValue> Parsed;
							const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Output);
							if (FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid())
							{
								PushJson(CoroL, Parsed);
								if (lua_istable(CoroL, -1))
								{
									lua_pushboolean(CoroL, bSuccess);
									lua_setfield(CoroL, -2, "ok");
								}
								return 1;
							}

							lua_createtable(CoroL, 0, 2);
							lua_pushboolean(CoroL, bSuccess);
							lua_setfield(CoroL, -2, "ok");
							lua_pushstring(CoroL, TCHAR_TO_UTF8(*Output));
							lua_setfield(CoroL, -2, bSuccess ? "result" : "error");
							return 1;
						});
					});
			});
	}
}

static TArray<FLuaFunctionDoc> UEToolsetsDocs = {
	{ TEXT("ue_tool(action, opts?)"),
	  TEXT("Async UE 5.8 ToolsetRegistry access. Read-only actions: 'list', 'describe', 'schemas', "
	       "'skill_list', 'skill_details'. 'call' uses opts={toolset_name, tool_name, arguments={...}} "
	       "and is restricted by NeoStack's curated allow/block policy. UAgentSkill assets remain "
	       "separate from filesystem SKILL.md files. Returns a structured Lua table."),
	  TEXT("table") }
};

REGISTER_LUA_BINDING(UEToolsets, UEToolsetsDocs,
[](sol::state& Lua, FLuaSessionData&)
{
	lua_State* L = Lua.lua_state();
	lua_pushcclosure(L, &UEToolLuaCFunc, 0);
	lua_setglobal(L, "ue_tool");
});

#endif // WITH_UE_TOOLSET_REGISTRY

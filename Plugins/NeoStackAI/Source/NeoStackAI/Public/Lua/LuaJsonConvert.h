// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Header-only Lua <-> FJsonValue conversion shared by integration modules.
//
// Optional modules that bridge JSON-shaped engine APIs include this header.
//
// Usage:
//   TSharedPtr<FJsonValue> Value = NeoLuaJson::LuaToJson(L, 2);
//   NeoLuaJson::PushJson(L, Value);          // pushes one Lua value
//   NeoLuaJson::PushJsonObject(L, Object);   // pushes a Lua table

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NeoLuaJson
{
	/** Maximum nesting honoured in either direction; deeper values become null. */
	constexpr int32 MaxDepth = 32;

	/**
	 * Convert the Lua value at Index into a JSON value.
	 * Tables whose keys are exactly 1..n become arrays; every other table becomes
	 * an object keyed by its string keys (non-string keys are dropped).
	 * Functions, userdata and threads become descriptive strings, never errors.
	 */
	inline TSharedPtr<FJsonValue> LuaToJson(lua_State* L, int32 Index, int32 Depth = 0)
	{
		if (Depth > MaxDepth)
		{
			return MakeShared<FJsonValueNull>();
		}
		Index = lua_absindex(L, Index);
		switch (lua_type(L, Index))
		{
		case LUA_TNIL:
		case LUA_TNONE:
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

	/** Convert the Lua table at Index into a JSON object (an empty object when it is not a table). */
	inline TSharedRef<FJsonObject> LuaTableToJsonObject(lua_State* L, int32 Index)
	{
		if (!lua_istable(L, Index))
		{
			return MakeShared<FJsonObject>();
		}
		const TSharedPtr<FJsonValue> Value = LuaToJson(L, Index);
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Value.IsValid() && Value->TryGetObject(Object) && Object && Object->IsValid())
		{
			return Object->ToSharedRef();
		}
		// A sequence table has no string keys; expose it under "items" so nothing is lost.
		TSharedRef<FJsonObject> Wrapped = MakeShared<FJsonObject>();
		Wrapped->SetField(TEXT("items"), Value);
		return Wrapped;
	}

	/** Push one Lua value mirroring Value. Null and invalid values push nil. */
	inline void PushJson(lua_State* L, const TSharedPtr<FJsonValue>& Value, int32 Depth = 0)
	{
		if (!Value.IsValid() || Depth > MaxDepth)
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

	/** Push a Lua table mirroring Object (an empty table when Object is invalid). */
	inline void PushJsonObject(lua_State* L, const TSharedPtr<FJsonObject>& Object)
	{
		if (!Object.IsValid())
		{
			lua_newtable(L);
			return;
		}
		PushJson(L, MakeShared<FJsonValueObject>(Object));
	}
}

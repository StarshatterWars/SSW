// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Lua <-> FJson conversion helpers shared by the Epic toolsets bindings.

#pragma once

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIEpicToolsetsLua
{
	inline TSharedPtr<FJsonValue> LuaToJson(lua_State* L, int32 Index, int32 Depth = 0)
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

	inline void PushJson(lua_State* L, const TSharedPtr<FJsonValue>& Value, int32 Depth = 0)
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

	/** Push an object as a Lua table and return it as a sol::object for a set_function return. */
	inline sol::object JsonToLua(sol::state_view Lua, const TSharedPtr<FJsonObject>& Object)
	{
		lua_State* L = Lua.lua_state();
		// TSharedRef has no nullptr conversion, so build the TSharedPtr<FJsonValue> explicitly.
		TSharedPtr<FJsonValue> Value;
		if (Object.IsValid())
		{
			Value = MakeShared<FJsonValueObject>(Object);
		}
		PushJson(L, Value);
		sol::object Result = sol::stack::pop<sol::object>(L);
		return Result;
	}

	/** Convert a sol table (or nil) to a JSON object; non-table input yields an empty object. */
	inline TSharedPtr<FJsonObject> LuaTableToJsonObject(sol::state_view Lua, const sol::object& Table)
	{
		if (!Table.valid() || Table.get_type() != sol::type::table)
		{
			return MakeShared<FJsonObject>();
		}
		lua_State* L = Lua.lua_state();
		Table.push(L);
		const TSharedPtr<FJsonValue> Value = LuaToJson(L, -1);
		lua_pop(L, 1);
		if (Value.IsValid() && Value->Type == EJson::Object)
		{
			return Value->AsObject();
		}
		return MakeShared<FJsonObject>();
	}

	inline FString JsonObjectToString(const TSharedPtr<FJsonObject>& Object, bool bPretty = false)
	{
		FString Output;
		if (!Object.IsValid())
		{
			return Output;
		}
		if (bPretty)
		{
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Output);
			FJsonSerializer::Serialize(Object.ToSharedRef(), Writer);
		}
		else
		{
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output);
			FJsonSerializer::Serialize(Object.ToSharedRef(), Writer);
		}
		return Output;
	}

	inline TSharedPtr<FJsonObject> ParseJsonObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
		{
			return nullptr;
		}
		return Object;
	}

	inline TSharedPtr<FJsonObject> MakeErrorJson(const FString& Error, const FString& Code = FString())
	{
		TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetBoolField(TEXT("ok"), false);
		Result->SetStringField(TEXT("error"), Error);
		if (!Code.IsEmpty())
		{
			Result->SetStringField(TEXT("code"), Code);
		}
		return Result;
	}

	inline TSharedPtr<FJsonObject> MakeOk()
	{
		TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetBoolField(TEXT("ok"), true);
		return Result;
	}

	/**
	 * True when Field is a JSON array, or an empty JSON object. LuaToJson turns an
	 * empty Lua table ({}) into an empty object because lua_rawlen == 0, so a
	 * caller passing `files = {}` must be accepted as an empty list, not refused
	 * as "not an array". ReadStringArray already yields an empty list for the
	 * object case.
	 */
	inline bool IsArrayOrEmptyTable(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		if (!Object.IsValid())
		{
			return false;
		}
		if (Object->HasTypedField<EJson::Array>(Field))
		{
			return true;
		}
		return Object->HasTypedField<EJson::Object>(Field) && Object->GetObjectField(Field)->Values.Num() == 0;
	}

	inline TArray<FString> ReadStringArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		TArray<FString> Result;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object.IsValid() && Object->TryGetArrayField(Field, Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				FString String;
				if (Value.IsValid() && Value->TryGetString(String) && !String.IsEmpty())
				{
					Result.AddUnique(String);
				}
			}
		}
		return Result;
	}

	/**
	 * Strict typed reads. FJsonObject::TryGetBoolField / TryGetStringField accept
	 * the wrong JSON type (TJsonValueString::TryGetBool returns Value.ToBool(),
	 * JsonValue.h:493-497; numbers and booleans stringify through TryGetString),
	 * so a Lua caller passing allow_skill_write_through="yes" would slip through
	 * "validate before mutate". These only succeed when the field carries the
	 * exact JSON type; a missing field leaves Out untouched and returns true.
	 * On a type mismatch OutError names the field and the expected type.
	 */
	inline bool ReadBoolOpt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, bool& Out, FString& OutError)
	{
		if (!Object.IsValid() || !Object->HasField(Field))
		{
			return true;
		}
		if (!Object->HasTypedField<EJson::Boolean>(Field))
		{
			OutError = FString::Printf(TEXT("%s must be a boolean (true/false)."), Field);
			return false;
		}
		Out = Object->GetBoolField(Field);
		return true;
	}

	inline bool ReadStringOpt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FString& Out, FString& OutError)
	{
		if (!Object.IsValid() || !Object->HasField(Field))
		{
			return true;
		}
		if (!Object->HasTypedField<EJson::String>(Field))
		{
			OutError = FString::Printf(TEXT("%s must be a string."), Field);
			return false;
		}
		Out = Object->GetStringField(Field);
		return true;
	}

	/** Array (or empty table) of strings; any non-string element refuses the whole field. */
	inline bool ReadStringArrayOpt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TArray<FString>& Out, FString& OutError)
	{
		if (!Object.IsValid() || !Object->HasField(Field))
		{
			return true;
		}
		if (!IsArrayOrEmptyTable(Object, Field))
		{
			OutError = FString::Printf(TEXT("%s must be an array of strings."), Field);
			return false;
		}
		Out.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object->TryGetArrayField(Field, Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				if (!Value.IsValid() || Value->Type != EJson::String)
				{
					OutError = FString::Printf(TEXT("%s must contain only strings."), Field);
					return false;
				}
				const FString String = Value->AsString();
				if (!String.IsEmpty())
				{
					Out.AddUnique(String);
				}
			}
		}
		return true;
	}

	inline void SetStringArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, const TArray<FString>& Values)
	{
		TArray<TSharedPtr<FJsonValue>> Array;
		for (const FString& Value : Values)
		{
			Array.Add(MakeShared<FJsonValueString>(Value));
		}
		Object->SetArrayField(Field, MoveTemp(Array));
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION

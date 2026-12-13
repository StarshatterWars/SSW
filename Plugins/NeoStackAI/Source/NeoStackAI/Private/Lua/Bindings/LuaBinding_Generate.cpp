// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Asynchronous NeoStack Cloud media jobs: submit returns immediately with a job
// id; results are polled.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/NeoLuaState.h"
#include "Lua/LuaStr.h"
#include "MediaGenerationClient.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

static TArray<FLuaFunctionDoc> GenerateDocs = {
	{ TEXT("generate(opts)"),
	  TEXT("Manage durable NeoStack Cloud media jobs. "
	       "action='models' lists available image, 3D, and audio models; "
	       "action='submit' requires model and input; action='list' restores recent jobs; "
	       "action='status' and action='cancel' require job_id. Submission returns immediately "
	       "with a durable job id. Use Studio or status checks to follow long-running work."),
	  TEXT("Gateway response table containing data, jobs, or job; failures return {status='FAILED', error}.") },
};

namespace
{
	constexpr int32 MaxTableDepth = 32;

	TSharedRef<FJsonObject> TableToJson(const sol::table& Table, int32 Depth = 0)
	{
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		if (Depth > MaxTableDepth)
		{
			return Json;
		}
		for (const auto& Pair : Table)
		{
			if (!Pair.first.is<std::string>())
			{
				continue;
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			if (Pair.second.is<std::string>())
			{
				Json->SetStringField(Key, NeoLuaStr::ToFString(Pair.second.as<std::string>()));
			}
			else if (Pair.second.is<bool>())
			{
				Json->SetBoolField(Key, Pair.second.as<bool>());
			}
			else if (Pair.second.is<double>())
			{
				Json->SetNumberField(Key, Pair.second.as<double>());
			}
			else if (Pair.second.is<int>())
			{
				Json->SetNumberField(Key, Pair.second.as<int>());
			}
			else if (Pair.second.is<sol::table>())
			{
				const sol::table Child = Pair.second.as<sol::table>();
				bool bArray = true;
				int32 Expected = 1;
				for (const auto& ChildPair : Child)
				{
					if (!ChildPair.first.is<int>() || ChildPair.first.as<int>() != Expected++)
					{
						bArray = false;
						break;
					}
				}
				if (bArray)
				{
					TArray<TSharedPtr<FJsonValue>> Values;
					for (const auto& ChildPair : Child)
					{
						if (ChildPair.second.is<std::string>())
							Values.Add(MakeShared<FJsonValueString>(NeoLuaStr::ToFString(ChildPair.second.as<std::string>())));
						else if (ChildPair.second.is<bool>())
							Values.Add(MakeShared<FJsonValueBoolean>(ChildPair.second.as<bool>()));
						else if (ChildPair.second.is<double>())
							Values.Add(MakeShared<FJsonValueNumber>(ChildPair.second.as<double>()));
						else if (ChildPair.second.is<int>())
							Values.Add(MakeShared<FJsonValueNumber>(ChildPair.second.as<int>()));
						else if (ChildPair.second.is<sol::table>())
							Values.Add(MakeShared<FJsonValueObject>(TableToJson(ChildPair.second.as<sol::table>(), Depth + 1)));
					}
					Json->SetArrayField(Key, Values);
				}
				else
				{
					Json->SetObjectField(Key, TableToJson(Child, Depth + 1));
				}
			}
		}
		return Json;
	}

	void PushJsonValue(lua_State* L, const TSharedPtr<FJsonValue>& Value);

	void PushJsonObject(lua_State* L, const TSharedPtr<FJsonObject>& Object)
	{
		lua_newtable(L);
		if (!Object.IsValid())
		{
			return;
		}
		for (const auto& Pair : Object->Values)
		{
			lua_pushstring(L, TCHAR_TO_UTF8(*Pair.Key));
			PushJsonValue(L, Pair.Value);
			lua_settable(L, -3);
		}
	}

	void PushJsonValue(lua_State* L, const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid() || Value->IsNull())
		{
			lua_pushnil(L);
			return;
		}
		switch (Value->Type)
		{
		case EJson::String:
			lua_pushstring(L, TCHAR_TO_UTF8(*Value->AsString()));
			break;
		case EJson::Number:
			lua_pushnumber(L, Value->AsNumber());
			break;
		case EJson::Boolean:
			lua_pushboolean(L, Value->AsBool());
			break;
		case EJson::Array:
		{
			lua_newtable(L);
			int32 Index = 1;
			for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
			{
				PushJsonValue(L, Item);
				lua_rawseti(L, -2, Index++);
			}
			break;
		}
		case EJson::Object:
			PushJsonObject(L, Value->AsObject());
			break;
		default:
			lua_pushnil(L);
			break;
		}
	}

	int PushFailure(lua_State* L, const FString& Error)
	{
		lua_newtable(L);
		lua_pushstring(L, "FAILED");
		lua_setfield(L, -2, "status");
		lua_pushstring(L, TCHAR_TO_UTF8(*Error));
		lua_setfield(L, -2, "error");
		return 1;
	}

	int PushGatewayResponse(lua_State* L, bool bOk, const FString& Json, const FString& Error)
	{
		if (!bOk)
		{
			return PushFailure(L, Error);
		}
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
		{
			return PushFailure(L, TEXT("NeoStack Cloud returned invalid JSON."));
		}
		PushJsonObject(L, Object);
		return 1;
	}

	using FStartRequest = TFunction<void(FMediaGenerationClient::FResponse)>;

	int AwaitGateway(lua_State* L, FStartRequest Start)
	{
		return UE::NeoStack::Lua::AwaitAsync(
			L,
			[Start = MoveTemp(Start)](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				Start(
					[Continuation = MoveTemp(Continuation)](
						bool bOk,
						const FString& Json,
						const FString& Error) mutable
					{
						Continuation(
							[bOk, Json, Error](lua_State* CoroL)
							{
								return PushGatewayResponse(CoroL, bOk, Json, Error);
							});
					});
			});
	}

	int GenerateLuaCFunc(lua_State* L)
	{
		if (lua_gettop(L) < 1 || !lua_istable(L, 1))
		{
			return PushFailure(L, TEXT("generate(opts): opts must be a table"));
		}
		const sol::table Options(L, 1);
		const FString Action = NeoLuaStr::ToFString(Options.get_or<std::string>("action", ""));

		if (Action.Equals(TEXT("models"), ESearchCase::IgnoreCase))
		{
			return AwaitGateway(L, [](FMediaGenerationClient::FResponse Done)
			{
				FMediaGenerationClient::Get().FetchModels(MoveTemp(Done));
			});
		}
		if (Action.Equals(TEXT("list"), ESearchCase::IgnoreCase))
		{
			return AwaitGateway(L, [](FMediaGenerationClient::FResponse Done)
			{
				FMediaGenerationClient::Get().ListJobs(MoveTemp(Done));
			});
		}

		const FString JobId = NeoLuaStr::ToFString(Options.get_or<std::string>("job_id", ""));
		if (Action.Equals(TEXT("status"), ESearchCase::IgnoreCase))
		{
			if (JobId.IsEmpty()) return PushFailure(L, TEXT("job_id is required"));
			return AwaitGateway(L, [JobId](FMediaGenerationClient::FResponse Done)
			{
				FMediaGenerationClient::Get().GetJob(JobId, MoveTemp(Done));
			});
		}
		if (Action.Equals(TEXT("cancel"), ESearchCase::IgnoreCase))
		{
			if (JobId.IsEmpty()) return PushFailure(L, TEXT("job_id is required"));
			return AwaitGateway(L, [JobId](FMediaGenerationClient::FResponse Done)
			{
				FMediaGenerationClient::Get().CancelJob(JobId, MoveTemp(Done));
			});
		}
		if (Action.Equals(TEXT("submit"), ESearchCase::IgnoreCase))
		{
			const FString Model = NeoLuaStr::ToFString(Options.get_or<std::string>("model", ""));
			if (Model.IsEmpty()) return PushFailure(L, TEXT("model is required"));
			const sol::object InputObject = Options["input"];
			if (!InputObject.is<sol::table>()) return PushFailure(L, TEXT("input must be a table"));
			const TSharedRef<FJsonObject> Input = TableToJson(InputObject.as<sol::table>());
			return AwaitGateway(L, [Model, Input](FMediaGenerationClient::FResponse Done)
			{
				FMediaGenerationClient::Get().SubmitJob(Model, Input, MoveTemp(Done));
			});
		}
		return PushFailure(L, TEXT("action must be models, submit, list, status, or cancel"));
	}
}

REGISTER_LUA_BINDING(Generate, GenerateDocs,
[](sol::state& Lua, FLuaSessionData&)
{
	lua_pushcfunction(Lua.lua_state(), &GenerateLuaCFunc);
	lua_setglobal(Lua.lua_state(), "generate");
});

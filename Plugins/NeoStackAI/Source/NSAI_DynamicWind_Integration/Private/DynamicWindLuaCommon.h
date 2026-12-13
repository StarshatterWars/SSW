// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Small sol2 helpers shared by the two Dynamic Wind Lua binding files.
// Every reader is strict: a wrong type is an error string, never a default.
#pragma once

#ifndef WITH_NSAI_DYNAMICWIND_INTEGRATION
#define WITH_NSAI_DYNAMICWIND_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICWIND_INTEGRATION

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIDynamicWindLua
{
	inline std::string Str(const FString& S) { return NeoLuaStr::ToStdString(S); }

	inline sol::table Fail(sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Message)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Message));
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["error"] = Str(Message);
		return Result;
	}

	inline sol::table Ok(sol::state_view Lua)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		return Result;
	}

	inline sol::table Vector(sol::state_view Lua, const FVector& V)
	{
		sol::table T = Lua.create_table();
		T["x"] = V.X; T["y"] = V.Y; T["z"] = V.Z;
		return T;
	}

	inline sol::table Vector4(sol::state_view Lua, const FVector4f& V)
	{
		sol::table T = Lua.create_table();
		T["x"] = V.X; T["y"] = V.Y; T["z"] = V.Z; T["w"] = V.W;
		return T;
	}

	// Rejects keys outside Allowed so typos never pass silently.
	inline bool CheckKeys(const sol::table& Options, const TSet<FString>& Allowed, FString& OutError)
	{
		for (const auto& Pair : Options)
		{
			if (!Pair.first.is<std::string>())
			{
				OutError = TEXT("options must have string keys");
				return false;
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			if (!Allowed.Contains(Key))
			{
				OutError = TEXT("unsupported option: ") + Key;
				return false;
			}
		}
		return true;
	}

	inline bool ReadString(const sol::table& T, const char* Key, TOptional<FString>& Out, FString& OutError)
	{
		sol::object V = T[Key];
		if (!V.valid()) return true;
		if (!V.is<std::string>())
		{
			OutError = FString::Printf(TEXT("%s must be a string"), UTF8_TO_TCHAR(Key));
			return false;
		}
		Out = NeoLuaStr::ToFString(V.as<std::string>());
		return true;
	}

	inline bool ReadNumber(const sol::table& T, const char* Key, TOptional<double>& Out, FString& OutError)
	{
		sol::object V = T[Key];
		if (!V.valid()) return true;
		if (!V.is<double>() || !FMath::IsFinite(V.as<double>()))
		{
			OutError = FString::Printf(TEXT("%s must be a finite number"), UTF8_TO_TCHAR(Key));
			return false;
		}
		Out = V.as<double>();
		return true;
	}

	inline bool ReadBool(const sol::table& T, const char* Key, TOptional<bool>& Out, FString& OutError)
	{
		sol::object V = T[Key];
		if (!V.valid()) return true;
		if (!V.is<bool>())
		{
			OutError = FString::Printf(TEXT("%s must be a boolean"), UTF8_TO_TCHAR(Key));
			return false;
		}
		Out = V.as<bool>();
		return true;
	}

	inline bool ReadVectorTable(const sol::object& V, const TCHAR* What, FVector& Out, FString& OutError)
	{
		if (!V.is<sol::table>())
		{
			OutError = FString::Printf(TEXT("%s must be an {x,y,z} table"), What);
			return false;
		}
		sol::table T = V.as<sol::table>();
		sol::object X = T["x"], Y = T["y"], Z = T["z"];
		if (!X.is<double>() || !Y.is<double>() || !Z.is<double>())
		{
			OutError = FString::Printf(TEXT("%s must be an {x,y,z} table of numbers"), What);
			return false;
		}
		Out = FVector(X.as<double>(), Y.as<double>(), Z.as<double>());
		if (!FMath::IsFinite(Out.X) || !FMath::IsFinite(Out.Y) || !FMath::IsFinite(Out.Z))
		{
			OutError = FString::Printf(TEXT("%s must be finite"), What);
			return false;
		}
		return true;
	}

	inline bool ReadVector(const sol::table& T, const char* Key, TOptional<FVector>& Out, FString& OutError)
	{
		sol::object V = T[Key];
		if (!V.valid()) return true;
		FVector Value;
		if (!ReadVectorTable(V, UTF8_TO_TCHAR(Key), Value, OutError)) return false;
		Out = Value;
		return true;
	}

	inline bool ReadRotator(const sol::table& T, const char* Key, TOptional<FRotator>& Out, FString& OutError)
	{
		sol::object V = T[Key];
		if (!V.valid()) return true;
		if (!V.is<sol::table>())
		{
			OutError = FString::Printf(TEXT("%s must be a {pitch,yaw,roll} table"), UTF8_TO_TCHAR(Key));
			return false;
		}
		sol::table R = V.as<sol::table>();
		sol::object P = R["pitch"], Yw = R["yaw"], Rl = R["roll"];
		const double Pitch = P.is<double>() ? P.as<double>() : 0.0;
		const double Yaw = Yw.is<double>() ? Yw.as<double>() : 0.0;
		const double Roll = Rl.is<double>() ? Rl.as<double>() : 0.0;
		if ((P.valid() && !P.is<double>()) || (Yw.valid() && !Yw.is<double>()) || (Rl.valid() && !Rl.is<double>())
			|| !FMath::IsFinite(Pitch) || !FMath::IsFinite(Yaw) || !FMath::IsFinite(Roll))
		{
			OutError = FString::Printf(TEXT("%s must be a {pitch,yaw,roll} table of finite numbers"), UTF8_TO_TCHAR(Key));
			return false;
		}
		Out = FRotator(Pitch, Yaw, Roll);
		return true;
	}

	inline bool ReadVector4(const sol::table& T, const char* Key, TOptional<FVector4f>& Out, FString& OutError)
	{
		sol::object V = T[Key];
		if (!V.valid()) return true;
		if (!V.is<sol::table>())
		{
			OutError = FString::Printf(TEXT("%s must be an {x,y,z,w} table"), UTF8_TO_TCHAR(Key));
			return false;
		}
		sol::table R = V.as<sol::table>();
		sol::object X = R["x"], Y = R["y"], Z = R["z"], W = R["w"];
		if (!X.is<double>() || !Y.is<double>() || !Z.is<double>() || !W.is<double>())
		{
			OutError = FString::Printf(TEXT("%s must be an {x,y,z,w} table of numbers"), UTF8_TO_TCHAR(Key));
			return false;
		}
		Out = FVector4f(static_cast<float>(X.as<double>()), static_cast<float>(Y.as<double>()), static_cast<float>(Z.as<double>()), static_cast<float>(W.as<double>()));
		return true;
	}
}

#endif // WITH_NSAI_DYNAMICWIND_INTEGRATION

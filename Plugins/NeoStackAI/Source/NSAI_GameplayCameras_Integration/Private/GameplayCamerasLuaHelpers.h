#pragma once

#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION

// Sol <-> engine conversion helpers shared by the three Gameplay Cameras binders.
// Header-only, private to the module.

#include "CoreMinimal.h"
#include "GameplayCamerasExtensionBinding.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIGameplayCamerasLua
{

inline sol::table MakeError(sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error)
{
	Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
	sol::table Result = Lua.create_table();
	Result["ok"] = false;
	Result["error"] = NeoLuaStr::ToStdString(Error);
	return Result;
}

inline sol::table MakeUnsupported(sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Reason, const TCHAR* MinVersion)
{
	sol::table Result = MakeError(Lua, Session, Verb, Reason);
	Result["supported"] = false;
	Result["min_version"] = NeoLuaStr::ToStdString(MinVersion);
	return Result;
}

inline sol::table MakeOk(sol::state_view Lua)
{
	sol::table Result = Lua.create_table();
	Result["ok"] = true;
	return Result;
}

inline sol::table VectorToTable(sol::state_view Lua, const FVector& V)
{
	sol::table T = Lua.create_table();
	T["x"] = V.X; T["y"] = V.Y; T["z"] = V.Z;
	return T;
}

inline sol::table RotatorToTable(sol::state_view Lua, const FRotator& R)
{
	sol::table T = Lua.create_table();
	T["pitch"] = R.Pitch; T["yaw"] = R.Yaw; T["roll"] = R.Roll;
	return T;
}

inline double NumberOr(const sol::object& Value, double Default)
{
	return Value.is<double>() ? Value.as<double>() : Default;
}

inline bool ReadVector(const sol::table& T, FVector& Out)
{
	sol::object X = T["x"], Y = T["y"], Z = T["z"];
	if (!(X.is<double>() || Y.is<double>() || Z.is<double>())) return false;
	Out = FVector(NumberOr(X, 0.0), NumberOr(Y, 0.0), NumberOr(Z, 0.0));
	return FMath::IsFinite(Out.X) && FMath::IsFinite(Out.Y) && FMath::IsFinite(Out.Z);
}

inline bool ReadRotator(const sol::table& T, FRotator& Out)
{
	sol::object P = T["pitch"], Yw = T["yaw"], R = T["roll"];
	if (!(P.is<double>() || Yw.is<double>() || R.is<double>())) return false;
	Out = FRotator(NumberOr(P, 0.0), NumberOr(Yw, 0.0), NumberOr(R, 0.0));
	return FMath::IsFinite(Out.Pitch) && FMath::IsFinite(Out.Yaw) && FMath::IsFinite(Out.Roll);
}

/**
 * Converts a Lua value to property import text. Booleans, finite numbers and strings pass through;
 * {x,y,z} / {x,y} / {x,y,z,w} tables become vector text, {pitch,yaw,roll} rotator text. Any other
 * table shape is refused so failures stay explicit.
 */
inline bool LuaValueToText(const sol::object& Value, FString& Out, FString& Error)
{
	if (Value.is<bool>()) { Out = Value.as<bool>() ? TEXT("True") : TEXT("False"); return true; }
	if (Value.is<double>())
	{
		const double D = Value.as<double>();
		if (!FMath::IsFinite(D)) { Error = TEXT("number must be finite"); return false; }
		Out = FString::SanitizeFloat(D);
		return true;
	}
	if (Value.is<std::string>()) { Out = NeoLuaStr::ToFString(Value.as<std::string>()); return true; }
	if (Value.is<sol::table>())
	{
		sol::table T = Value.as<sol::table>();
		sol::object X = T["x"], Y = T["y"], Z = T["z"], W = T["w"];
		sol::object P = T["pitch"], Yw = T["yaw"], R = T["roll"];
		if (P.is<double>() || Yw.is<double>() || R.is<double>())
		{
			Out = FString::Printf(TEXT("(Pitch=%s,Yaw=%s,Roll=%s)"),
				*FString::SanitizeFloat(NumberOr(P, 0.0)), *FString::SanitizeFloat(NumberOr(Yw, 0.0)), *FString::SanitizeFloat(NumberOr(R, 0.0)));
			return true;
		}
		if (X.is<double>() || Y.is<double>() || Z.is<double>() || W.is<double>())
		{
			if (W.is<double>())
			{
				Out = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s,W=%s)"), *FString::SanitizeFloat(NumberOr(X, 0.0)),
					*FString::SanitizeFloat(NumberOr(Y, 0.0)), *FString::SanitizeFloat(NumberOr(Z, 0.0)), *FString::SanitizeFloat(NumberOr(W, 0.0)));
			}
			else if (Z.is<double>())
			{
				Out = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"), *FString::SanitizeFloat(NumberOr(X, 0.0)),
					*FString::SanitizeFloat(NumberOr(Y, 0.0)), *FString::SanitizeFloat(NumberOr(Z, 0.0)));
			}
			else
			{
				Out = FString::Printf(TEXT("(X=%s,Y=%s)"), *FString::SanitizeFloat(NumberOr(X, 0.0)), *FString::SanitizeFloat(NumberOr(Y, 0.0)));
			}
			return true;
		}
		Error = TEXT("tables must be {x,y,z}, {x,y}, {x,y,z,w} or {pitch,yaw,roll}");
		return false;
	}
	Error = TEXT("expected a boolean, finite number, string or vector/rotator table");
	return false;
}

/** Path of an asset referenced from Lua ("/Game/..." or a handle table with .path). */
inline FString AssetPathFromLua(const sol::object& Value)
{
	if (Value.is<std::string>()) return NeoLuaStr::ToFString(Value.as<std::string>());
	if (Value.is<sol::table>())
	{
		sol::object Path = Value.as<sol::table>()["path"];
		if (Path.is<std::string>()) return NeoLuaStr::ToFString(Path.as<std::string>());
	}
	return FString();
}

template <typename T>
T* ResolveAssetArg(const sol::object& Value)
{
	const FString Path = AssetPathFromLua(Value);
	return Path.IsEmpty() ? nullptr : NeoLuaAsset::Resolve<T>(Path);
}

inline FString HandlePath(const sol::table& AssetObj)
{
	sol::object Path = AssetObj["path"];
	return Path.is<std::string>() ? NeoLuaStr::ToFString(Path.as<std::string>()) : FString();
}

inline std::string Utf8(const FString& S) { return NeoLuaStr::ToStdString(S); }

/** Table of the class' settable properties: { {name, type, camera_parameter=bool, value=text}, ... } */
inline sol::table DescribeSettableProperties(sol::state_view Lua, const NSAIGameplayCameras::FGraphContext& Ctx, UObject* Object)
{
	sol::table List = Lua.create_table();
	if (!Object) return List;
	int32 Index = 1;
	for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
	{
		FProperty* Property = *It;
		if (!NSAIGameplayCameras::IsSettableProperty(Ctx, Property)) continue;
		sol::table Entry = Lua.create_table();
		Entry["name"] = Utf8(Property->GetName());
		Entry["type"] = Utf8(Property->GetCPPType());
		const bool bParameter = NSAIGameplayCameras::IsCameraParameterStruct(Property);
		Entry["camera_parameter"] = bParameter;
		const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);
		if (bParameter)
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
			if (const FProperty* ValueProperty = StructProperty->Struct->FindPropertyByName(TEXT("Value")))
			{
				Entry["value"] = Utf8(NSAIGameplayCameras::ExportPropertyText(ValueProperty, ValueProperty->ContainerPtrToValuePtr<void>(ValuePtr)));
				Entry["value_type"] = Utf8(ValueProperty->GetCPPType());
			}
			if (const FObjectProperty* VariableProperty = CastField<FObjectProperty>(StructProperty->Struct->FindPropertyByName(TEXT("Variable"))))
			{
				UObject* Variable = VariableProperty->GetObjectPropertyValue_InContainer(ValuePtr);
				Entry["variable"] = Variable ? Utf8(Variable->GetPathName()) : std::string();
			}
		}
		else
		{
			Entry["value"] = Utf8(NSAIGameplayCameras::ExportPropertyText(Property, ValuePtr));
		}
		List[Index++] = Entry;
	}
	return List;
}

} // namespace NSAIGameplayCamerasLua

#endif // WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION

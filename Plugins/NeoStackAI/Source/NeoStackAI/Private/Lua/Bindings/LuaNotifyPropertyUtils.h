#pragma once

#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"
#include "UObject/UnrealType.h"

namespace NeoLuaNotifyProperty
{
inline FProperty* FindProperty(UObject* Target, const FString& Name)
{
	if (!Target)
	{
		return nullptr;
	}

	for (TFieldIterator<FProperty> It(Target->GetClass()); It; ++It)
	{
		if (It->GetName().Equals(Name, ESearchCase::IgnoreCase))
		{
			return *It;
		}
	}
	return nullptr;
}

inline UClass* ResolveInlineClass(const FString& RequestedName, UClass* RequiredBase)
{
	if (RequestedName.IsEmpty() || !RequiredBase)
	{
		return nullptr;
	}

	if (RequestedName.StartsWith(TEXT("/")))
	{
		if (UClass* Loaded = StaticLoadClass(RequiredBase, nullptr, *RequestedName);
			Loaded && Loaded->IsChildOf(RequiredBase) &&
			!Loaded->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			return Loaded;
		}
	}

	FString Normalized = RequestedName;
	Normalized.RemoveFromStart(TEXT("U"));
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Candidate = *It;
		if (!Candidate || Candidate->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated) ||
			!Candidate->IsChildOf(RequiredBase))
		{
			continue;
		}

		FString CandidateName = Candidate->GetName();
		CandidateName.RemoveFromStart(TEXT("U"));
		if (CandidateName.Equals(Normalized, ESearchCase::IgnoreCase))
		{
			return Candidate;
		}
	}
	return nullptr;
}

inline bool Apply(
	UObject* NotifyObject,
	const sol::table& Params,
	const TSet<FString>& ReservedKeys,
	FLuaSessionData& Session)
{
	if (!NotifyObject)
	{
		return true;
	}

	sol::state_view Lua(Params.lua_state());
	for (const auto& Pair : Params)
	{
		if (!Pair.first.is<std::string>())
		{
			continue;
		}

		const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
		if (ReservedKeys.Contains(Key.ToLower()))
		{
			continue;
		}

		FProperty* Property = FindProperty(NotifyObject, Key);
		if (!Property)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] notify property \"%s\" -> property not found on %s"),
				*Key,
				*NotifyObject->GetClass()->GetName()));
			return false;
		}

		if (FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
		{
			if (!Property->HasAnyPropertyFlags(CPF_InstancedReference))
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] notify property \"%s\" -> object slot is not instanced/edit-inline"),
					*Key));
				return false;
			}

			UObject* SubObject = ObjectProperty->GetObjectPropertyValue(
				Property->ContainerPtrToValuePtr<void>(NotifyObject));
			sol::optional<sol::table> NestedParams;
			FString RequestedClass;

			if (Pair.second.is<std::string>())
			{
				RequestedClass = NeoLuaStr::ToFString(Pair.second.as<std::string>());
			}
			else if (Pair.second.is<sol::table>())
			{
				NestedParams = Pair.second.as<sol::table>();
				const sol::optional<std::string> ClassName =
					NestedParams.value().get<sol::optional<std::string>>("class");
				const sol::optional<std::string> AlternateClassName =
					NestedParams.value().get<sol::optional<std::string>>("_class");
				if (ClassName.has_value())
				{
					RequestedClass = NeoLuaStr::ToFStringOpt(ClassName);
				}
				else if (AlternateClassName.has_value())
				{
					RequestedClass = NeoLuaStr::ToFStringOpt(AlternateClassName);
				}
			}
			else
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] notify property \"%s\" -> expected a class name or property table"),
					*Key));
				return false;
			}

			if (!RequestedClass.IsEmpty())
			{
				UClass* SubClass = ResolveInlineClass(RequestedClass, ObjectProperty->PropertyClass);
				if (!SubClass)
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] notify property \"%s\" -> class \"%s\" was not found or is incompatible"),
						*Key,
						*RequestedClass));
					return false;
				}

				if (!SubObject || SubObject->GetClass() != SubClass)
				{
					NotifyObject->Modify();
					SubObject = NewObject<UObject>(
						NotifyObject,
						SubClass,
						NAME_None,
						RF_Transactional);
					if (!SubObject)
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] notify property \"%s\" -> failed to instantiate %s"),
							*Key,
							*SubClass->GetName()));
						return false;
					}
					ObjectProperty->SetObjectPropertyValue(
						Property->ContainerPtrToValuePtr<void>(NotifyObject),
						SubObject);
				}
			}

			if (!SubObject)
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] notify property \"%s\" -> no existing object; specify class or _class"),
					*Key));
				return false;
			}

			if (NestedParams.has_value())
			{
				SubObject->Modify();
				sol::table CleanParams = Lua.create_table();
				for (const auto& NestedPair : NestedParams.value())
				{
					if (NestedPair.first.is<std::string>())
					{
						const std::string NestedKey = NestedPair.first.as<std::string>();
						if (NestedKey == "class" || NestedKey == "_class")
						{
							continue;
						}
					}
					CleanParams[NestedPair.first] = NestedPair.second;
				}

				FString Error;
				TArray<FString> Warnings;
				if (!NeoLuaProperty::ApplyTable(SubObject, CleanParams, Error, &Warnings))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] notify property \"%s\" -> %s"),
						*Key,
						*Error));
					return false;
				}
				for (const FString& Warning : Warnings)
				{
					Session.Log(FString::Printf(
						TEXT("[WARN] notify property \"%s\" -> %s"),
						*Key,
						*Warning));
				}
			}

			Session.Log(FString::Printf(
				TEXT("[OK] notify property \"%s\" = %s"),
				*Key,
				*SubObject->GetClass()->GetName()));
			continue;
		}

		sol::table SingleProperty = Lua.create_table();
		SingleProperty[TCHAR_TO_UTF8(*Key)] = Pair.second;
		NotifyObject->Modify();
		FString Error;
		TArray<FString> Warnings;
		if (!NeoLuaProperty::ApplyTable(NotifyObject, SingleProperty, Error, &Warnings))
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] notify property \"%s\" -> %s"),
				*Key,
				*Error));
			return false;
		}
		for (const FString& Warning : Warnings)
		{
			Session.Log(FString::Printf(
				TEXT("[WARN] notify property \"%s\" -> %s"),
				*Key,
				*Warning));
		}
		Session.Log(FString::Printf(TEXT("[OK] notify property \"%s\""), *Key));
	}

	return true;
}
} // namespace NeoLuaNotifyProperty

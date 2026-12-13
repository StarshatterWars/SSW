#ifndef WITH_NSAI_DATAREGISTRY_INTEGRATION
#define WITH_NSAI_DATAREGISTRY_INTEGRATION 0
#endif
#if WITH_NSAI_DATAREGISTRY_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "DataRegistryExtensionBinding.h"

#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaStr.h"
#include "Tools/NeoStackToolUtils.h"

#include "DataRegistry.h"
#include "DataRegistrySource.h"
#include "DataRegistrySource_CurveTable.h"
#include "DataRegistrySource_DataTable.h"
#include "DataRegistryTypes.h"
#include "AssetRegistry/AssetData.h"
#include "Curves/RichCurve.h"
#include "Curves/SimpleCurve.h"
#include "Engine/CurveTable.h"
#include "Engine/DataTable.h"
#include "ScopedTransaction.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
#include "StructUtils/UserDefinedStruct.h"
#else
#include "Engine/UserDefinedStruct.h"
#endif
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	UDataRegistry* ResolveRegistry(const sol::table& AssetObj)
	{
		std::string PathStr = AssetObj.get_or<std::string>("path", "");
		if (PathStr.empty())
		{
			return nullptr;
		}
		return NeoLuaAsset::ResolveWithRegistry<UDataRegistry>(NeoLuaStr::ToFString(PathStr));
	}

	FString StripFriendlyNameSuffix(const FString& FriendlyName)
	{
		int32 LastUnderscore = INDEX_NONE;
		if (FriendlyName.FindLastChar(TEXT('_'), LastUnderscore) && LastUnderscore > 0)
		{
			const FString Suffix = FriendlyName.Mid(LastUnderscore + 1);
			bool bAllDigits = true;
			for (TCHAR Ch : Suffix)
			{
				if (!FChar::IsDigit(Ch))
				{
					bAllDigits = false;
					break;
				}
			}
			if (bAllDigits && !Suffix.IsEmpty())
			{
				return FriendlyName.Left(LastUnderscore);
			}
		}
		return FriendlyName;
	}

	FString GetStructFieldAuthoringName(const UScriptStruct* Struct, const FProperty* Prop)
	{
		if (!Prop)
		{
			return FString();
		}
		if (Struct && Struct->IsA<UUserDefinedStruct>())
		{
			const FString AuthoredName = Struct->GetAuthoredNameForField(Prop);
			if (!AuthoredName.IsEmpty())
			{
				return StripFriendlyNameSuffix(AuthoredName);
			}
		}
		return Prop->GetName();
	}

	template <typename T>
	T* ResolveObjectPath(const FString& Path)
	{
		if (Path.IsEmpty())
		{
			return nullptr;
		}
		if (T* Direct = NeoLuaAsset::ResolveWithRegistry<T>(Path))
		{
			return Direct;
		}
		return LoadObject<T>(nullptr, *Path);
	}

	UScriptStruct* ResolveItemStructPath(const FString& Path)
	{
		if (Path.Equals(TEXT("RichCurve"), ESearchCase::IgnoreCase) || Path.Equals(TEXT("/Script/Engine.RichCurve"), ESearchCase::IgnoreCase))
		{
			return FRichCurve::StaticStruct();
		}
		if (Path.Equals(TEXT("SimpleCurve"), ESearchCase::IgnoreCase) || Path.Equals(TEXT("/Script/Engine.SimpleCurve"), ESearchCase::IgnoreCase))
		{
			return FSimpleCurve::StaticStruct();
		}
		if (Path.Equals(TEXT("RealCurve"), ESearchCase::IgnoreCase) || Path.Equals(TEXT("/Script/Engine.RealCurve"), ESearchCase::IgnoreCase))
		{
			return FRealCurve::StaticStruct();
		}
		return ResolveObjectPath<UScriptStruct>(Path);
	}

	FArrayProperty* FindDataSourcesProperty(UDataRegistry* Registry)
	{
		return Registry ? CastField<FArrayProperty>(Registry->GetClass()->FindPropertyByName(TEXT("DataSources"))) : nullptr;
	}

	FStructProperty* FindDefaultCachePolicyProperty(UDataRegistry* Registry)
	{
		return Registry ? CastField<FStructProperty>(Registry->GetClass()->FindPropertyByName(TEXT("DefaultCachePolicy"))) : nullptr;
	}

	bool GetRegistrySources(UDataRegistry* Registry, TArray<UDataRegistrySource*>& OutSources)
	{
		OutSources.Reset();
		FArrayProperty* SourcesProp = FindDataSourcesProperty(Registry);
		FObjectPropertyBase* InnerObject = SourcesProp ? CastField<FObjectPropertyBase>(SourcesProp->Inner) : nullptr;
		if (!Registry || !SourcesProp || !InnerObject)
		{
			return false;
		}

		FScriptArrayHelper Helper(SourcesProp, SourcesProp->ContainerPtrToValuePtr<void>(Registry));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			OutSources.Add(Cast<UDataRegistrySource>(InnerObject->GetObjectPropertyValue(Helper.GetRawPtr(Index))));
		}
		return true;
	}

	bool AddRegistrySource(UDataRegistry* Registry, UDataRegistrySource* Source)
	{
		FArrayProperty* SourcesProp = FindDataSourcesProperty(Registry);
		FObjectPropertyBase* InnerObject = SourcesProp ? CastField<FObjectPropertyBase>(SourcesProp->Inner) : nullptr;
		if (!Registry || !Source || !SourcesProp || !InnerObject)
		{
			return false;
		}

		FScriptArrayHelper Helper(SourcesProp, SourcesProp->ContainerPtrToValuePtr<void>(Registry));
		const int32 NewIndex = Helper.AddValue();
		InnerObject->SetObjectPropertyValue(Helper.GetRawPtr(NewIndex), Source);
		return true;
	}

	bool RemoveRegistrySource(UDataRegistry* Registry, int32 OneBasedIndex)
	{
		FArrayProperty* SourcesProp = FindDataSourcesProperty(Registry);
		if (!Registry || !SourcesProp || OneBasedIndex < 1)
		{
			return false;
		}

		FScriptArrayHelper Helper(SourcesProp, SourcesProp->ContainerPtrToValuePtr<void>(Registry));
		const int32 ZeroIndex = OneBasedIndex - 1;
		if (!Helper.IsValidIndex(ZeroIndex))
		{
			return false;
		}
		Helper.RemoveValues(ZeroIndex, 1);
		return true;
	}

	const char* AssetUsageToString(EMetaDataRegistrySourceAssetUsage Usage)
	{
		switch (Usage)
		{
		case EMetaDataRegistrySourceAssetUsage::NoAssets:
			return "NoAssets";
		case EMetaDataRegistrySourceAssetUsage::SearchAssets:
			return "SearchAssets";
		case EMetaDataRegistrySourceAssetUsage::RegisterAssets:
			return "RegisterAssets";
		case EMetaDataRegistrySourceAssetUsage::SearchAndRegisterAssets:
			return "SearchAndRegisterAssets";
		default:
			return "Unknown";
		}
	}

	bool ParseAssetUsage(const FString& UsageString, EMetaDataRegistrySourceAssetUsage& OutUsage)
	{
		if (UsageString.IsEmpty() || UsageString.Equals(TEXT("RegisterAssets"), ESearchCase::IgnoreCase) || UsageString.Equals(TEXT("Register"), ESearchCase::IgnoreCase))
		{
			OutUsage = EMetaDataRegistrySourceAssetUsage::RegisterAssets;
			return true;
		}
		if (UsageString.Equals(TEXT("SearchAssets"), ESearchCase::IgnoreCase) || UsageString.Equals(TEXT("Search"), ESearchCase::IgnoreCase))
		{
			OutUsage = EMetaDataRegistrySourceAssetUsage::SearchAssets;
			return true;
		}
		if (UsageString.Equals(TEXT("SearchAndRegisterAssets"), ESearchCase::IgnoreCase) || UsageString.Equals(TEXT("SearchAndRegister"), ESearchCase::IgnoreCase))
		{
			OutUsage = EMetaDataRegistrySourceAssetUsage::SearchAndRegisterAssets;
			return true;
		}
		if (UsageString.Equals(TEXT("NoAssets"), ESearchCase::IgnoreCase) || UsageString.Equals(TEXT("None"), ESearchCase::IgnoreCase))
		{
			OutUsage = EMetaDataRegistrySourceAssetUsage::NoAssets;
			return true;
		}
		return false;
	}

	const char* RegisterAssetResultToString(EDataRegistryRegisterAssetResult Result)
	{
		switch (Result)
		{
		case EDataRegistryRegisterAssetResult::RegisteredSuccesfully:
			return "RegisteredSuccesfully";
		case EDataRegistryRegisterAssetResult::AssetAlreadyRegistered:
			return "AssetAlreadyRegistered";
		case EDataRegistryRegisterAssetResult::NotRegistered:
		default:
			return "NotRegistered";
		}
	}

	FString ExportPropertyText(const FProperty* Property, const void* Container)
	{
		FString Value;
		if (Property && Container)
		{
			Property->ExportTextItem_Direct(Value, Property->ContainerPtrToValuePtr<void>(Container), nullptr, nullptr, PPF_None);
		}
		return Value;
	}

	sol::table StructMemoryToLua(sol::state_view Lua, const UScriptStruct* Struct, const uint8* Memory)
	{
		sol::table Result = Lua.create_table();
		if (!Struct || !Memory)
		{
			return Result;
		}

		if (Struct->IsChildOf(FRichCurve::StaticStruct()))
		{
			const FRichCurve* Curve = reinterpret_cast<const FRichCurve*>(Memory);
			Result["DefaultValue"] = Curve->GetDefaultValue();
			Result["key_count"] = Curve->GetConstRefOfKeys().Num();
			sol::table Keys = Lua.create_table();
			const TArray<FRichCurveKey>& CurveKeys = Curve->GetConstRefOfKeys();
			for (int32 Index = 0; Index < CurveKeys.Num(); ++Index)
			{
				const FRichCurveKey& Key = CurveKeys[Index];
				sol::table KeyTable = Lua.create_table();
				KeyTable["time"] = Key.Time;
				KeyTable["value"] = Key.Value;
				KeyTable["arrive_tangent"] = Key.ArriveTangent;
				KeyTable["leave_tangent"] = Key.LeaveTangent;
				KeyTable["interp_mode"] = static_cast<int32>(Key.InterpMode);
				Keys[Index + 1] = KeyTable;
			}
			Result["keys"] = Keys;
		}
		else if (Struct->IsChildOf(FSimpleCurve::StaticStruct()))
		{
			const FSimpleCurve* Curve = reinterpret_cast<const FSimpleCurve*>(Memory);
			Result["DefaultValue"] = Curve->GetDefaultValue();
			Result["key_count"] = Curve->GetConstRefOfKeys().Num();
			sol::table Keys = Lua.create_table();
			const TArray<FSimpleCurveKey>& CurveKeys = Curve->GetConstRefOfKeys();
			for (int32 Index = 0; Index < CurveKeys.Num(); ++Index)
			{
				const FSimpleCurveKey& Key = CurveKeys[Index];
				sol::table KeyTable = Lua.create_table();
				KeyTable["time"] = Key.Time;
				KeyTable["value"] = Key.Value;
				Keys[Index + 1] = KeyTable;
			}
			Result["keys"] = Keys;
		}

		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			FString Value;
			const void* PropAddr = It->ContainerPtrToValuePtr<void>(Memory);
			It->ExportTextItem_Direct(Value, PropAddr, nullptr, nullptr, PPF_None);
			const FString FieldName = GetStructFieldAuthoringName(Struct, *It);
			Result[TCHAR_TO_UTF8(*FieldName)] = TCHAR_TO_UTF8(*Value);
		}
		return Result;
	}

	sol::table CachePolicyToLua(sol::state_view Lua, UDataRegistry* Registry)
	{
		sol::table Result = Lua.create_table();
		FStructProperty* PolicyProp = FindDefaultCachePolicyProperty(Registry);
		if (!Registry || !PolicyProp)
		{
			return Result;
		}

		const void* PolicyPtr = PolicyProp->ContainerPtrToValuePtr<void>(Registry);
		for (TFieldIterator<FProperty> It(PolicyProp->Struct); It; ++It)
		{
			const FString Value = ExportPropertyText(*It, PolicyPtr);
			Result[TCHAR_TO_UTF8(*It->GetName())] = TCHAR_TO_UTF8(*Value);
		}
		return Result;
	}

	void ApplyCachePolicy(UDataRegistry* Registry, const sol::table& PolicySpec, FLuaSessionData& Session)
	{
		FStructProperty* PolicyProp = FindDefaultCachePolicyProperty(Registry);
		if (!Registry || !PolicyProp)
		{
			Session.Log(TEXT("[FAIL] configure(\"registry\") -> DefaultCachePolicy property not found"));
			return;
		}

		void* PolicyPtr = PolicyProp->ContainerPtrToValuePtr<void>(Registry);
		for (auto& KV : PolicySpec)
		{
			if (!KV.first.is<std::string>())
			{
				continue;
			}

			FString Key = NeoLuaStr::ToFString(KV.first.as<std::string>());
			FProperty* Prop = NeoLuaProperty::FindPropertyByName(PolicyProp->Struct, Key);
			if (!Prop)
			{
				Session.Log(FString::Printf(TEXT("[WARN] configure(\"registry\") -> unknown cache policy field '%s'"), *Key));
				continue;
			}

			NeoLuaProperty::FPropertyValueInput Input;
			if (KV.second.is<std::string>())
			{
				Input.bIsString = true;
				Input.StringValue = NeoLuaStr::ToFString(KV.second.as<std::string>());
			}
			else if (KV.second.is<bool>())
			{
				Input.bIsBool = true;
				Input.BoolValue = KV.second.as<bool>();
			}
			else if (KV.second.is<double>())
			{
				Input.bIsNumber = true;
				Input.NumberValue = KV.second.as<double>();
			}
			else
			{
				continue;
			}

			FString Error;
			if (!NeoLuaProperty::SetNamedPropertyValue(PolicyPtr, PolicyProp->Struct, Registry, Key, Input, Error))
			{
				Session.Log(FString::Printf(TEXT("[WARN] configure(\"registry\") -> cache policy field '%s' rejected: %s"), *Key, *Error));
			}
		}
	}

	bool EnsureRegistryInitialized(UDataRegistry* Registry, FLuaSessionData& Session)
	{
		if (!Registry)
		{
			return false;
		}
		if (Registry->IsInitialized())
		{
			Registry->RuntimeRefreshIfNeeded();
			return true;
		}
		if (!UDataRegistry::GetTimerManager())
		{
			Session.Log(TEXT("[FAIL] DataRegistry runtime lookup -> no timer manager available for Initialize()"));
			return false;
		}
		const bool bInitialized = Registry->Initialize();
		if (bInitialized)
		{
			Registry->RuntimeRefreshIfNeeded();
		}
		return bInitialized;
	}

	const char* CacheStatusToString(EDataRegistryCacheGetStatus Status)
	{
		switch (Status)
		{
		case EDataRegistryCacheGetStatus::FoundVolatile: return "FoundVolatile";
		case EDataRegistryCacheGetStatus::FoundPersistent: return "FoundPersistent";
		case EDataRegistryCacheGetStatus::NotFound:
		default: return "NotFound";
		}
	}

	sol::table SourceToLua(sol::state_view Lua, UDataRegistrySource* Source, int32 Index)
	{
		sol::table Entry = Lua.create_table();
		Entry["index"] = Index + 1;
		Entry["class"] = Source ? TCHAR_TO_UTF8(*Source->GetClass()->GetName()) : "";
		Entry["class_path"] = Source ? TCHAR_TO_UTF8(*Source->GetClass()->GetPathName()) : "";
		Entry["is_initialized"] = Source ? Source->IsInitialized() : false;
		Entry["debug"] = Source ? TCHAR_TO_UTF8(*Source->GetDebugString()) : "";

		sol::table NamesTable = Lua.create_table();
		int32 ResolvedNameCount = 0;
		if (Source)
		{
			TArray<FName> ResolvedNames;
			Source->GetResolvedNames(ResolvedNames);
			ResolvedNameCount = ResolvedNames.Num();
			for (int32 NameIndex = 0; NameIndex < ResolvedNames.Num(); ++NameIndex)
			{
				NamesTable[NameIndex + 1] = TCHAR_TO_UTF8(*ResolvedNames[NameIndex].ToString());
			}
		}
		Entry["resolved_names"] = NamesTable;
		Entry["resolved_name_count"] = ResolvedNameCount;

		if (UDataRegistrySource_DataTable* TableSource = Cast<UDataRegistrySource_DataTable>(Source))
		{
			Entry["source_type"] = "DataTable";
			Entry["source_table"] = TCHAR_TO_UTF8(*TableSource->SourceTable.ToString());
			Entry["precache_table"] = TableSource->TableRules.bPrecacheTable;
			Entry["cached_table_keep_seconds"] = TableSource->TableRules.CachedTableKeepSeconds;
		}
		else if (UDataRegistrySource_CurveTable* CurveSource = Cast<UDataRegistrySource_CurveTable>(Source))
		{
			Entry["source_type"] = "CurveTable";
			Entry["source_table"] = TCHAR_TO_UTF8(*CurveSource->SourceTable.ToString());
			Entry["precache_table"] = CurveSource->TableRules.bPrecacheTable;
			Entry["cached_table_keep_seconds"] = CurveSource->TableRules.CachedTableKeepSeconds;
		}
		else if (UMetaDataRegistrySource_DataTable* TableMetaSource = Cast<UMetaDataRegistrySource_DataTable>(Source))
		{
			Entry["source_type"] = "DataTableMeta";
			Entry["asset_usage"] = AssetUsageToString(TableMetaSource->AssetUsage);
			Entry["precache_table"] = TableMetaSource->TableRules.bPrecacheTable;
			Entry["cached_table_keep_seconds"] = TableMetaSource->TableRules.CachedTableKeepSeconds;
			sol::table Paths = Lua.create_table();
			for (int32 PathIndex = 0; PathIndex < TableMetaSource->SearchRules.AssetScanPaths.Num(); ++PathIndex)
			{
				Paths[PathIndex + 1] = TCHAR_TO_UTF8(*TableMetaSource->SearchRules.AssetScanPaths[PathIndex]);
			}
			Entry["scan_paths"] = Paths;
		}
		else if (UMetaDataRegistrySource_CurveTable* CurveMetaSource = Cast<UMetaDataRegistrySource_CurveTable>(Source))
		{
			Entry["source_type"] = "CurveTableMeta";
			Entry["asset_usage"] = AssetUsageToString(CurveMetaSource->AssetUsage);
			Entry["precache_table"] = CurveMetaSource->TableRules.bPrecacheTable;
			Entry["cached_table_keep_seconds"] = CurveMetaSource->TableRules.CachedTableKeepSeconds;
			sol::table Paths = Lua.create_table();
			for (int32 PathIndex = 0; PathIndex < CurveMetaSource->SearchRules.AssetScanPaths.Num(); ++PathIndex)
			{
				Paths[PathIndex + 1] = TCHAR_TO_UTF8(*CurveMetaSource->SearchRules.AssetScanPaths[PathIndex]);
			}
			Entry["scan_paths"] = Paths;
		}
		else
		{
			Entry["source_type"] = Source ? TCHAR_TO_UTF8(*Source->GetClass()->GetName()) : "";
		}

		sol::table ChildTable = Lua.create_table();
		int32 ChildCount = 0;
		if (Source)
		{
			if (const UDataRegistry* Registry = Source->GetRegistry())
			{
				TArray<UDataRegistrySource*> Children;
				Registry->GetChildRuntimeSources(Source, Children);
				ChildCount = Children.Num();
				for (int32 ChildIndex = 0; ChildIndex < Children.Num(); ++ChildIndex)
				{
					ChildTable[ChildIndex + 1] = SourceToLua(Lua, Children[ChildIndex], ChildIndex);
				}
			}
		}
		Entry["child_source_count"] = ChildCount;
		Entry["child_sources"] = ChildTable;

		return Entry;
	}
}

namespace NSAIDataRegistryExtension
{
	TArray<FLuaFunctionDoc> GetDataRegistryLuaDocs()
	{
		return {
			{ TEXT("DataRegistry:add(\"source\", {type=\"DataTable\"|\"CurveTable\", source_table=\"/Game/...\", precache_table=true, cached_table_keep_seconds=-1})"), TEXT("Add an inline table source subobject to a Data Registry."), TEXT("true") },
			{ TEXT("DataRegistry:register(\"asset\", {asset=\"/Game/...\", priority=10})"), TEXT("Register a specific DataTable/CurveTable asset with a meta source and refresh runtime children."), TEXT("{status,changed}") },
			{ TEXT("DataRegistry:unregister(\"asset\", \"/Game/...\") / unregister(\"priority\", 10)"), TEXT("Unregister specific assets from meta sources."), TEXT("table") },
			{ TEXT("DataRegistry:configure(\"registry\", {...})"), TEXT("Configure RegistryType, ItemStruct, IdFormat.BaseGameplayTag, TimerUpdateFrequency, and DefaultCachePolicy fields."), TEXT("true") },
			{ TEXT("DataRegistry:list(\"sources\"|\"items\")"), TEXT("Inspect source subobjects or resolved registry item ids."), TEXT("table") },
			{ TEXT("DataRegistry:get(\"item\", \"RowName\")"), TEXT("Read a cached/precached registry item through UDataRegistry runtime lookup."), TEXT("{found,status,values}") },
			{ TEXT("DataRegistry:info()"), TEXT("Inspect registry metadata, source count, item struct, and cache policy."), TEXT("table") }
		};
	}

	void BindDataRegistryLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("_enrich_data_registry", [&Session](sol::table AssetObj, sol::this_state S)
		{
			sol::state_view LuaView(S);
			UDataRegistry* Registry = ResolveRegistry(AssetObj);
			if (!Registry)
			{
				return;
			}

			AssetObj["_help_text"] =
				"Element types for add/remove/list/configure:\n"
				"  registry — RegistryType, ItemStruct, IdFormat.BaseGameplayTag, TimerUpdateFrequency, DefaultCachePolicy\n"
				"  source — inline DataTable/CurveTable or DataTableMeta/CurveTableMeta source subobject\n"
				"  registered asset — register/unregister table assets through UDataRegistry meta-source APIs\n"
				"  item — runtime cached row readback\n";

			AssetObj.set_function("configure", [&Session](sol::table self,
				const std::string& Type, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				const FString FType = NeoLuaStr::ToFString(Type);
				if (!CurrentRegistry || !FType.Equals(TEXT("registry"), ESearchCase::IgnoreCase) || !Params.has_value())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> expected registry params"), *FType));
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NeoStackDataRegistry", "ConfigureRegistry", "Configure Data Registry"));
				CurrentRegistry->Modify();
				sol::table P = Params.value();

				std::string RegistryTypeStr = P.get_or<std::string>("registry_type", "");
				if (!RegistryTypeStr.empty())
				{
					NeoLuaProperty::FPropertyValueInput Input;
					Input.bIsString = true;
					Input.StringValue = NeoLuaStr::ToFString(RegistryTypeStr);
					FString Error;
					if (!NeoLuaProperty::SetNamedPropertyValueWithEditChange(CurrentRegistry, TEXT("RegistryType"), Input, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"registry\") -> RegistryType rejected: %s"), *Error));
						return sol::lua_nil;
					}
				}

				std::string ItemStructStr = P.get_or<std::string>("item_struct", "");
				if (!ItemStructStr.empty())
				{
					const FString StructPath = NeoLuaStr::ToFString(ItemStructStr);
					UScriptStruct* Struct = ResolveItemStructPath(StructPath);
					if (!Struct)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"registry\") -> item_struct '%s' not found"), *StructPath));
						return sol::lua_nil;
					}

					FObjectPropertyBase* ItemStructProp = CastField<FObjectPropertyBase>(CurrentRegistry->GetClass()->FindPropertyByName(TEXT("ItemStruct")));
					if (!ItemStructProp)
					{
						Session.Log(TEXT("[FAIL] configure(\"registry\") -> ItemStruct property not found"));
						return sol::lua_nil;
					}
					CurrentRegistry->PreEditChange(ItemStructProp);
					ItemStructProp->SetObjectPropertyValue(ItemStructProp->ContainerPtrToValuePtr<void>(CurrentRegistry), Struct);
					FPropertyChangedEvent ChangeEvent(ItemStructProp, EPropertyChangeType::ValueSet);
					CurrentRegistry->PostEditChangeProperty(ChangeEvent);
				}

				std::string BaseTagStr = P.get_or<std::string>("base_gameplay_tag", "");
				if (!BaseTagStr.empty())
				{
					FStructProperty* IdFormatProp = CastField<FStructProperty>(CurrentRegistry->GetClass()->FindPropertyByName(TEXT("IdFormat")));
					if (IdFormatProp)
					{
						void* IdFormatPtr = IdFormatProp->ContainerPtrToValuePtr<void>(CurrentRegistry);
						NeoLuaProperty::FPropertyValueInput Input;
						Input.bIsString = true;
						Input.StringValue = NeoLuaStr::ToFString(BaseTagStr);
						FString Error;
						NeoLuaProperty::SetNamedPropertyValue(IdFormatPtr, IdFormatProp->Struct, CurrentRegistry, TEXT("BaseGameplayTag"), Input, Error);
					}
				}

				sol::object TimerObj = P.get<sol::object>("timer_update_frequency");
				if (TimerObj.valid() && TimerObj != sol::lua_nil)
				{
					NeoLuaProperty::FPropertyValueInput Input;
					Input.bIsNumber = true;
					Input.NumberValue = TimerObj.as<double>();
					FString Error;
					NeoLuaProperty::SetNamedPropertyValueWithEditChange(CurrentRegistry, TEXT("TimerUpdateFrequency"), Input, Error);
				}

				sol::object PolicyObj = P.get<sol::object>("cache_policy");
				if (PolicyObj.valid() && PolicyObj.is<sol::table>())
				{
					ApplyCachePolicy(CurrentRegistry, PolicyObj.as<sol::table>(), Session);
				}

				CurrentRegistry->MarkRuntimeDirty();
				CurrentRegistry->MarkPackageDirty();
				Session.Log(TEXT("[OK] configure(\"registry\")"));
				return sol::make_object(Lua, true);
			});

			AssetObj.set_function("add", [&Session](sol::table self,
				const std::string& Type, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				const FString FType = NeoLuaStr::ToFString(Type);
				if (!CurrentRegistry || !FType.Equals(TEXT("source"), ESearchCase::IgnoreCase) || !Params.has_value())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> expected source params"), *FType));
					return sol::lua_nil;
				}

				sol::table P = Params.value();
				std::string SourceTypeStr = P.get_or<std::string>("type", "DataTable");
				const FString SourceType = NeoLuaStr::ToFString(SourceTypeStr);
				const bool bDataTableSource = SourceType.Equals(TEXT("DataTable"), ESearchCase::IgnoreCase);
				const bool bCurveTableSource = SourceType.Equals(TEXT("CurveTable"), ESearchCase::IgnoreCase);
				const bool bDataTableMetaSource = SourceType.Equals(TEXT("DataTableMeta"), ESearchCase::IgnoreCase) || SourceType.Equals(TEXT("MetaDataTable"), ESearchCase::IgnoreCase);
				const bool bCurveTableMetaSource = SourceType.Equals(TEXT("CurveTableMeta"), ESearchCase::IgnoreCase) || SourceType.Equals(TEXT("MetaCurveTable"), ESearchCase::IgnoreCase);
				if (!bDataTableSource && !bCurveTableSource && !bDataTableMetaSource && !bCurveTableMetaSource)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"source\") -> unsupported source type '%s'"), *SourceType));
					return sol::lua_nil;
				}

				std::string SourceTableStr = P.get_or<std::string>("source_table", "");
				if ((bDataTableSource || bCurveTableSource) && SourceTableStr.empty())
				{
					Session.Log(TEXT("[FAIL] add(\"source\") -> source_table required"));
					return sol::lua_nil;
				}
				const FString SourceTablePath = NeoLuaStr::ToFString(SourceTableStr);

				FScopedTransaction Tx(NSLOCTEXT("NeoStackDataRegistry", "AddSource", "Add Data Registry Source"));
				CurrentRegistry->Modify();

				FDataRegistrySource_DataTableRules Rules;
				Rules.bPrecacheTable = P.get_or("precache_table", true);
				Rules.CachedTableKeepSeconds = static_cast<float>(P.get_or("cached_table_keep_seconds", -1.0));
				EMetaDataRegistrySourceAssetUsage AssetUsage = EMetaDataRegistrySourceAssetUsage::RegisterAssets;
				if (bDataTableMetaSource || bCurveTableMetaSource)
				{
					const FString UsageString = NeoLuaStr::ToFString(P.get_or<std::string>("asset_usage", "RegisterAssets"));
					if (!ParseAssetUsage(UsageString, AssetUsage))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"source\") -> unsupported asset_usage '%s'"), *UsageString));
						return sol::lua_nil;
					}
				}
				UDataRegistrySource* Source = nullptr;
				FString AddedTablePath;
				if (bDataTableSource)
				{
					UDataTable* DataTable = ResolveObjectPath<UDataTable>(SourceTablePath);
					if (!DataTable)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"source\") -> DataTable '%s' not found"), *SourceTablePath));
						return sol::lua_nil;
					}
					if (CurrentRegistry->GetItemStruct() && DataTable->GetRowStruct() && !DataTable->GetRowStruct()->IsChildOf(CurrentRegistry->GetItemStruct()))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"source\") -> table row struct '%s' does not match registry item struct '%s'"),
							*DataTable->GetRowStruct()->GetName(), *CurrentRegistry->GetItemStruct()->GetName()));
						return sol::lua_nil;
					}

					const FName SourceName = MakeUniqueObjectName(CurrentRegistry, UDataRegistrySource_DataTable::StaticClass(), TEXT("DataTableSource"));
					UDataRegistrySource_DataTable* TableSource = NewObject<UDataRegistrySource_DataTable>(CurrentRegistry, SourceName, RF_Transactional);
					if (!TableSource)
					{
						Session.Log(TEXT("[FAIL] add(\"source\") -> failed to allocate DataTable source"));
						return sol::lua_nil;
					}
					TableSource->SetSourceTable(TSoftObjectPtr<UDataTable>(DataTable), Rules);
					Source = TableSource;
					AddedTablePath = DataTable->GetPathName();
				}
				else if (bCurveTableSource)
				{
					UCurveTable* CurveTable = ResolveObjectPath<UCurveTable>(SourceTablePath);
					if (!CurveTable)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"source\") -> CurveTable '%s' not found"), *SourceTablePath));
						return sol::lua_nil;
					}
					const UScriptStruct* ItemStruct = CurrentRegistry->GetItemStruct();
					if (!ItemStruct || !ItemStruct->IsChildOf(FRealCurve::StaticStruct()))
					{
						Session.Log(TEXT("[FAIL] add(\"source\") -> CurveTable sources require ItemStruct RichCurve or SimpleCurve"));
						return sol::lua_nil;
					}
					if (ItemStruct->IsChildOf(FRichCurve::StaticStruct()) && CurveTable->GetCurveTableMode() != ECurveTableMode::RichCurves)
					{
						Session.Log(TEXT("[FAIL] add(\"source\") -> RichCurve registry requires a RichCurves table"));
						return sol::lua_nil;
					}
					if (ItemStruct->IsChildOf(FSimpleCurve::StaticStruct()) && CurveTable->GetCurveTableMode() != ECurveTableMode::SimpleCurves)
					{
						Session.Log(TEXT("[FAIL] add(\"source\") -> SimpleCurve registry requires a SimpleCurves table"));
						return sol::lua_nil;
					}

					const FName SourceName = MakeUniqueObjectName(CurrentRegistry, UDataRegistrySource_CurveTable::StaticClass(), TEXT("CurveTableSource"));
					UDataRegistrySource_CurveTable* CurveSource = NewObject<UDataRegistrySource_CurveTable>(CurrentRegistry, SourceName, RF_Transactional);
					if (!CurveSource)
					{
						Session.Log(TEXT("[FAIL] add(\"source\") -> failed to allocate CurveTable source"));
						return sol::lua_nil;
					}
					CurveSource->SetSourceTable(TSoftObjectPtr<UCurveTable>(CurveTable), Rules);
					Source = CurveSource;
					AddedTablePath = CurveTable->GetPathName();
				}
				else if (bDataTableMetaSource)
				{
					const FName SourceName = MakeUniqueObjectName(CurrentRegistry, UMetaDataRegistrySource_DataTable::StaticClass(), TEXT("DataTableMetaSource"));
					UMetaDataRegistrySource_DataTable* MetaSource = NewObject<UMetaDataRegistrySource_DataTable>(CurrentRegistry, SourceName, RF_Transactional);
					if (!MetaSource)
					{
						Session.Log(TEXT("[FAIL] add(\"source\") -> failed to allocate DataTable meta source"));
						return sol::lua_nil;
					}
					MetaSource->AssetUsage = AssetUsage;
					MetaSource->TableRules = Rules;
					if (auto ScanPaths = P.get<sol::optional<sol::table>>("scan_paths"))
					{
						MetaSource->SearchRules.AssetScanPaths.Reset();
						for (auto& KV : ScanPaths.value())
						{
							if (KV.second.is<std::string>())
							{
								MetaSource->SearchRules.AssetScanPaths.Add(NeoLuaStr::ToFString(KV.second.as<std::string>()));
							}
						}
					}
					Source = MetaSource;
					AddedTablePath = TEXT("registered-assets");
				}
				else
				{
					const FName SourceName = MakeUniqueObjectName(CurrentRegistry, UMetaDataRegistrySource_CurveTable::StaticClass(), TEXT("CurveTableMetaSource"));
					UMetaDataRegistrySource_CurveTable* MetaSource = NewObject<UMetaDataRegistrySource_CurveTable>(CurrentRegistry, SourceName, RF_Transactional);
					if (!MetaSource)
					{
						Session.Log(TEXT("[FAIL] add(\"source\") -> failed to allocate CurveTable meta source"));
						return sol::lua_nil;
					}
					MetaSource->AssetUsage = AssetUsage;
					MetaSource->TableRules = Rules;
					if (auto ScanPaths = P.get<sol::optional<sol::table>>("scan_paths"))
					{
						MetaSource->SearchRules.AssetScanPaths.Reset();
						for (auto& KV : ScanPaths.value())
						{
							if (KV.second.is<std::string>())
							{
								MetaSource->SearchRules.AssetScanPaths.Add(NeoLuaStr::ToFString(KV.second.as<std::string>()));
							}
						}
					}
					Source = MetaSource;
					AddedTablePath = TEXT("registered-assets");
				}

				if (!AddRegistrySource(CurrentRegistry, Source))
				{
					Source->MarkAsGarbage();
					Session.Log(TEXT("[FAIL] add(\"source\") -> DataSources property unavailable"));
					return sol::lua_nil;
				}

				CurrentRegistry->MarkRuntimeDirty();
				CurrentRegistry->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] add(\"source\") -> %s %s"), *SourceType, *AddedTablePath));
				return sol::make_object(Lua, true);
			});

			AssetObj.set_function("register", [&Session](sol::table self,
				const std::string& Type, sol::table Params, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				const FString FType = NeoLuaStr::ToFString(Type);
				if (!CurrentRegistry || !FType.Equals(TEXT("asset"), ESearchCase::IgnoreCase))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] register(\"%s\") -> valid type: asset"), *FType));
					return sol::lua_nil;
				}

				const FString AssetPath = NeoLuaStr::ToFString(Params.get_or<std::string>("asset", ""));
				UObject* Asset = AssetPath.IsEmpty() ? nullptr : StaticLoadObject(UObject::StaticClass(), nullptr, *AssetPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
				if (!Asset)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] register(\"asset\") -> asset '%s' not found"), *AssetPath));
					return sol::lua_nil;
				}

				FAssetData AssetData(Asset);
				const int32 Priority = static_cast<int32>(Params.get_or("priority", 0));
				const EDataRegistryRegisterAssetResult RegisterResult = CurrentRegistry->RegisterSpecificAsset(AssetData, Priority);
				const bool bChanged = CurrentRegistry->DidRegisterAssetResultCauseChange(RegisterResult);

				CurrentRegistry->MarkPackageDirty();
				sol::table Result = Lua.create_table();
				Result["status"] = RegisterAssetResultToString(RegisterResult);
				Result["changed"] = bChanged;
				Result["asset"] = TCHAR_TO_UTF8(*AssetData.ToSoftObjectPath().ToString());
				Result["priority"] = Priority;
				Session.Log(FString::Printf(TEXT("[OK] register(\"asset\") -> %s"), ANSI_TO_TCHAR(RegisterAssetResultToString(RegisterResult))));
				return sol::make_object(Lua, Result);
			});

			AssetObj.set_function("unregister", [&Session](sol::table self,
				const std::string& Type, sol::object Id, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				const FString FType = NeoLuaStr::ToFString(Type);
				if (!CurrentRegistry)
				{
					return sol::lua_nil;
				}

				sol::table Result = Lua.create_table();
				if (FType.Equals(TEXT("asset"), ESearchCase::IgnoreCase))
				{
					if (!Id.is<std::string>())
					{
						Session.Log(TEXT("[FAIL] unregister(\"asset\") -> expected asset path"));
						return sol::lua_nil;
					}
					const FString AssetPathString = NeoLuaStr::ToFString(Id.as<std::string>());
					FSoftObjectPath AssetPath(AssetPathString);
					if (UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *AssetPathString, nullptr, LOAD_NoWarn | LOAD_Quiet))
					{
						AssetPath = FAssetData(Asset).ToSoftObjectPath();
					}
					const bool bRemoved = CurrentRegistry->UnregisterSpecificAsset(AssetPath);
					if (bRemoved)
					{
						CurrentRegistry->MarkPackageDirty();
					}
					Result["removed"] = bRemoved;
					Result["asset"] = TCHAR_TO_UTF8(*AssetPath.ToString());
					Session.Log(FString::Printf(TEXT("[OK] unregister(\"asset\") -> %s"), bRemoved ? TEXT("removed") : TEXT("not found")));
					return sol::make_object(Lua, Result);
				}

				if (FType.Equals(TEXT("priority"), ESearchCase::IgnoreCase))
				{
					if (!Id.is<double>())
					{
						Session.Log(TEXT("[FAIL] unregister(\"priority\") -> expected numeric priority"));
						return sol::lua_nil;
					}
					const int32 Priority = static_cast<int32>(Id.as<double>());
					const int32 RemovedCount = CurrentRegistry->UnregisterAssetsWithPriority(Priority);
					Result["removed_count"] = RemovedCount;
					Result["priority"] = Priority;
					Session.Log(FString::Printf(TEXT("[OK] unregister(\"priority\") -> %d"), RemovedCount));
					return sol::make_object(Lua, Result);
				}

				Session.Log(FString::Printf(TEXT("[FAIL] unregister(\"%s\") -> valid types: asset, priority"), *FType));
				return sol::lua_nil;
			});

			AssetObj.set_function("remove", [&Session](sol::table self,
				const std::string& Type, sol::object Id, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				const FString FType = NeoLuaStr::ToFString(Type);
				if (!CurrentRegistry || !FType.Equals(TEXT("source"), ESearchCase::IgnoreCase) || !Id.is<double>())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> expected one-based source index"), *FType));
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NeoStackDataRegistry", "RemoveSource", "Remove Data Registry Source"));
				CurrentRegistry->Modify();
				const int32 Index = static_cast<int32>(Id.as<double>());
				if (!RemoveRegistrySource(CurrentRegistry, Index))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"source\", %d) -> not found"), Index));
					return sol::lua_nil;
				}

				CurrentRegistry->MarkRuntimeDirty();
				CurrentRegistry->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] remove(\"source\", %d)"), Index));
				return sol::make_object(Lua, true);
			});

			AssetObj.set_function("list", [&Session](sol::table self,
				sol::optional<std::string> TypeOpt, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				const FString FType = TypeOpt.has_value() ? NeoLuaStr::ToFStringOpt(TypeOpt) : TEXT("all");
				if (!CurrentRegistry)
				{
					return sol::lua_nil;
				}
				if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
				{
					sol::protected_function InfoFn = self["info"];
					if (InfoFn.valid())
					{
						return InfoFn(self);
					}
				}

				if (FType.Equals(TEXT("sources"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("source"), ESearchCase::IgnoreCase))
				{
					TArray<UDataRegistrySource*> Sources;
					GetRegistrySources(CurrentRegistry, Sources);
					sol::table Result = Lua.create_table();
					Result["source_count"] = Sources.Num();
					sol::table Entries = Lua.create_table();
					for (int32 Index = 0; Index < Sources.Num(); ++Index)
					{
						Entries[Index + 1] = SourceToLua(Lua, Sources[Index], Index);
					}
					Result["sources"] = Entries;
					Session.Log(FString::Printf(TEXT("[OK] list(\"sources\") -> %d"), Sources.Num()));
					return sol::make_object(Lua, Result);
				}

				if (FType.Equals(TEXT("items"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("item"), ESearchCase::IgnoreCase))
				{
					if (!EnsureRegistryInitialized(CurrentRegistry, Session))
					{
						return sol::lua_nil;
					}
					TArray<FDataRegistryId> Ids;
					CurrentRegistry->GetPossibleRegistryIds(Ids, true);
					sol::table Result = Lua.create_table();
					Result["item_count"] = Ids.Num();
					sol::table Items = Lua.create_table();
					for (int32 Index = 0; Index < Ids.Num(); ++Index)
					{
						sol::table Entry = Lua.create_table();
						Entry["registry_type"] = TCHAR_TO_UTF8(*Ids[Index].RegistryType.ToString());
						Entry["item_name"] = TCHAR_TO_UTF8(*Ids[Index].ItemName.ToString());
						Entry["id"] = TCHAR_TO_UTF8(*Ids[Index].ToString());
						Items[Index + 1] = Entry;
					}
					Result["items"] = Items;
					Session.Log(FString::Printf(TEXT("[OK] list(\"items\") -> %d"), Ids.Num()));
					return sol::make_object(Lua, Result);
				}

				Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: sources, items"), *FType));
				return sol::lua_nil;
			});

			AssetObj.set_function("get", [&Session](sol::table self,
				const std::string& Type, const std::string& Name, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				const FString FType = NeoLuaStr::ToFString(Type);
				if (!CurrentRegistry || !FType.Equals(TEXT("item"), ESearchCase::IgnoreCase))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] get(\"%s\") -> valid type: item"), *FType));
					return sol::lua_nil;
				}
				if (!EnsureRegistryInitialized(CurrentRegistry, Session))
				{
					return sol::lua_nil;
				}

				const FName ItemName(NeoLuaStr::ToFString(Name));
				FDataRegistryId Id(CurrentRegistry->GetRegistryType(), ItemName);
				const uint8* ItemMemory = nullptr;
				const UScriptStruct* ItemStruct = nullptr;
				const FDataRegistryCacheGetResult CacheResult = CurrentRegistry->GetCachedItemRaw(ItemMemory, ItemStruct, Id);

				sol::table Result = Lua.create_table();
				Result["found"] = CacheResult.WasFound() && ItemMemory != nullptr;
				Result["status"] = CacheStatusToString(CacheResult.GetItemStatus());
				Result["id"] = TCHAR_TO_UTF8(*Id.ToString());
				Result["item_struct"] = ItemStruct ? TCHAR_TO_UTF8(*ItemStruct->GetPathName()) : "";
				Result["values"] = StructMemoryToLua(Lua, ItemStruct, ItemMemory);
				Session.Log(FString::Printf(TEXT("[OK] get(\"item\", \"%s\") -> %s"), *ItemName.ToString(), CacheResult.WasFound() ? TEXT("found") : TEXT("not found")));
				return sol::make_object(Lua, Result);
			});

			AssetObj.set_function("info", [&Session](sol::table self, sol::this_state S) -> sol::table
			{
				sol::state_view Lua(S);
				UDataRegistry* CurrentRegistry = ResolveRegistry(self);
				sol::table Result = Lua.create_table();
				if (!CurrentRegistry)
				{
					return Result;
				}

				Result["name"] = TCHAR_TO_UTF8(*CurrentRegistry->GetName());
				Result["path"] = TCHAR_TO_UTF8(*CurrentRegistry->GetPathName());
				Result["registry_type"] = TCHAR_TO_UTF8(*CurrentRegistry->GetRegistryType().ToString());
				Result["item_struct"] = CurrentRegistry->GetItemStruct() ? TCHAR_TO_UTF8(*CurrentRegistry->GetItemStruct()->GetPathName()) : "";
				Result["is_initialized"] = CurrentRegistry->IsInitialized();
				Result["cache_policy"] = CachePolicyToLua(Lua, CurrentRegistry);

				TArray<UDataRegistrySource*> Sources;
				GetRegistrySources(CurrentRegistry, Sources);
				Result["source_count"] = Sources.Num();
				sol::table Entries = Lua.create_table();
				for (int32 Index = 0; Index < Sources.Num(); ++Index)
				{
					Entries[Index + 1] = SourceToLua(Lua, Sources[Index], Index);
				}
				Result["sources"] = Entries;
				Session.Log(FString::Printf(TEXT("[OK] info() -> %d sources"), Sources.Num()));
				return Result;
			});
		});
	}
}

#endif

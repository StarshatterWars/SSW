#ifndef WITH_NSAI_WAVETABLE_INTEGRATION
#define WITH_NSAI_WAVETABLE_INTEGRATION 0
#endif
#if WITH_NSAI_WAVETABLE_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "WaveTableExtensionBinding.h"

#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"

#include "Curves/CurveFloat.h"
#include "Curves/RichCurve.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"
#include "WaveTableBank.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	UWaveTableBank* ResolveBank(const sol::table& AssetObj)
	{
		std::string PathStr = AssetObj.get_or<std::string>("path", "");
		if (PathStr.empty())
		{
			return nullptr;
		}
		return NeoLuaAsset::ResolveWithRegistry<UWaveTableBank>(NeoLuaStr::ToFString(PathStr));
	}

	UEnum* FindWaveTableEnum(const TCHAR* EnumName)
	{
		const FString Path = FString::Printf(TEXT("/Script/WaveTable.%s"), EnumName);
		return FindObject<UEnum>(nullptr, *Path);
	}

	template <typename EnumType>
	bool ParseEnumToken(UEnum* Enum, const FString& Token, EnumType& OutValue)
	{
		if (!Enum)
		{
			return false;
		}
		int64 Value = Enum->GetValueByNameString(Token);
		if (Value == INDEX_NONE)
		{
			const FString Scoped = FString::Printf(TEXT("%s::%s"), *Enum->GetName(), *Token);
			Value = Enum->GetValueByNameString(Scoped);
		}
		if (Value == INDEX_NONE || !Enum->IsValidEnumValue(Value))
		{
			return false;
		}
		OutValue = static_cast<EnumType>(Value);
		return true;
	}

	template <typename EnumType>
	FString EnumToToken(UEnum* Enum, EnumType Value)
	{
		if (Enum)
		{
			return Enum->GetNameStringByValue(static_cast<int64>(Value));
		}
		return TEXT("Unknown");
	}

	bool ReadBool(const sol::table& Spec, const char* Key, bool& OutValue)
	{
		sol::object Obj = Spec[Key];
		if (!Obj.valid() || Obj.get_type() == sol::type::lua_nil)
		{
			return false;
		}
		if (Obj.is<bool>())
		{
			OutValue = Obj.as<bool>();
			return true;
		}
		return false;
	}

	void SetDuration(FWaveTableTransform& Transform, float Duration)
	{
		if (FProperty* Prop = FWaveTableTransform::StaticStruct()->FindPropertyByName(FWaveTableTransform::GetDurationPropertyName()))
		{
			if (FFloatProperty* FloatProp = CastField<FFloatProperty>(Prop))
			{
				FloatProp->SetFloatingPointPropertyValue(Prop->ContainerPtrToValuePtr<void>(&Transform), Duration);
			}
		}
	}

	void ApplyCustomKeys(FWaveTableTransform& Transform, const sol::table& Keys)
	{
		Transform.CurveCustom.Reset();
		for (auto& KV : Keys)
		{
			sol::object ValueObj = KV.second;
			if (!ValueObj.is<sol::table>())
			{
				continue;
			}
			sol::table KeySpec = ValueObj.as<sol::table>();
			const float Time = static_cast<float>(KeySpec.get_or("time", 0.0));
			const float Value = static_cast<float>(KeySpec.get_or("value", 0.0));
			FKeyHandle Handle = Transform.CurveCustom.AddKey(Time, Value);
			std::string InterpStr = KeySpec.get_or<std::string>("interp_mode", "");
			if (!InterpStr.empty())
			{
				ERichCurveInterpMode Interp = RCIM_Linear;
				const FString InterpToken = NeoLuaStr::ToFString(InterpStr);
				if (InterpToken.Equals(TEXT("Constant"), ESearchCase::IgnoreCase))
				{
					Interp = RCIM_Constant;
				}
				else if (InterpToken.Equals(TEXT("Cubic"), ESearchCase::IgnoreCase))
				{
					Interp = RCIM_Cubic;
				}
				Transform.CurveCustom.SetKeyInterpMode(Handle, Interp);
			}
		}
		Transform.CurveCustom.AutoSetTangents();
	}

	void ApplyTransformSpec(FWaveTableTransform& Transform, const sol::table& Spec)
	{
		std::string CurveStr = Spec.get_or<std::string>("curve", "");
		if (!CurveStr.empty())
		{
			EWaveTableCurve Curve = Transform.Curve;
			if (ParseEnumToken(FindWaveTableEnum(TEXT("EWaveTableCurve")), NeoLuaStr::ToFString(CurveStr), Curve))
			{
				Transform.Curve = Curve;
			}
		}

		Transform.Scalar = static_cast<float>(Spec.get_or("scalar", static_cast<double>(Transform.Scalar)));

		sol::object DurationObj = Spec["duration"];
		if (DurationObj.valid() && DurationObj.get_type() != sol::type::lua_nil && DurationObj.is<double>())
		{
			SetDuration(Transform, static_cast<float>(DurationObj.as<double>()));
		}

		std::string CurvePath = Spec.get_or<std::string>("curve_shared", "");
		if (!CurvePath.empty())
		{
			Transform.CurveShared = NeoLuaAsset::ResolveWithRegistry<UCurveFloat>(NeoLuaStr::ToFString(CurvePath));
		}

		sol::object CustomKeysObj = Spec["custom_keys"];
		if (CustomKeysObj.valid() && CustomKeysObj.is<sol::table>())
		{
			ApplyCustomKeys(Transform, CustomKeysObj.as<sol::table>());
		}

#if WITH_EDITORONLY_DATA
		FWaveTableSettings& Settings = Transform.WaveTableSettings;
		std::string FilePath = Spec.get_or<std::string>("file_path", "");
		if (!FilePath.empty())
		{
			Settings.FilePath.FilePath = NeoLuaStr::ToFString(FilePath);
		}
		Settings.ChannelIndex = Spec.get_or("channel_index", Settings.ChannelIndex);
		Settings.Phase = static_cast<float>(Spec.get_or("phase", static_cast<double>(Settings.Phase)));
		Settings.Top = static_cast<float>(Spec.get_or("top", static_cast<double>(Settings.Top)));
		Settings.Tail = static_cast<float>(Spec.get_or("tail", static_cast<double>(Settings.Tail)));
		Settings.FadeIn = static_cast<float>(Spec.get_or("fade_in", static_cast<double>(Settings.FadeIn)));
		Settings.FadeOut = static_cast<float>(Spec.get_or("fade_out", static_cast<double>(Settings.FadeOut)));
		ReadBool(Spec, "normalize", Settings.bNormalize);
		ReadBool(Spec, "remove_offset", Settings.bRemoveOffset);
#endif
	}

	void RefreshAndDirty(UWaveTableBank* Bank)
	{
		if (!Bank)
		{
			return;
		}
		Bank->Modify();
#if WITH_EDITOR
		Bank->RefreshWaveTables();
#endif
		Bank->MarkPackageDirty();
	}

	sol::table EntryToLua(sol::state_view Lua, const FWaveTableBankEntry& Entry, int32 Index)
	{
		sol::table T = Lua.create_table();
		T["index"] = Index + 1;
		T["curve"] = TCHAR_TO_UTF8(*EnumToToken(FindWaveTableEnum(TEXT("EWaveTableCurve")), Entry.Transform.Curve));
		T["scalar"] = Entry.Transform.Scalar;
		T["duration"] = Entry.Transform.GetDuration();
		T["custom_key_count"] = Entry.Transform.CurveCustom.GetNumKeys();
		T["curve_shared"] = Entry.Transform.CurveShared ? TCHAR_TO_UTF8(*Entry.Transform.CurveShared->GetPathName()) : "";

#if WITH_EDITORONLY_DATA
		const FWaveTableSettings& Settings = Entry.Transform.WaveTableSettings;
		T["file_path"] = TCHAR_TO_UTF8(*Settings.FilePath.FilePath);
		T["channel_index"] = Settings.ChannelIndex;
		T["source_sample_rate"] = Settings.SourceSampleRate;
		T["phase"] = Settings.Phase;
		T["top"] = Settings.Top;
		T["tail"] = Settings.Tail;
		T["fade_in"] = Settings.FadeIn;
		T["fade_out"] = Settings.FadeOut;
		T["normalize"] = Settings.bNormalize;
		T["remove_offset"] = Settings.bRemoveOffset;
#endif

		const FWaveTableData& Data = Entry.Transform.GetTableData();
		T["table_sample_count"] = Data.GetNumSamples();
		T["table_raw_byte_count"] = Data.GetRawData().Num();
		T["table_empty"] = Data.IsEmpty();
		T["table_final_value"] = Data.GetFinalValue();
		T["bit_depth"] = TCHAR_TO_UTF8(*EnumToToken(FindWaveTableEnum(TEXT("EWaveTableBitDepth")), Data.GetBitDepth()));
		return T;
	}

	sol::table InfoToLua(sol::state_view Lua, UWaveTableBank* Bank)
	{
		sol::table T = Lua.create_table();
		if (!Bank)
		{
			T["entry_count"] = 0;
			return T;
		}

		T["sample_mode"] = TCHAR_TO_UTF8(*EnumToToken(FindWaveTableEnum(TEXT("EWaveTableSamplingMode")), Bank->SampleMode));
		T["resolution"] = TCHAR_TO_UTF8(*EnumToToken(FindWaveTableEnum(TEXT("EWaveTableResolution")), Bank->Resolution));
		T["sample_rate"] = Bank->SampleRate;
		T["bipolar"] = Bank->bBipolar;
#if WITH_EDITORONLY_DATA
		T["wavetable_size_mb"] = Bank->WaveTableSizeMB;
#endif
		T["entry_count"] = Bank->GetEntries().Num();

		sol::table Entries = Lua.create_table();
		for (int32 Index = 0; Index < Bank->GetEntries().Num(); ++Index)
		{
			Entries[Index + 1] = EntryToLua(Lua, Bank->GetEntries()[Index], Index);
		}
		T["entries"] = Entries;
		return T;
	}
}

namespace NSAIWaveTableExtension
{
	TArray<FLuaFunctionDoc> GetWaveTableLuaDocs()
	{
		return {
			{ TEXT("WaveTableBank:configure(\"bank\", {sample_mode, resolution, sample_rate, bipolar})"), TEXT("Configure WaveTable bank options and refresh generated tables."), TEXT("true") },
			{ TEXT("WaveTableBank:add(\"entry\", {curve, scalar, duration, custom_keys, ...})"), TEXT("Add a WaveTable bank entry and refresh generated table data."), TEXT("index") },
			{ TEXT("WaveTableBank:configure(\"entry\", {index, curve, scalar, duration, custom_keys, ...})"), TEXT("Configure a WaveTable bank entry and refresh generated table data."), TEXT("true") },
			{ TEXT("WaveTableBank:remove(\"entry\", index)"), TEXT("Remove a WaveTable bank entry."), TEXT("true") },
			{ TEXT("WaveTableBank:list(\"entries\")"), TEXT("Inspect entries and generated table sample data."), TEXT("table") },
			{ TEXT("WaveTableBank:refresh()"), TEXT("Refresh generated WaveTable data."), TEXT("true") },
			{ TEXT("WaveTableBank:info()"), TEXT("Inspect bank options, entry count, and generated table data."), TEXT("table") }
		};
	}

	void BindWaveTableLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("_enrich_wave_table_bank", [&Lua, &Session](sol::table AssetObj)
		{
			UWaveTableBank* Bank = ResolveBank(AssetObj);
			if (!Bank)
			{
				Session.Log(TEXT("[FAIL] WaveTableBank enrichment -> asset not found"));
				return AssetObj;
			}

			AssetObj["configure"] = sol::make_object(Lua, [&Lua, &Session](sol::table Self, const std::string& Target, sol::object SpecObj)
			{
				UWaveTableBank* CurrentBank = ResolveBank(Self);
				if (!CurrentBank || !SpecObj.valid() || !SpecObj.is<sol::table>())
				{
					return sol::make_object(Lua, false);
				}
				sol::table Spec = SpecObj.as<sol::table>();
				const FString TargetName = NeoLuaStr::ToFString(Target);
				const FScopedTransaction Tx(NSLOCTEXT("NeoStackWaveTable", "ConfigureWaveTableBank", "Configure WaveTable Bank"));
				CurrentBank->Modify();

				if (TargetName.Equals(TEXT("bank"), ESearchCase::IgnoreCase))
				{
					std::string ModeStr = Spec.get_or<std::string>("sample_mode", "");
					if (!ModeStr.empty())
					{
						EWaveTableSamplingMode Mode = CurrentBank->SampleMode;
						if (ParseEnumToken(FindWaveTableEnum(TEXT("EWaveTableSamplingMode")), NeoLuaStr::ToFString(ModeStr), Mode))
						{
							CurrentBank->SampleMode = Mode;
						}
					}
					std::string ResolutionStr = Spec.get_or<std::string>("resolution", "");
					if (!ResolutionStr.empty())
					{
						EWaveTableResolution Resolution = CurrentBank->Resolution;
						if (ParseEnumToken(FindWaveTableEnum(TEXT("EWaveTableResolution")), NeoLuaStr::ToFString(ResolutionStr), Resolution))
						{
							CurrentBank->Resolution = Resolution;
						}
					}
					CurrentBank->SampleRate = Spec.get_or("sample_rate", CurrentBank->SampleRate);
					ReadBool(Spec, "bipolar", CurrentBank->bBipolar);
					ReadBool(Spec, "bBipolar", CurrentBank->bBipolar);
					RefreshAndDirty(CurrentBank);
					return sol::make_object(Lua, true);
				}

				if (TargetName.Equals(TEXT("entry"), ESearchCase::IgnoreCase))
				{
					const int32 OneBasedIndex = Spec.get_or("index", 0);
					const int32 Index = OneBasedIndex - 1;
					if (!CurrentBank->GetEntries().IsValidIndex(Index))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] WaveTableBank:configure(\"entry\") index %d out of range"), OneBasedIndex));
						return sol::make_object(Lua, false);
					}
					ApplyTransformSpec(CurrentBank->GetEntries()[Index].Transform, Spec);
					RefreshAndDirty(CurrentBank);
					return sol::make_object(Lua, true);
				}

				Session.Log(FString::Printf(TEXT("[FAIL] WaveTableBank:configure unknown target \"%s\""), *TargetName));
				return sol::make_object(Lua, false);
			});

			AssetObj["add"] = sol::make_object(Lua, [&Lua](sol::table Self, const std::string& Target, sol::object SpecObj)
			{
				UWaveTableBank* CurrentBank = ResolveBank(Self);
				if (!CurrentBank || !SpecObj.valid() || !SpecObj.is<sol::table>())
				{
					return sol::make_object(Lua, sol::lua_nil);
				}
				if (!NeoLuaStr::ToFString(Target).Equals(TEXT("entry"), ESearchCase::IgnoreCase))
				{
					return sol::make_object(Lua, sol::lua_nil);
				}
				const FScopedTransaction Tx(NSLOCTEXT("NeoStackWaveTable", "AddWaveTableEntry", "Add WaveTable Entry"));
				CurrentBank->Modify();
				FWaveTableBankEntry& Entry = CurrentBank->GetEntries().AddDefaulted_GetRef();
				ApplyTransformSpec(Entry.Transform, SpecObj.as<sol::table>());
				RefreshAndDirty(CurrentBank);
				return sol::make_object(Lua, CurrentBank->GetEntries().Num());
			});

			AssetObj["remove"] = sol::make_object(Lua, [&Lua, &Session](sol::table Self, const std::string& Target, int32 OneBasedIndex)
			{
				UWaveTableBank* CurrentBank = ResolveBank(Self);
				if (!CurrentBank || !NeoLuaStr::ToFString(Target).Equals(TEXT("entry"), ESearchCase::IgnoreCase))
				{
					return sol::make_object(Lua, false);
				}
				const int32 Index = OneBasedIndex - 1;
				if (!CurrentBank->GetEntries().IsValidIndex(Index))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] WaveTableBank:remove(\"entry\") index %d out of range"), OneBasedIndex));
					return sol::make_object(Lua, false);
				}
				const FScopedTransaction Tx(NSLOCTEXT("NeoStackWaveTable", "RemoveWaveTableEntry", "Remove WaveTable Entry"));
				CurrentBank->Modify();
				CurrentBank->GetEntries().RemoveAt(Index);
				RefreshAndDirty(CurrentBank);
				return sol::make_object(Lua, true);
			});

			AssetObj["list"] = sol::make_object(Lua, [&Lua](sol::table Self, const std::string& Target)
			{
				UWaveTableBank* CurrentBank = ResolveBank(Self);
				sol::table Result = Lua.create_table();
				if (!CurrentBank || !NeoLuaStr::ToFString(Target).Equals(TEXT("entries"), ESearchCase::IgnoreCase))
				{
					return Result;
				}
				for (int32 Index = 0; Index < CurrentBank->GetEntries().Num(); ++Index)
				{
					Result[Index + 1] = EntryToLua(Lua, CurrentBank->GetEntries()[Index], Index);
				}
				return Result;
			});

			AssetObj["refresh"] = sol::make_object(Lua, [&Lua](sol::table Self)
			{
				UWaveTableBank* CurrentBank = ResolveBank(Self);
				if (!CurrentBank)
				{
					return sol::make_object(Lua, false);
				}
				const FScopedTransaction Tx(NSLOCTEXT("NeoStackWaveTable", "RefreshWaveTableBank", "Refresh WaveTable Bank"));
				RefreshAndDirty(CurrentBank);
				return sol::make_object(Lua, true);
			});

			AssetObj["info"] = sol::make_object(Lua, [&Lua](sol::table Self)
			{
				UWaveTableBank* CurrentBank = ResolveBank(Self);
				return InfoToLua(Lua, CurrentBank);
			});

			return AssetObj;
		});
	}
}

#endif

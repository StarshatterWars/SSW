#ifndef WITH_NSAI_SOUNDUTILITIES_INTEGRATION
#define WITH_NSAI_SOUNDUTILITIES_INTEGRATION 0
#endif
#if WITH_NSAI_SOUNDUTILITIES_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Factories/Factory.h"
#include "Misc/PackageName.h"
#include "Sound/SoundWave.h"
#include "SoundUtilities.h"
#include "SoundSimple.h"
#include "UObject/StructOnScope.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* SoundUtilitiesExtensionId = TEXT("neostack.sound-utilities");

	TMap<FString, FString> BuildSoundUtilitiesAssetAliases()
	{
		return {
			{ TEXT("soundsimple"), TEXT("/Script/SoundUtilities.SoundSimple") },
			{ TEXT("sound_simple"), TEXT("/Script/SoundUtilities.SoundSimple") }
		};
	}

	TArray<FString> BuildSoundUtilitiesAssetAliasNames()
	{
		TArray<FString> Names;
		for (const TPair<FString, FString>& Pair : BuildSoundUtilitiesAssetAliases())
		{
			Names.Add(Pair.Key);
		}
		return Names;
	}

	FNeoStackExtensionDescriptor BuildSoundUtilitiesDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = SoundUtilitiesExtensionId;
		Descriptor.DisplayName = TEXT("Sound Utilities");
		Descriptor.ModuleName = TEXT("NSAI_SoundUtilities_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Sound Utilities assets.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("sound-simple"), TEXT("utilities") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	bool SplitAssetPath(const FString& AssetPath, FString& OutPackageName, FString& OutAssetName, const TCHAR* Context, FLuaSessionData& Session)
	{
		if (!AssetPath.StartsWith(TEXT("/")))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> asset path '%s' must be a long package path"), Context, *AssetPath));
			return false;
		}

		OutPackageName = AssetPath;
		OutAssetName = FPackageName::GetLongPackageAssetName(OutPackageName);
		if (OutAssetName.IsEmpty() || !FPackageName::IsValidLongPackageName(OutPackageName))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> invalid output asset path '%s'"), Context, *AssetPath));
			return false;
		}
		return true;
	}

	UFunction* FindSoundUtilitiesFunction(const TCHAR* FunctionName, FLuaSessionData& Session)
	{
		UClass* LibraryClass = USoundUtilitiesBPFunctionLibrary::StaticClass();
		if (!LibraryClass)
		{
			Session.Log(TEXT("[FAIL] sound_utilities -> USoundUtilitiesBPFunctionLibrary class unavailable"));
			return nullptr;
		}

		UFunction* Function = LibraryClass->FindFunctionByName(FName(FunctionName));
		if (!Function)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities -> function '%s' not found"), FunctionName));
			return nullptr;
		}
		return Function;
	}

	template<typename TProperty, typename TValue>
	bool SetFunctionParam(UFunction* Function, void* Params, const TCHAR* ParamName, TValue Value, FLuaSessionData& Session)
	{
		FProperty* Property = Function ? Function->FindPropertyByName(FName(ParamName)) : nullptr;
		TProperty* TypedProperty = CastField<TProperty>(Property);
		if (!TypedProperty)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities -> parameter '%s' missing on '%s'"), ParamName, Function ? *Function->GetName() : TEXT("<null>")));
			return false;
		}
		TypedProperty->SetPropertyValue_InContainer(Params, Value);
		return true;
	}

	bool SetVector2DParam(UFunction* Function, void* Params, const TCHAR* ParamName, const FVector2D& Value, FLuaSessionData& Session)
	{
		FProperty* Property = Function ? Function->FindPropertyByName(FName(ParamName)) : nullptr;
		FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (!StructProperty || StructProperty->Struct != TBaseStructure<FVector2D>::Get())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities -> vector parameter '%s' missing on '%s'"), ParamName, Function ? *Function->GetName() : TEXT("<null>")));
			return false;
		}
		*StructProperty->ContainerPtrToValuePtr<FVector2D>(Params) = Value;
		return true;
	}

	bool InvokeSoundUtilitiesFloat(
		const TCHAR* FunctionName,
		TFunctionRef<bool(UFunction*, void*)> FillParams,
		float& OutValue,
		FLuaSessionData& Session)
	{
		UFunction* Function = FindSoundUtilitiesFunction(FunctionName, Session);
		if (!Function)
		{
			return false;
		}

		FStructOnScope ParamScope(Function);
		void* Params = ParamScope.GetStructMemory();
		if (!FillParams(Function, Params))
		{
			return false;
		}

		USoundUtilitiesBPFunctionLibrary* DefaultObject = Cast<USoundUtilitiesBPFunctionLibrary>(Function->GetOuterUClass()->GetDefaultObject());
		if (!DefaultObject)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities -> default object missing for '%s'"), FunctionName));
			return false;
		}
		DefaultObject->ProcessEvent(Function, Params);

		FFloatProperty* ReturnProperty = CastField<FFloatProperty>(Function->GetReturnProperty());
		if (!ReturnProperty)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities -> '%s' has no float return"), FunctionName));
			return false;
		}
		OutValue = ReturnProperty->GetPropertyValue_InContainer(Params);
		return true;
	}

	bool InvokeSoundUtilitiesInt(
		const TCHAR* FunctionName,
		TFunctionRef<bool(UFunction*, void*)> FillParams,
		int32& OutValue,
		FLuaSessionData& Session)
	{
		UFunction* Function = FindSoundUtilitiesFunction(FunctionName, Session);
		if (!Function)
		{
			return false;
		}

		FStructOnScope ParamScope(Function);
		void* Params = ParamScope.GetStructMemory();
		if (!FillParams(Function, Params))
		{
			return false;
		}

		USoundUtilitiesBPFunctionLibrary* DefaultObject = Cast<USoundUtilitiesBPFunctionLibrary>(Function->GetOuterUClass()->GetDefaultObject());
		if (!DefaultObject)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities -> default object missing for '%s'"), FunctionName));
			return false;
		}
		DefaultObject->ProcessEvent(Function, Params);

		FIntProperty* ReturnProperty = CastField<FIntProperty>(Function->GetReturnProperty());
		if (!ReturnProperty)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities -> '%s' has no int return"), FunctionName));
			return false;
		}
		OutValue = ReturnProperty->GetPropertyValue_InContainer(Params);
		return true;
	}

	FVector2D LuaVector2D(sol::table Table)
	{
		return FVector2D(
			static_cast<float>(Table.get_or("x", Table.get_or("X", 0.0))),
			static_cast<float>(Table.get_or("y", Table.get_or("Y", 0.0))));
	}

	sol::table BuildSoundSimpleInfo(sol::state_view Lua, USoundSimple* SoundSimple)
	{
		sol::table Info = Lua.create_table();
		Info["valid"] = SoundSimple != nullptr;
		if (!SoundSimple)
		{
			return Info;
		}

		Info["class"] = TCHAR_TO_UTF8(*SoundSimple->GetClass()->GetName());
		Info["path"] = TCHAR_TO_UTF8(*SoundSimple->GetPathName());
		Info["playable"] = SoundSimple->IsPlayable();
		Info["duration"] = SoundSimple->GetDuration();
		Info["max_distance"] = SoundSimple->GetMaxDistance();
		Info["variation_count"] = SoundSimple->Variations.Num();

		sol::table Variations = Lua.create_table();
		int32 LuaIndex = 0;
		for (const FSoundVariation& Variation : SoundSimple->Variations)
		{
			sol::table Row = Lua.create_table();
			Row["sound_wave"] = Variation.SoundWave ? TCHAR_TO_UTF8(*Variation.SoundWave->GetPathName()) : "";
			Row["sound_wave_duration"] = Variation.SoundWave ? Variation.SoundWave->GetDuration() : 0.0f;
			Row["sound_wave_max_distance"] = Variation.SoundWave ? Variation.SoundWave->GetMaxDistance() : 0.0f;
			Row["probability_weight"] = Variation.ProbabilityWeight;
			Row["volume_min"] = Variation.VolumeRange.X;
			Row["volume_max"] = Variation.VolumeRange.Y;
			Row["pitch_min"] = Variation.PitchRange.X;
			Row["pitch_max"] = Variation.PitchRange.Y;
			Variations[++LuaIndex] = Row;
		}
		Info["variations"] = Variations;
		return Info;
	}

	sol::table BuildSoundSimpleCreateInfo(sol::state_view Lua, const FString& AssetPath, USoundSimple* SoundSimple, int32 RequestedWaveCount)
	{
		sol::table Info = BuildSoundSimpleInfo(Lua, SoundSimple);
		Info["path"] = TCHAR_TO_UTF8(*AssetPath);
		Info["requested_wave_count"] = RequestedWaveCount;
		return Info;
	}

	TArray<FLuaFunctionDoc> BuildSoundUtilitiesLuaDocs()
	{
		return {
			{ TEXT("sound_utilities()"), TEXT("Return deterministic UE SoundUtilities BlueprintCallable math helpers."), TEXT("table") },
			{ TEXT("sound_utilities():create_simple_sound(asset_path, {waves={...}})"), TEXT("Create a SoundSimple through USoundSimpleFactory using selected SoundWave assets."), TEXT("table or nil") },
			{ TEXT("sound_simple(asset_path)"), TEXT("Open a SoundSimple asset handle for public runtime/cache inspection."), TEXT("handle or nil") },
			{ TEXT("sound_simple(asset_path):info()"), TEXT("Inspect variation count, duration, max distance, playable state, and referenced wave state."), TEXT("table") },
			{ TEXT("sound_utilities():beat_tempo(bpm, beat_multiplier, divisions_of_whole_note)"), TEXT("Call GetBeatTempo."), TEXT("number") },
			{ TEXT("sound_utilities():frequency_from_midi(midi_note)"), TEXT("Call GetFrequencyFromMIDIPitch."), TEXT("number") },
			{ TEXT("sound_utilities():midi_from_frequency(frequency)"), TEXT("Call GetMIDIPitchFromFrequency."), TEXT("integer") },
			{ TEXT("sound_utilities():pitch_scale_from_midi(base_midi_note, target_midi_note)"), TEXT("Call GetPitchScaleFromMIDIPitch."), TEXT("number") },
			{ TEXT("sound_utilities():gain_from_midi_velocity(velocity)"), TEXT("Call GetGainFromMidiVelocity."), TEXT("number") },
			{ TEXT("sound_utilities():linear_to_decibels(linear, floor)"), TEXT("Call ConvertLinearToDecibels."), TEXT("number") },
			{ TEXT("sound_utilities():decibels_to_linear(decibels)"), TEXT("Call ConvertDecibelsToLinear."), TEXT("number") },
			{ TEXT("sound_utilities():log_frequency_clamped(value, domain, range)"), TEXT("Call GetLogFrequencyClamped with {x,y} FVector2D tables."), TEXT("number") },
			{ TEXT("sound_utilities():linear_frequency_clamped(value, domain, range)"), TEXT("Call GetLinearFrequencyClamped with {x,y} FVector2D tables."), TEXT("number") },
			{ TEXT("sound_utilities():frequency_multiplier_from_semitones(semitones)"), TEXT("Call GetFrequencyMultiplierFromSemitones."), TEXT("number") },
			{ TEXT("sound_utilities():bandwidth_from_q(q)"), TEXT("Call GetBandwidthFromQ."), TEXT("number") },
			{ TEXT("sound_utilities():q_from_bandwidth(bandwidth)"), TEXT("Call GetQFromBandwidth."), TEXT("number") }
		};
	}

	void BindSoundUtilitiesLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("sound_simple", [](sol::this_state S, const std::string& AssetPath) -> sol::object
		{
			sol::state_view State(S);
			USoundSimple* SoundSimple = LoadObject<USoundSimple>(nullptr, UTF8_TO_TCHAR(AssetPath.c_str()));
			if (!SoundSimple)
			{
				return sol::lua_nil;
			}

			sol::table Handle = State.create_table();
			Handle["path"] = TCHAR_TO_UTF8(*SoundSimple->GetPathName());
			Handle.set_function("info", [SoundSimple](sol::this_state InnerS) -> sol::object
			{
				return sol::make_object(InnerS, BuildSoundSimpleInfo(sol::state_view(InnerS), SoundSimple));
			});
			return sol::make_object(S, Handle);
		});

		Lua.set_function("sound_utilities", [&Lua, &Session]()
		{
			sol::table Api = Lua.create_table();

			Api["create_simple_sound"] = [&Session](sol::table, const std::string& OutputPathArg, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString OutputPath(UTF8_TO_TCHAR(OutputPathArg.c_str()));

				FString PackageName;
				FString AssetName;
				if (!SplitAssetPath(OutputPath, PackageName, AssetName, TEXT("sound_utilities.create_simple_sound"), Session))
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString OutputObjectPath = FString::Printf(TEXT("%s.%s"), *OutputPath, *AssetName);
				if (StaticFindObject(nullptr, nullptr, *OutputObjectPath))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities.create_simple_sound -> output asset '%s' already exists"), *OutputPath));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UClass* FactoryClass = LoadClass<UFactory>(nullptr, TEXT("/Script/SoundUtilitiesEditor.SoundSimpleFactory"));
				if (!FactoryClass || !FactoryClass->IsChildOf(UFactory::StaticClass()))
				{
					Session.Log(TEXT("[FAIL] sound_utilities.create_simple_sound -> SoundSimpleFactory class unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
				if (!Factory)
				{
					Session.Log(TEXT("[FAIL] sound_utilities.create_simple_sound -> failed to create factory"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				FArrayProperty* SoundWavesProperty = CastField<FArrayProperty>(FactoryClass->FindPropertyByName(TEXT("SoundWaves")));
				FObjectProperty* SoundWaveObjectProperty = SoundWavesProperty ? CastField<FObjectProperty>(SoundWavesProperty->Inner) : nullptr;
				if (!SoundWavesProperty || !SoundWaveObjectProperty || !SoundWaveObjectProperty->PropertyClass->IsChildOf(USoundWave::StaticClass()))
				{
					Session.Log(TEXT("[FAIL] sound_utilities.create_simple_sound -> SoundSimpleFactory.SoundWaves property unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				FScriptArrayHelper SoundWavesHelper(SoundWavesProperty, SoundWavesProperty->ContainerPtrToValuePtr<void>(Factory));

				sol::object WavesObject = Options["waves"];
				if (!WavesObject.valid() || !WavesObject.is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] sound_utilities.create_simple_sound -> options.waves is required"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Waves = WavesObject.as<sol::table>();
				for (int Index = 1; ; ++Index)
				{
					sol::object Entry = Waves[Index];
					if (!Entry.valid() || Entry.get_type() == sol::type::lua_nil)
					{
						break;
					}
					if (!Entry.is<std::string>())
					{
						Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities.create_simple_sound -> waves[%d] must be an asset path"), Index));
						return sol::make_object(LuaView, sol::lua_nil);
					}

					const std::string WavePathArg = Entry.as<std::string>();
					USoundWave* Wave = LoadObject<USoundWave>(nullptr, UTF8_TO_TCHAR(WavePathArg.c_str()));
					if (!Wave)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities.create_simple_sound -> wave '%s' was not found"), UTF8_TO_TCHAR(WavePathArg.c_str())));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					const int32 NewIndex = SoundWavesHelper.AddValue();
					SoundWaveObjectProperty->SetObjectPropertyValue(SoundWavesHelper.GetRawPtr(NewIndex), Wave);
				}

				if (SoundWavesHelper.Num() == 0)
				{
					Session.Log(TEXT("[FAIL] sound_utilities.create_simple_sound -> at least one wave is required"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UPackage* Package = CreatePackage(*PackageName);
				if (!Package)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities.create_simple_sound -> failed to create package '%s'"), *PackageName));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UObject* Created = Factory->FactoryCreateNew(USoundSimple::StaticClass(), Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn);
				USoundSimple* CreatedSimple = Cast<USoundSimple>(Created);
				if (!CreatedSimple)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_utilities.create_simple_sound -> factory failed for '%s'"), *OutputPath));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				CreatedSimple->SetFlags(RF_Transactional);
				CreatedSimple->MarkPackageDirty();
				FAssetRegistryModule::AssetCreated(CreatedSimple);
				Package->MarkPackageDirty();

				return sol::make_object(LuaView, BuildSoundSimpleCreateInfo(LuaView, OutputPath, CreatedSimple, SoundWavesHelper.Num()));
			};

			Api["beat_tempo"] = [&Session](sol::table, double Bpm, int BeatMultiplier, int Divisions)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetBeatTempo"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("BeatsPerMinute"), static_cast<float>(Bpm), Session)
						&& SetFunctionParam<FIntProperty>(Function, Params, TEXT("BeatMultiplier"), BeatMultiplier, Session)
						&& SetFunctionParam<FIntProperty>(Function, Params, TEXT("DivisionsOfWholeNote"), Divisions, Session);
				}, Result, Session);
				return Result;
			};

			Api["frequency_from_midi"] = [&Session](sol::table, int MidiNote)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetFrequencyFromMIDIPitch"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FIntProperty>(Function, Params, TEXT("MidiNote"), MidiNote, Session);
				}, Result, Session);
				return Result;
			};

			Api["midi_from_frequency"] = [&Session](sol::table, double Frequency)
			{
				int32 Result = 0;
				InvokeSoundUtilitiesInt(TEXT("GetMIDIPitchFromFrequency"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("Frequency"), static_cast<float>(Frequency), Session);
				}, Result, Session);
				return Result;
			};

			Api["pitch_scale_from_midi"] = [&Session](sol::table, int BaseMidiNote, int TargetMidiNote)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetPitchScaleFromMIDIPitch"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FIntProperty>(Function, Params, TEXT("BaseMidiNote"), BaseMidiNote, Session)
						&& SetFunctionParam<FIntProperty>(Function, Params, TEXT("TargetMidiNote"), TargetMidiNote, Session);
				}, Result, Session);
				return Result;
			};

			Api["gain_from_midi_velocity"] = [&Session](sol::table, int Velocity)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetGainFromMidiVelocity"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FIntProperty>(Function, Params, TEXT("InVelocity"), Velocity, Session);
				}, Result, Session);
				return Result;
			};

			Api["linear_to_decibels"] = [&Session](sol::table, double Linear, double Floor)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("ConvertLinearToDecibels"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InLinear"), static_cast<float>(Linear), Session)
						&& SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InFloor"), static_cast<float>(Floor), Session);
				}, Result, Session);
				return Result;
			};

			Api["decibels_to_linear"] = [&Session](sol::table, double Decibels)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("ConvertDecibelsToLinear"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InDecibels"), static_cast<float>(Decibels), Session);
				}, Result, Session);
				return Result;
			};

			Api["log_frequency_clamped"] = [&Session](sol::table, double Value, sol::table Domain, sol::table Range)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetLogFrequencyClamped"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InValue"), static_cast<float>(Value), Session)
						&& SetVector2DParam(Function, Params, TEXT("InDomain"), LuaVector2D(Domain), Session)
						&& SetVector2DParam(Function, Params, TEXT("InRange"), LuaVector2D(Range), Session);
				}, Result, Session);
				return Result;
			};

			Api["linear_frequency_clamped"] = [&Session](sol::table, double Value, sol::table Domain, sol::table Range)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetLinearFrequencyClamped"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InValue"), static_cast<float>(Value), Session)
						&& SetVector2DParam(Function, Params, TEXT("InDomain"), LuaVector2D(Domain), Session)
						&& SetVector2DParam(Function, Params, TEXT("InRange"), LuaVector2D(Range), Session);
				}, Result, Session);
				return Result;
			};

			Api["frequency_multiplier_from_semitones"] = [&Session](sol::table, double Semitones)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetFrequencyMultiplierFromSemitones"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InPitchSemitones"), static_cast<float>(Semitones), Session);
				}, Result, Session);
				return Result;
			};

			Api["bandwidth_from_q"] = [&Session](sol::table, double Q)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetBandwidthFromQ"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InQ"), static_cast<float>(Q), Session);
				}, Result, Session);
				return Result;
			};

			Api["q_from_bandwidth"] = [&Session](sol::table, double Bandwidth)
			{
				float Result = 0.0f;
				InvokeSoundUtilitiesFloat(TEXT("GetQFromBandwidth"), [&](UFunction* Function, void* Params)
				{
					return SetFunctionParam<FFloatProperty>(Function, Params, TEXT("InBandwidth"), static_cast<float>(Bandwidth), Session);
				}, Result, Session);
				return Result;
			};

			return Api;
		});
	}
}

class FNSAI_SoundUtilitiesModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildSoundUtilitiesAssetAliases());
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildSoundUtilitiesDescriptor());
		Registrar.RegisterLuaBinding(
			SoundUtilitiesExtensionId,
			TEXT("SoundUtilities"),
			BuildSoundUtilitiesLuaDocs(),
			FLuaBindingFunc::CreateStatic(&BindSoundUtilitiesLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(SoundUtilitiesExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildSoundUtilitiesAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_SoundUtilitiesModule, NSAI_SoundUtilities_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAISoundUtilitiesIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAISoundUtilitiesIntegrationUnavailableModule, NSAI_SoundUtilities_Integration)
#endif

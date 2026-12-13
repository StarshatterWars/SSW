#ifndef WITH_NSAI_AUDIOMODULATION_INTEGRATION
#define WITH_NSAI_AUDIOMODULATION_INTEGRATION 0
#endif
#if WITH_NSAI_AUDIOMODULATION_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaBindingRegistry.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "AudioModulationSettings.h"
#include "SoundModulationParameter.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* AudioModulationExtensionId = TEXT("neostack.audio-modulation");

	TMap<FString, FString> BuildAudioModulationAssetAliases()
	{
		return {
			{ TEXT("soundcontrolbus"), TEXT("/Script/AudioModulation.SoundControlBus") },
			{ TEXT("sound_control_bus"), TEXT("/Script/AudioModulation.SoundControlBus") },
			{ TEXT("soundcontrolbusmix"), TEXT("/Script/AudioModulation.SoundControlBusMix") },
			{ TEXT("sound_control_bus_mix"), TEXT("/Script/AudioModulation.SoundControlBusMix") },
			{ TEXT("soundmodulationpatch"), TEXT("/Script/AudioModulation.SoundModulationPatch") },
			{ TEXT("sound_modulation_patch"), TEXT("/Script/AudioModulation.SoundModulationPatch") },
			{ TEXT("soundmodulationparameter"), TEXT("/Script/AudioModulation.SoundModulationParameter") },
			{ TEXT("sound_modulation_parameter"), TEXT("/Script/AudioModulation.SoundModulationParameter") },
			{ TEXT("soundmodulationparameterscaled"), TEXT("/Script/AudioModulation.SoundModulationParameterScaled") },
			{ TEXT("sound_modulation_parameter_scaled"), TEXT("/Script/AudioModulation.SoundModulationParameterScaled") },
			{ TEXT("soundmodulationparameterfrequency"), TEXT("/Script/AudioModulation.SoundModulationParameterFrequency") },
			{ TEXT("sound_modulation_parameter_frequency"), TEXT("/Script/AudioModulation.SoundModulationParameterFrequency") },
			{ TEXT("soundmodulationparameterlpffrequency"), TEXT("/Script/AudioModulation.SoundModulationParameterLPFFrequency") },
			{ TEXT("sound_modulation_parameter_lpf_frequency"), TEXT("/Script/AudioModulation.SoundModulationParameterLPFFrequency") },
			{ TEXT("soundmodulationparameterhpffrequency"), TEXT("/Script/AudioModulation.SoundModulationParameterHPFFrequency") },
			{ TEXT("sound_modulation_parameter_hpf_frequency"), TEXT("/Script/AudioModulation.SoundModulationParameterHPFFrequency") },
			{ TEXT("soundmodulationparameterbipolar"), TEXT("/Script/AudioModulation.SoundModulationParameterBipolar") },
			{ TEXT("sound_modulation_parameter_bipolar"), TEXT("/Script/AudioModulation.SoundModulationParameterBipolar") },
			{ TEXT("soundmodulationparametervolume"), TEXT("/Script/AudioModulation.SoundModulationParameterVolume") },
			{ TEXT("sound_modulation_parameter_volume"), TEXT("/Script/AudioModulation.SoundModulationParameterVolume") },
			{ TEXT("soundmodulationparameteradditive"), TEXT("/Script/AudioModulation.SoundModulationParameterAdditive") },
			{ TEXT("sound_modulation_parameter_additive"), TEXT("/Script/AudioModulation.SoundModulationParameterAdditive") },
			{ TEXT("soundmodulationgeneratorlfo"), TEXT("/Script/AudioModulation.SoundModulationGeneratorLFO") },
			{ TEXT("sound_modulation_generator_lfo"), TEXT("/Script/AudioModulation.SoundModulationGeneratorLFO") },
			{ TEXT("soundmodulationgeneratoradenvelope"), TEXT("/Script/AudioModulation.SoundModulationGeneratorADEnvelope") },
			{ TEXT("sound_modulation_generator_ad_envelope"), TEXT("/Script/AudioModulation.SoundModulationGeneratorADEnvelope") },
			{ TEXT("soundmodulationgeneratorenvelopefollower"), TEXT("/Script/AudioModulation.SoundModulationGeneratorEnvelopeFollower") },
			{ TEXT("sound_modulation_generator_envelope_follower"), TEXT("/Script/AudioModulation.SoundModulationGeneratorEnvelopeFollower") }
		};
	}

	TArray<FString> BuildAudioModulationAssetAliasNames()
	{
		TArray<FString> Names;
		for (const TPair<FString, FString>& Pair : BuildAudioModulationAssetAliases())
		{
			Names.Add(Pair.Key);
		}
		return Names;
	}

	FNeoStackExtensionDescriptor BuildAudioModulationDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = AudioModulationExtensionId;
		Descriptor.DisplayName = TEXT("Audio Modulation");
		Descriptor.ModuleName = TEXT("NSAI_AudioModulation_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Audio Modulation assets.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("modulation") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	sol::table BuildAudioModulationSettingsInfo(sol::state_view Lua)
	{
		const UAudioModulationSettings* Settings = GetDefault<UAudioModulationSettings>();
		sol::table Info = Lua.create_table();
		if (!Settings)
		{
			Info["parameter_count"] = 0;
			Info["parameters"] = Lua.create_table();
			return Info;
		}

		sol::table Parameters = Lua.create_table();
		for (int32 Index = 0; Index < Settings->Parameters.Num(); ++Index)
		{
			const FSoftObjectPath& Path = Settings->Parameters[Index];
			sol::table Entry = Lua.create_table();
			Entry["index"] = Index + 1;
			Entry["path"] = TCHAR_TO_UTF8(*Path.ToString());
			Entry["asset_name"] = TCHAR_TO_UTF8(*Path.GetAssetName());

			UObject* Loaded = Path.ResolveObject();
			if (!Loaded)
			{
				Loaded = Path.TryLoad();
			}

			USoundModulationParameter* Parameter = Cast<USoundModulationParameter>(Loaded);
			Entry["is_loaded_parameter"] = Parameter != nullptr;
			Entry["class"] = Parameter ? TCHAR_TO_UTF8(*Parameter->GetClass()->GetName()) : "";
			Parameters[Index + 1] = Entry;
		}

		Info["parameter_count"] = Settings->Parameters.Num();
		Info["parameters"] = Parameters;
		return Info;
	}

	void BindAudioModulationLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("audio_modulation_settings", [&Lua, &Session]()
		{
			sol::table Api = Lua.create_table();

			Api["info"] = [](sol::table, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				return sol::make_object(LuaView, BuildAudioModulationSettingsInfo(LuaView));
			};

			Api["register_parameters"] = [&Session](sol::table, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const UAudioModulationSettings* Settings = GetDefault<UAudioModulationSettings>();
				if (!Settings)
				{
					Session.Log(TEXT("[FAIL] audio_modulation_settings.register_parameters -> UAudioModulationSettings unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				Settings->RegisterParameters();
				Session.Log(TEXT("[OK] audio_modulation_settings.register_parameters"));
				return sol::make_object(LuaView, BuildAudioModulationSettingsInfo(LuaView));
			};

			Api["find_parameter"] = [&Session](sol::table, const std::string& NameArg, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const UAudioModulationSettings* Settings = GetDefault<UAudioModulationSettings>();
				if (!Settings)
				{
					Session.Log(TEXT("[FAIL] audio_modulation_settings.find_parameter -> UAudioModulationSettings unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString Name(UTF8_TO_TCHAR(NameArg.c_str()));
				USoundModulationParameter* Parameter = Settings->GetModulationParameter(Name);
				if (!Parameter)
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Info = LuaView.create_table();
				Info["name"] = TCHAR_TO_UTF8(*Parameter->GetName());
				Info["path"] = TCHAR_TO_UTF8(*Parameter->GetPathName());
				Info["class"] = TCHAR_TO_UTF8(*Parameter->GetClass()->GetName());
				return sol::make_object(LuaView, Info);
			};

			return Api;
		});
	}
}

class FNSAI_AudioModulationModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildAudioModulationAssetAliases());
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildAudioModulationDescriptor());
		Registrar.RegisterLuaBinding(
			AudioModulationExtensionId,
			TEXT("AudioModulation"),
			{
				{ TEXT("audio_modulation_settings()"), TEXT("Return Audio Modulation project settings inspection helpers."), TEXT("table") },
				{ TEXT("audio_modulation_settings():info()"), TEXT("Inspect UAudioModulationSettings default parameter references."), TEXT("table") },
				{ TEXT("audio_modulation_settings():register_parameters()"), TEXT("Call UAudioModulationSettings::RegisterParameters and inspect loaded parameter references."), TEXT("table") },
				{ TEXT("audio_modulation_settings():find_parameter(name)"), TEXT("Call UAudioModulationSettings::GetModulationParameter by asset name."), TEXT("table or nil") }
			},
			FLuaBindingFunc::CreateStatic(&BindAudioModulationLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(AudioModulationExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildAudioModulationAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_AudioModulationModule, NSAI_AudioModulation_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIAudioModulationIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIAudioModulationIntegrationUnavailableModule, NSAI_AudioModulation_Integration)
#endif

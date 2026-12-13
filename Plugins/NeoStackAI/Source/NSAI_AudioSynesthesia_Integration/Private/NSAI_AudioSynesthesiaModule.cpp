#ifndef WITH_NSAI_AUDIOSYNESTHESIA_INTEGRATION
#define WITH_NSAI_AUDIOSYNESTHESIA_INTEGRATION 0
#endif
#if WITH_NSAI_AUDIOSYNESTHESIA_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "AudioAnalyzerNRTFacade.h"
#include "AudioAnalyzerNRT.h"
#include "ConstantQNRT.h"
#include "LoudnessNRT.h"
#include "Lua/LuaBindingRegistry.h"
#include "OnsetNRT.h"
#include "Sound/SoundWave.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* AudioSynesthesiaExtensionId = TEXT("neostack.audio-synesthesia");

	TMap<FString, FString> BuildAudioSynesthesiaAssetAliases()
	{
		return {
			{ TEXT("loudnessnrtsettings"), TEXT("/Script/AudioSynesthesia.LoudnessNRTSettings") },
			{ TEXT("loudness_nrt_settings"), TEXT("/Script/AudioSynesthesia.LoudnessNRTSettings") },
			{ TEXT("loudnessnrt"), TEXT("/Script/AudioSynesthesia.LoudnessNRT") },
			{ TEXT("loudness_nrt"), TEXT("/Script/AudioSynesthesia.LoudnessNRT") },
			{ TEXT("constantqnrtsettings"), TEXT("/Script/AudioSynesthesia.ConstantQNRTSettings") },
			{ TEXT("constant_q_nrt_settings"), TEXT("/Script/AudioSynesthesia.ConstantQNRTSettings") },
			{ TEXT("constantqnrt"), TEXT("/Script/AudioSynesthesia.ConstantQNRT") },
			{ TEXT("constant_q_nrt"), TEXT("/Script/AudioSynesthesia.ConstantQNRT") },
			{ TEXT("onsetnrtsettings"), TEXT("/Script/AudioSynesthesia.OnsetNRTSettings") },
			{ TEXT("onset_nrt_settings"), TEXT("/Script/AudioSynesthesia.OnsetNRTSettings") },
			{ TEXT("onsetnrt"), TEXT("/Script/AudioSynesthesia.OnsetNRT") },
			{ TEXT("onset_nrt"), TEXT("/Script/AudioSynesthesia.OnsetNRT") },
			{ TEXT("loudnesssettings"), TEXT("/Script/AudioSynesthesia.LoudnessSettings") },
			{ TEXT("loudness_settings"), TEXT("/Script/AudioSynesthesia.LoudnessSettings") },
			{ TEXT("constantqsettings"), TEXT("/Script/AudioSynesthesia.ConstantQSettings") },
			{ TEXT("constant_q_settings"), TEXT("/Script/AudioSynesthesia.ConstantQSettings") },
			{ TEXT("lkfssettings"), TEXT("/Script/AudioSynesthesia.LKFSSettings") },
			{ TEXT("lkfs_settings"), TEXT("/Script/AudioSynesthesia.LKFSSettings") },
			{ TEXT("metersettings"), TEXT("/Script/AudioSynesthesia.MeterSettings") },
			{ TEXT("meter_settings"), TEXT("/Script/AudioSynesthesia.MeterSettings") },
			{ TEXT("synesthesiaspectrumanalysissettings"), TEXT("/Script/AudioSynesthesia.SynesthesiaSpectrumAnalysisSettings") },
			{ TEXT("synesthesia_spectrum_analysis_settings"), TEXT("/Script/AudioSynesthesia.SynesthesiaSpectrumAnalysisSettings") }
		};
	}

	TArray<FString> BuildAudioSynesthesiaAssetAliasNames()
	{
		TArray<FString> Names;
		for (const TPair<FString, FString>& Pair : BuildAudioSynesthesiaAssetAliases())
		{
			Names.Add(Pair.Key);
		}
		return Names;
	}

	FNeoStackExtensionDescriptor BuildAudioSynesthesiaDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = AudioSynesthesiaExtensionId;
		Descriptor.DisplayName = TEXT("Audio Synesthesia");
		Descriptor.ModuleName = TEXT("NSAI_AudioSynesthesia_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Audio Synesthesia analyzer settings and NRT analyzer assets.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("analysis"), TEXT("synesthesia") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	USoundWave* ResolveSoundWave(const std::string& Path)
	{
		if (Path.empty())
		{
			return nullptr;
		}
		return LoadObject<USoundWave>(nullptr, UTF8_TO_TCHAR(Path.c_str()));
	}

	bool AnalyzeNRT(UAudioAnalyzerNRT* Analyzer, USoundWave* Sound, const FName FactoryName)
	{
		if (!Analyzer || !Sound || Sound->bProcedural || Sound->ChannelSizes.Num() > 0)
		{
			if (Analyzer)
			{
				Analyzer->SetResult(nullptr);
			}
			return false;
		}

		TArray<uint8> RawWaveData;
		uint32 SampleRate = 0;
		uint16 NumChannels = 0;
		if (!Sound->GetImportedSoundWaveData(RawWaveData, SampleRate, NumChannels) || SampleRate == 0 || NumChannels == 0)
		{
			Analyzer->SetResult(nullptr);
			return false;
		}

		Analyzer->Modify();
		Analyzer->Sound = Sound;
		Audio::FAnalyzerNRTFacade AnalyzerFacade(Analyzer->GetSettings(SampleRate, NumChannels), FactoryName);
		TUniquePtr<Audio::IAnalyzerNRTResult> SyncResult = AnalyzerFacade.AnalyzePCM16Audio(RawWaveData, NumChannels, SampleRate);
		if (!SyncResult.IsValid())
		{
			Analyzer->SetResult(nullptr);
			return false;
		}

		Analyzer->SetResult(UAudioAnalyzerNRT::FResultSharedPtr(SyncResult.Release()));
		Analyzer->GetPackage()->MarkPackageDirty();
		return Analyzer->DurationInSeconds > 0.f;
	}

	sol::table FloatArrayToTable(sol::state_view Lua, const TArray<float>& Values)
	{
		sol::table Table = Lua.create_table();
		int32 LuaIndex = 0;
		for (float Value : Values)
		{
			Table[++LuaIndex] = Value;
		}
		return Table;
	}

	sol::object BuildNRTSample(
		sol::state_view Lua,
		UAudioAnalyzerNRT* Analyzer,
		const double RequestedTime,
		const int32 Channel)
	{
		if (!Analyzer || !FMath::IsFinite(RequestedTime) || Channel < 0)
		{
			return sol::make_object(Lua, sol::lua_nil);
		}

		const float SampleTime = FMath::Clamp(
			static_cast<float>(RequestedTime),
			0.0f,
			FMath::Max(0.0f, Analyzer->DurationInSeconds));
		sol::table Sample = Lua.create_table();
		Sample["valid"] = true;
		Sample["sample_time"] = SampleTime;
		Sample["channel"] = Channel;

		if (ULoudnessNRT* Loudness = Cast<ULoudnessNRT>(Analyzer))
		{
			float LoudnessValue = 0.0f;
			float NormalizedValue = 0.0f;
			Loudness->GetChannelLoudnessAtTime(SampleTime, Channel, LoudnessValue);
			Loudness->GetNormalizedChannelLoudnessAtTime(SampleTime, Channel, NormalizedValue);
			Sample["loudness"] = LoudnessValue;
			Sample["normalized_loudness"] = NormalizedValue;
			return sol::make_object(Lua, Sample);
		}

		if (UConstantQNRT* ConstantQ = Cast<UConstantQNRT>(Analyzer))
		{
			TArray<float> ConstantQValues;
			TArray<float> NormalizedValues;
			ConstantQ->GetChannelConstantQAtTime(SampleTime, Channel, ConstantQValues);
			ConstantQ->GetNormalizedChannelConstantQAtTime(SampleTime, Channel, NormalizedValues);
			Sample["constantq_count"] = ConstantQValues.Num();
			Sample["constantq"] = FloatArrayToTable(Lua, ConstantQValues);
			Sample["normalized_constantq_count"] = NormalizedValues.Num();
			Sample["normalized_constantq"] = FloatArrayToTable(Lua, NormalizedValues);
			return sol::make_object(Lua, Sample);
		}

		return sol::make_object(Lua, sol::lua_nil);
	}

	sol::table BuildNRTInfo(sol::state_view Lua, UAudioAnalyzerNRT* Analyzer)
	{
		sol::table Info = Lua.create_table();
		Info["valid"] = Analyzer != nullptr;
		if (!Analyzer)
		{
			return Info;
		}

		Info["class"] = TCHAR_TO_UTF8(*Analyzer->GetClass()->GetName());
		Info["sound"] = Analyzer->Sound ? TCHAR_TO_UTF8(*Analyzer->Sound->GetPathName()) : "";
		Info["duration"] = Analyzer->DurationInSeconds;

		if (ULoudnessNRT* Loudness = Cast<ULoudnessNRT>(Analyzer))
		{
			float LoudnessValue = 0.0f;
			float NormalizedValue = 0.0f;
			const float SampleTime = FMath::Max(0.0f, Analyzer->DurationInSeconds * 0.5f);
			Loudness->GetLoudnessAtTime(SampleTime, LoudnessValue);
			Loudness->GetNormalizedLoudnessAtTime(SampleTime, NormalizedValue);
			Info["sample_time"] = SampleTime;
			Info["loudness"] = LoudnessValue;
			Info["normalized_loudness"] = NormalizedValue;
		}
		else if (UConstantQNRT* ConstantQ = Cast<UConstantQNRT>(Analyzer))
		{
			TArray<float> ConstantQValues;
			TArray<float> NormalizedValues;
			const float SampleTime = FMath::Max(0.0f, Analyzer->DurationInSeconds * 0.5f);
			ConstantQ->GetChannelConstantQAtTime(SampleTime, 0, ConstantQValues);
			ConstantQ->GetNormalizedChannelConstantQAtTime(SampleTime, 0, NormalizedValues);
			Info["sample_time"] = SampleTime;
			Info["constantq_count"] = ConstantQValues.Num();
			Info["constantq"] = FloatArrayToTable(Lua, ConstantQValues);
			Info["normalized_constantq_count"] = NormalizedValues.Num();
			Info["normalized_constantq"] = FloatArrayToTable(Lua, NormalizedValues);
		}
		else if (UOnsetNRT* Onset = Cast<UOnsetNRT>(Analyzer))
		{
			TArray<float> Timestamps;
			TArray<float> Strengths;
			TArray<float> NormalizedTimestamps;
			TArray<float> NormalizedStrengths;
			Onset->GetChannelOnsetsBetweenTimes(0.0f, Analyzer->DurationInSeconds, 0, Timestamps, Strengths);
			Onset->GetNormalizedChannelOnsetsBetweenTimes(0.0f, Analyzer->DurationInSeconds, 0, NormalizedTimestamps, NormalizedStrengths);
			Info["onset_count"] = Timestamps.Num();
			Info["onset_timestamps"] = FloatArrayToTable(Lua, Timestamps);
			Info["onset_strengths"] = FloatArrayToTable(Lua, Strengths);
			Info["normalized_onset_count"] = NormalizedTimestamps.Num();
			Info["normalized_onset_timestamps"] = FloatArrayToTable(Lua, NormalizedTimestamps);
			Info["normalized_onset_strengths"] = FloatArrayToTable(Lua, NormalizedStrengths);
		}

		return Info;
	}

	FName GetFactoryNameForAnalyzer(UAudioAnalyzerNRT* Analyzer)
	{
		if (Analyzer->IsA<ULoudnessNRT>())
		{
			return TEXT("LoudnessNRTFactory");
		}
		if (Analyzer->IsA<UConstantQNRT>())
		{
			return TEXT("ConstantQNRTFactory");
		}
		if (Analyzer->IsA<UOnsetNRT>())
		{
			return TEXT("OnsetNRTFactory");
		}
		return NAME_None;
	}

	void BindAudioSynesthesiaLua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("audio_synesthesia_nrt", [](sol::this_state S, const std::string& AnalyzerPath) -> sol::object
		{
			sol::state_view State(S);
			UAudioAnalyzerNRT* Analyzer = LoadObject<UAudioAnalyzerNRT>(nullptr, UTF8_TO_TCHAR(AnalyzerPath.c_str()));
			if (!Analyzer)
			{
				return sol::lua_nil;
			}

			sol::table Handle = State.create_table();
			Handle["path"] = TCHAR_TO_UTF8(*Analyzer->GetPathName());

			Handle.set_function("info", [Analyzer](sol::this_state InnerS) -> sol::object
			{
				return sol::make_object(InnerS, BuildNRTInfo(sol::state_view(InnerS), Analyzer));
			});

			Handle.set_function("analyze", [Analyzer](sol::this_state InnerS, sol::table, const std::string& SoundPath) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				USoundWave* Sound = ResolveSoundWave(SoundPath);
				const FName FactoryName = GetFactoryNameForAnalyzer(Analyzer);
				if (!Sound || FactoryName.IsNone() || !AnalyzeNRT(Analyzer, Sound, FactoryName))
				{
					return sol::lua_nil;
				}
				return sol::make_object(InnerS, BuildNRTInfo(InnerState, Analyzer));
			});

			Handle.set_function("sample", [Analyzer](
				sol::this_state InnerS,
				sol::table,
				const double TimeSeconds,
				sol::optional<int32> Channel) -> sol::object
			{
				return BuildNRTSample(sol::state_view(InnerS), Analyzer, TimeSeconds, Channel.value_or(0));
			});

			return sol::make_object(S, Handle);
		});
	}
}

class FNSAI_AudioSynesthesiaModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildAudioSynesthesiaAssetAliases());
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildAudioSynesthesiaDescriptor());
		Registrar.RegisterLuaBinding(
			AudioSynesthesiaExtensionId,
			TEXT("AudioSynesthesia"),
			{
				{ TEXT("audio_synesthesia_nrt(asset_path)"), TEXT("Open an Audio Synesthesia NRT analyzer asset handle"), TEXT("handle or nil") },
				{ TEXT("handle:analyze(sound_wave_path)"), TEXT("Run the analyzer synchronously over imported PCM16 SoundWave data"), TEXT("analysis info or nil") },
				{ TEXT("handle:sample(time_seconds, channel?)"), TEXT("Sample timestamped Loudness or Constant-Q analyzer values; time is clamped to analyzed duration"), TEXT("sample info or nil") },
				{ TEXT("handle:info()"), TEXT("Inspect current analyzer result duration and sampled query state"), TEXT("analysis info") },
			},
			FLuaBindingFunc::CreateStatic(&BindAudioSynesthesiaLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(AudioSynesthesiaExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildAudioSynesthesiaAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_AudioSynesthesiaModule, NSAI_AudioSynesthesia_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIAudioSynesthesiaIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIAudioSynesthesiaIntegrationUnavailableModule, NSAI_AudioSynesthesia_Integration)
#endif

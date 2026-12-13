// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Lua/LuaStr.h"
#include "Tools/NeoStackToolUtils.h"
#include "ScopedTransaction.h"

#include "ActiveSound.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "Engine/World.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundNode.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundNodeWavePlayer.h"
#include "Sound/SoundEffectSource.h"
#include "Sound/SoundSourceBusSend.h"
#include "Sound/SoundSubmixSend.h"
#include "Sound/SoundSourceBus.h"
#include "Sound/AudioBus.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ============================================================================
// HELPERS
// ============================================================================

static int32 GetSoundCueNodeCount(const USoundCue* Cue)
{
#if WITH_EDITORONLY_DATA
	return Cue ? Cue->AllNodes.Num() : 0;
#else
	(void)Cue;
	return 0;
#endif
}

static bool HasSoundCueGraph(const USoundCue* Cue)
{
#if WITH_EDITORONLY_DATA
	return Cue && Cue->SoundCueGraph != nullptr;
#else
	(void)Cue;
	return false;
#endif
}

static const char* VirtualizationModeToString(EVirtualizationMode Mode)
{
	switch (Mode)
	{
	case EVirtualizationMode::Disabled:        return "disabled";
	case EVirtualizationMode::PlayWhenSilent:  return "play_when_silent";
	case EVirtualizationMode::Restart:         return "restart";
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	case EVirtualizationMode::SeekRestart:     return "seek_restart";
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
	default:                                   return "disabled";
	}
}

namespace SoundCueHelpers {
static const char* AttenuationShapeToString(EAttenuationShape::Type Shape)
{
	switch (Shape)
	{
	case EAttenuationShape::Sphere:  return "sphere";
	case EAttenuationShape::Capsule: return "capsule";
	case EAttenuationShape::Box:     return "box";
	case EAttenuationShape::Cone:    return "cone";
	default:                         return "sphere";
	}
}
} // namespace SoundCueHelpers

static bool TrySetSeekRestartMode(USoundCue* Cue, const FString& ModeStr)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	if (ModeStr.Equals(TEXT("seek_restart"), ESearchCase::IgnoreCase) || ModeStr.Equals(TEXT("SeekRestart"), ESearchCase::IgnoreCase))
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Cue->VirtualizationMode = EVirtualizationMode::SeekRestart;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		return true;
	}
#endif
	return false;
}

static const char* DistanceAlgorithmToString(EAttenuationDistanceModel Algo)
{
	switch (Algo)
	{
	case EAttenuationDistanceModel::Linear:       return "linear";
	case EAttenuationDistanceModel::Logarithmic:  return "logarithmic";
	case EAttenuationDistanceModel::Inverse:      return "inverse";
	case EAttenuationDistanceModel::LogReverse:   return "log_reverse";
	case EAttenuationDistanceModel::NaturalSound: return "natural_sound";
	case EAttenuationDistanceModel::Custom:       return "custom";
	default:                                      return "linear";
	}
}

static const char* SpatializationToString(ESoundSpatializationAlgorithm Algo)
{
	switch (Algo)
	{
	case SPATIALIZATION_Default: return "default";
	case SPATIALIZATION_HRTF:    return "hrtf";
	default:                     return "default";
	}
}

static sol::table BuildAttenuationTable(sol::state_view& Lua, const FSoundAttenuationSettings& Atten)
{
	sol::table AttenT = Lua.create_table();

	AttenT["attenuate"] = static_cast<bool>(Atten.bAttenuate);
	AttenT["spatialize"] = static_cast<bool>(Atten.bSpatialize);
	AttenT["shape"] = SoundCueHelpers::AttenuationShapeToString(Atten.AttenuationShape);

	sol::table Extents = Lua.create_table();
	Extents["x"] = Atten.AttenuationShapeExtents.X;
	Extents["y"] = Atten.AttenuationShapeExtents.Y;
	Extents["z"] = Atten.AttenuationShapeExtents.Z;
	AttenT["shape_extents"] = Extents;

	AttenT["falloff_distance"] = Atten.FalloffDistance;
	AttenT["db_attenuation_at_max"] = Atten.dBAttenuationAtMax;
	AttenT["distance_algorithm"] = DistanceAlgorithmToString(Atten.DistanceAlgorithm);

	AttenT["lpf_enabled"] = static_cast<bool>(Atten.bAttenuateWithLPF);
	AttenT["lpf_radius_min"] = Atten.LPFRadiusMin;
	AttenT["lpf_radius_max"] = Atten.LPFRadiusMax;
	AttenT["lpf_freq_min"] = Atten.LPFFrequencyAtMin;
	AttenT["lpf_freq_max"] = Atten.LPFFrequencyAtMax;
	AttenT["hpf_freq_min"] = Atten.HPFFrequencyAtMin;
	AttenT["hpf_freq_max"] = Atten.HPFFrequencyAtMax;

	AttenT["occlusion"] = static_cast<bool>(Atten.bEnableOcclusion);
	AttenT["reverb_send"] = static_cast<bool>(Atten.bEnableReverbSend);
	AttenT["spatialization_algorithm"] = SpatializationToString(Atten.SpatializationAlgorithm);

	return AttenT;
}

static bool BuildSoundCueNodeList(const USoundCue* Cue, sol::state_view& Lua, sol::table& Result, int32& OutCount)
{
#if WITH_EDITORONLY_DATA
	OutCount = Cue ? Cue->AllNodes.Num() : 0;
	if (!Cue)
	{
		return false;
	}

	for (int32 i = 0; i < Cue->AllNodes.Num(); i++)
	{
		USoundNode* Node = Cue->AllNodes[i];
		if (!Node) continue;

		sol::table E = Lua.create_table();
		E["index"] = i + 1;
		E["class"] = TCHAR_TO_UTF8(*Node->GetClass()->GetName());
		E["name"] = TCHAR_TO_UTF8(*Node->GetName());
		E["child_count"] = static_cast<int>(Node->ChildNodes.Num());

		if (UEdGraphNode* GraphNode = Node->GetGraphNode())
		{
			E["node_pos_x"] = GraphNode->NodePosX;
			E["node_pos_y"] = GraphNode->NodePosY;

			sol::table InputPins = Lua.create_table();
			int32 InputIndex = 1;
			for (UEdGraphPin* Pin : GraphNode->Pins)
			{
				if (!Pin || Pin->Direction != EGPD_Input)
				{
					continue;
				}

				sol::table PinInfo = Lua.create_table();
				PinInfo["index"] = InputIndex;
				PinInfo["name"] = TCHAR_TO_UTF8(*Pin->PinName.ToString());
				PinInfo["friendly_name"] = TCHAR_TO_UTF8(*Pin->PinFriendlyName.ToString());
				PinInfo["linked_to_count"] = Pin->LinkedTo.Num();
				InputPins[InputIndex++] = PinInfo;
			}
			E["input_pins"] = InputPins;
			E["input_pin_count"] = InputIndex - 1;
		}

		if (USoundNodeWavePlayer* WavePlayer = Cast<USoundNodeWavePlayer>(Node))
		{
			USoundWave* Wave = WavePlayer->GetSoundWave();
			if (Wave)
			{
				E["sound_wave"] = TCHAR_TO_UTF8(*Wave->GetPathName());
				E["sound_wave_name"] = TCHAR_TO_UTF8(*Wave->GetName());
			}
			E["is_looping"] = static_cast<bool>(WavePlayer->bLooping);
		}

		if (Node->ChildNodes.Num() > 0)
		{
			sol::table ChildIndices = Lua.create_table();
			int32 ChildIdx = 1;
			for (USoundNode* ChildNode : Node->ChildNodes)
			{
				if (!ChildNode) continue;
				const int32 ChildAllNodesIndex = Cue->AllNodes.IndexOfByKey(ChildNode);
				if (ChildAllNodesIndex != INDEX_NONE)
				{
					ChildIndices[ChildIdx++] = ChildAllNodesIndex + 1;
				}
			}
			E["children"] = ChildIndices;
		}

		Result[i + 1] = E;
	}

	return true;
#else
	(void)Cue;
	(void)Lua;
	(void)Result;
	OutCount = 0;
	return false;
#endif
}

static const char* SubmixSendStageToString(ESubmixSendStage Stage)
{
	switch (Stage)
	{
	case ESubmixSendStage::PostDistanceAttenuation: return "post_distance_attenuation";
	case ESubmixSendStage::PreDistanceAttenuation:  return "pre_distance_attenuation";
	default:                                         return "post_distance_attenuation";
	}
}

static const char* SendLevelControlToString(ESendLevelControlMethod Method)
{
	switch (Method)
	{
	case ESendLevelControlMethod::Linear:      return "linear";
	case ESendLevelControlMethod::CustomCurve: return "custom_curve";
	case ESendLevelControlMethod::Manual:      return "manual";
	default:                                    return "manual";
	}
}

static const char* BusSendControlToString(ESourceBusSendLevelControlMethod Method)
{
	switch (Method)
	{
	case ESourceBusSendLevelControlMethod::Linear:      return "linear";
	case ESourceBusSendLevelControlMethod::CustomCurve: return "custom_curve";
	case ESourceBusSendLevelControlMethod::Manual:      return "manual";
	default:                                             return "manual";
	}
}

static bool TryReadSoundCuePIEInstance(
	const sol::table& Opts,
	int32& OutPIEInstance,
	FString& OutError)
{
	const sol::object ValueObject = Opts["pie_instance"];
	if (!ValueObject.valid() || ValueObject == sol::lua_nil)
	{
		OutPIEInstance = 0;
		return true;
	}

	double Value = 0.0;
	if (ValueObject.is<int>())
	{
		Value = static_cast<double>(ValueObject.as<int>());
	}
	else if (ValueObject.is<double>())
	{
		Value = ValueObject.as<double>();
	}
	else
	{
		OutError = TEXT("pie_instance must be a non-negative integer");
		return false;
	}

	if (!FMath::IsFinite(Value)
		|| Value != FMath::TruncToDouble(Value)
		|| Value < 0.0
		|| Value > static_cast<double>(MAX_int32))
	{
		OutError = TEXT("pie_instance must be a non-negative integer");
		return false;
	}

	OutPIEInstance = static_cast<int32>(Value);
	return true;
}

struct FSoundCueRuntimeWaveSnapshot
{
	FString WavePath;
	FString WaveName;
	FString WaveInstanceHash;
	FString SoundSubmixPath;
	float Volume = 0.0f;
	float AudibleVolume = 0.0f;
	float ActualVolume = 0.0f;
	float DistanceAttenuation = 0.0f;
	float OcclusionAttenuation = 0.0f;
	float DynamicVolume = 0.0f;
	float Pitch = 0.0f;
	float ListenerDistance = 0.0f;
	float PlaybackTime = 0.0f;
	float PlaybackPercent = 0.0f;
	int32 SubmixSendCount = 0;
	int32 BusSendCount = 0;
	bool bStarted = false;
	bool bFinished = false;
	bool bPlaying = false;
	bool bEnableBusSends = false;
	bool bEnableBaseSubmix = false;
	bool bEnableSubmixSends = false;
	ELoopingMode LoopingMode = LOOP_Never;
};

struct FSoundCueRuntimeActiveSoundSnapshot
{
	FString InstanceId;
	FString AudioComponentId;
	FString AudioComponentName;
	FString OwnerName;
	float PlaybackTime = 0.0f;
	float Volume = 0.0f;
	float Pitch = 0.0f;
	bool bPlayingAudio = false;
	bool bPaused = false;
	bool bVirtualized = false;
	TArray<FSoundCueRuntimeWaveSnapshot> Waves;
};

struct FSoundCueRuntimeSnapshot
{
	uint32 AudioDeviceId = 0;
	int32 TotalActiveSoundCount = 0;
	TArray<FSoundCueRuntimeActiveSoundSnapshot> ActiveSounds;
};

static const char* LoopingModeToString(ELoopingMode Mode)
{
	switch (Mode)
	{
	case LOOP_Never:            return "never";
	case LOOP_WithNotification: return "with_notification";
	case LOOP_Forever:          return "forever";
	default:                    return "never";
	}
}

static bool CaptureSoundCueRuntimeSnapshot(
	USoundCue* Cue,
	UWorld* World,
	FSoundCueRuntimeSnapshot& OutSnapshot)
{
	if (!IsValid(Cue) || !IsValid(World))
	{
		return false;
	}

	FAudioDevice* AudioDevice = World->GetAudioDeviceRaw();
	if (!AudioDevice)
	{
		return false;
	}

	const uint32 WorldId = World->GetUniqueID();
	TSharedRef<FSoundCueRuntimeSnapshot, ESPMode::ThreadSafe> Snapshot =
		MakeShared<FSoundCueRuntimeSnapshot, ESPMode::ThreadSafe>();
	Snapshot->AudioDeviceId = AudioDevice->DeviceID;

	// FAudioDevice::GetActiveSounds() and FActiveSound::GetWaveInstances() are
	// audio-thread-owned. Copy scalar/string values there and cross the
	// boundary only after an engine audio-command fence has retired.
	FAudioThread::RunCommandOnAudioThread(
		[AudioDevice, Cue, WorldId, Snapshot]()
		{
			const TArray<FActiveSound*>& ActiveSounds = AudioDevice->GetActiveSounds();
			Snapshot->TotalActiveSoundCount = ActiveSounds.Num();
			for (const FActiveSound* ActiveSound : ActiveSounds)
			{
				if (!ActiveSound
					|| ActiveSound->GetSound() != Cue
					|| ActiveSound->GetWorldID() != WorldId)
				{
					continue;
				}

				FSoundCueRuntimeActiveSoundSnapshot ActiveSnapshot;
				ActiveSnapshot.InstanceId = LexToString(ActiveSound->GetInstanceID());
				ActiveSnapshot.AudioComponentId = LexToString(ActiveSound->GetAudioComponentID());
				ActiveSnapshot.AudioComponentName = ActiveSound->GetAudioComponentName();
				ActiveSnapshot.OwnerName = ActiveSound->GetOwnerName();
				ActiveSnapshot.PlaybackTime = ActiveSound->PlaybackTime;
				ActiveSnapshot.Volume = ActiveSound->GetVolume();
				ActiveSnapshot.Pitch = ActiveSound->GetPitch();
				ActiveSnapshot.bPlayingAudio = ActiveSound->IsPlayingAudio();
				ActiveSnapshot.bPaused = ActiveSound->bIsPaused;
				ActiveSnapshot.bVirtualized = ActiveSound->bHasVirtualized;

				for (const TPair<UPTRINT, FWaveInstance*>& Pair : ActiveSound->GetWaveInstances())
				{
					const FWaveInstance* WaveInstance = Pair.Value;
					if (!WaveInstance)
					{
						continue;
					}

					FSoundCueRuntimeWaveSnapshot WaveSnapshot;
					if (WaveInstance->WaveData)
					{
						WaveSnapshot.WavePath = WaveInstance->WaveData->GetPathName();
						WaveSnapshot.WaveName = WaveInstance->WaveData->GetName();
					}
					WaveSnapshot.WaveInstanceHash =
						LexToString(static_cast<uint64>(WaveInstance->WaveInstanceHash));
					if (WaveInstance->SoundSubmix)
					{
						WaveSnapshot.SoundSubmixPath =
							WaveInstance->SoundSubmix->GetPathName();
					}
					WaveSnapshot.Volume = WaveInstance->GetVolume();
					WaveSnapshot.AudibleVolume =
						WaveInstance->GetVolumeWithDistanceAndOcclusionAttenuation()
						* WaveInstance->GetDynamicVolume();
					WaveSnapshot.ActualVolume = WaveInstance->GetActualVolume();
					WaveSnapshot.DistanceAttenuation =
						WaveInstance->GetDistanceAttenuation();
					WaveSnapshot.OcclusionAttenuation =
						WaveInstance->GetOcclusionAttenuation();
					WaveSnapshot.DynamicVolume = WaveInstance->GetDynamicVolume();
					WaveSnapshot.Pitch = WaveInstance->GetPitch();
					WaveSnapshot.ListenerDistance =
						WaveInstance->ListenerToSoundDistance;
					WaveSnapshot.PlaybackTime = WaveInstance->PlaybackTime;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
					WaveSnapshot.PlaybackPercent = WaveInstance->PlaybackPercent;
#else
					if (WaveInstance->WaveData)
					{
						const float Duration = WaveInstance->WaveData->GetDuration();
						if (Duration > SMALL_NUMBER)
						{
							const float Percentage = WaveInstance->PlaybackTime / Duration;
							WaveSnapshot.PlaybackPercent =
								WaveInstance->LoopingMode == LOOP_Never
									? FMath::Clamp(Percentage, 0.0f, 1.0f)
									: FMath::Fmod(Percentage, 1.0f);
						}
					}
#endif
					WaveSnapshot.SubmixSendCount =
						WaveInstance->SoundSubmixSends.Num();
					WaveSnapshot.BusSendCount =
						WaveInstance->BusSends[static_cast<int32>(EBusSendType::PreEffect)].Num()
						+ WaveInstance->BusSends[static_cast<int32>(EBusSendType::PostEffect)].Num();
					WaveSnapshot.bStarted = WaveInstance->bIsStarted;
					WaveSnapshot.bFinished = WaveInstance->bIsFinished;
					WaveSnapshot.bPlaying = WaveInstance->IsPlaying();
					WaveSnapshot.bEnableBusSends = WaveInstance->bEnableBusSends;
					WaveSnapshot.bEnableBaseSubmix = WaveInstance->bEnableBaseSubmix;
					WaveSnapshot.bEnableSubmixSends = WaveInstance->bEnableSubmixSends;
					WaveSnapshot.LoopingMode = WaveInstance->LoopingMode;
					ActiveSnapshot.Waves.Add(MoveTemp(WaveSnapshot));
				}

				Snapshot->ActiveSounds.Add(MoveTemp(ActiveSnapshot));
			}
		});

	FAudioCommandFence AudioFence;
	AudioFence.BeginFence();
	AudioFence.Wait();
	OutSnapshot = MoveTemp(*Snapshot);
	return true;
}

// ============================================================================
// BINDING
// ============================================================================

static TArray<FLuaFunctionDoc> SoundCueDocs = {};

static void BindSoundCue(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("_enrich_sound_cue", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		USoundCue* Cue = NeoLuaAsset::Resolve<USoundCue>(FPath);
		if (!Cue) return;

		// ---- help text ----
		AssetObj["_help_text"] =
			"SoundCue enrichment methods:\n"
			"\n"
			"info() — structured summary:\n"
			"  volume, pitch, priority, virtualization_mode, sound_submix,\n"
			"  is_looping, duration, max_distance, sound_class,\n"
			"  node_count, first_node_class, override_attenuation, subtitle_priority, has_graph,\n"
			"  attenuation_settings, source_effect_chain, enable_bus_sends, enable_base_submix,\n"
			"  enable_submix_sends, bypass_volume_scale_for_priority, concurrency_count,\n"
			"  override_concurrency, max_concurrent_count\n"
			"  When override_attenuation=true, includes attenuation_overrides table:\n"
			"    attenuate, spatialize, shape, shape_extents, falloff_distance, db_attenuation_at_max,\n"
			"    distance_algorithm, lpf_enabled, lpf_radius_min/max, lpf_freq_min/max,\n"
			"    hpf_freq_min/max, occlusion, reverb_send, spatialization_algorithm\n"
			"\n"
			"list(type):\n"
			"  list(\"nodes\") — all sound nodes: {index, class, name, child_count, children, sound_wave, node_pos_x, node_pos_y, input_pins}\n"
			"  list(\"concurrency\") — concurrency set: {name, path}\n"
			"  list(\"submix_sends\") — submix sends: {submix, send_level, control_method, stage, ...}\n"
			"  list(\"bus_sends\") — post-effect bus sends: {source_bus, audio_bus, send_level, control_method, ...}\n"
			"  list(\"pre_effect_bus_sends\") — pre-effect bus sends: {source_bus, audio_bus, send_level, control_method, ...}\n"
			"  runtime_instances({pie_instance?=0}) — exact PIE audio-thread snapshot:\n"
			"    active_sound_count, wave_instance_count, active_sounds, waves; wave rows include\n"
			"    selected wave identity, audible/actual volume, distance/occlusion attenuation,\n"
			"    pitch, listener distance, playback state, looping, and routing counts.\n"
			"\n"
			"Set reflected properties with generic set():\n"
			"  set(\"VolumeMultiplier\", 1.5); set(\"PitchMultiplier\", 0.8)\n"
			"  set(\"bOverrideAttenuation\", true); set(\"bPrimeOnLoad\", true)\n"
			"  set(\"bExcludeFromRandomNodeBranchCulling\", true)\n"
			"  set(\"SoundClassObject\", \"/Path/To/SoundClass\")\n"
			"  set(\"VirtualizationMode\", \"PlayWhenSilent|Restart|Disabled|SeekRestart\")\n"
			"  set(\"AttenuationSettings\", \"/Path/To/SoundAttenuation\")\n"
			"  set(\"SourceEffectChain\", \"/Path/To/Chain\")\n"
			"  set(\"bEnableBusSends\", true); set(\"bEnableBaseSubmix\", true)\n"
			"  set(\"bEnableSubmixSends\", true); set(\"bBypassVolumeScaleForPriority\", false)\n"
			"  set(\"bOverrideConcurrency\", true); set(\"ConcurrencyOverrides.MaxCount\", 4)\n"
			"  set(\"ConcurrencySet\", {\"/Path/To/ConcurrencyAsset.Asset\"})\n"
			"  set_add(\"ConcurrencySet\", \"/Path/To/ConcurrencyAsset.Asset\")\n"
			"  set_remove(\"ConcurrencySet\", \"/Path/To/ConcurrencyAsset.Asset\")\n"
			"  set(\"AttenuationOverrides.bSpatialize\", true)\n"
			"  set(\"AttenuationOverrides.bAttenuate\", true)\n"
			"  set(\"AttenuationOverrides.FalloffDistance\", 2000)\n"
			"\n"
			"Graph editing:\n"
			"  Use read_graph() + graph editing tools (add_node, connect, etc.)\n"
			"  SoundCue graphs are now supported by the graph resolver.\n";

		// ================================================================
		// info()
		// ================================================================
		AssetObj.set_function("info", [Cue, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);

			if (!IsValid(Cue))
			{
				Session.Log(TEXT("[FAIL] info -> asset no longer valid"));
				return sol::lua_nil;
			}

			sol::table Result = Lua.create_table();

			Result["volume"] = Cue->VolumeMultiplier;
			Result["pitch"] = Cue->PitchMultiplier;
			Result["is_looping"] = Cue->IsLooping();
			Result["duration"] = Cue->GetDuration();
			Result["max_distance"] = Cue->GetMaxDistance();

			// Sound class (on USoundBase)
			USoundClass* SoundClass = Cue->SoundClassObject;
			Result["sound_class"] = SoundClass ? TCHAR_TO_UTF8(*SoundClass->GetPathName()) : "None";

			// Node info (editor-only)
			Result["node_count"] = GetSoundCueNodeCount(Cue);
			Result["has_graph"] = HasSoundCueGraph(Cue);

			// FirstNode (not editor-only)
			USoundNode* First = Cue->FirstNode;
			Result["first_node_class"] = First ? TCHAR_TO_UTF8(*First->GetClass()->GetName()) : "None";

			Result["override_attenuation"] = static_cast<bool>(Cue->bOverrideAttenuation);

			// Attenuation overrides detail (only when override is enabled)
			if (Cue->bOverrideAttenuation)
			{
				Result["attenuation_overrides"] = BuildAttenuationTable(Lua, Cue->AttenuationOverrides);
			}

			// Attenuation settings asset (when NOT overriding)
			if (Cue->AttenuationSettings)
			{
				Result["attenuation_settings"] = TCHAR_TO_UTF8(*Cue->AttenuationSettings->GetPathName());
			}

			// SubtitlePriority is protected — use the public getter
			Result["subtitle_priority"] = Cue->GetSubtitlePriority();

			Result["prime_on_load"] = static_cast<bool>(Cue->bPrimeOnLoad);

			// Priority (from USoundBase, 0-100)
			Result["priority"] = Cue->Priority;

			// VirtualizationMode (includes SeekRestart for 5.7)
			Result["virtualization_mode"] = VirtualizationModeToString(Cue->VirtualizationMode);

			// Sound submix
			if (Cue->SoundSubmixObject)
				Result["sound_submix"] = TCHAR_TO_UTF8(*Cue->SoundSubmixObject->GetPathName());

			// Source effect chain
			if (Cue->SourceEffectChain)
				Result["source_effect_chain"] = TCHAR_TO_UTF8(*Cue->SourceEffectChain->GetPathName());

			// Enable flags (from USoundBase)
			Result["enable_bus_sends"] = static_cast<bool>(Cue->bEnableBusSends);
			Result["enable_base_submix"] = static_cast<bool>(Cue->bEnableBaseSubmix);
			Result["enable_submix_sends"] = static_cast<bool>(Cue->bEnableSubmixSends);
			Result["bypass_volume_scale_for_priority"] = static_cast<bool>(Cue->bBypassVolumeScaleForPriority);

			// Concurrency
			Result["override_concurrency"] = static_cast<bool>(Cue->bOverrideConcurrency);
			if (Cue->bOverrideConcurrency)
			{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				Result["max_concurrent_count"] = Cue->ConcurrencyOverrides.GetMaxCount();
				Result["raw_max_concurrent_count"] = Cue->ConcurrencyOverrides.MaxCount;
#else
				Result["max_concurrent_count"] = Cue->ConcurrencyOverrides.MaxCount;
#endif
			}
			Result["concurrency_count"] = Cue->ConcurrencySet.Num();

			// Send counts
			Result["submix_send_count"] = Cue->SoundSubmixSends.Num();
			Result["bus_send_count"] = Cue->BusSends.Num();
			Result["pre_effect_bus_send_count"] = Cue->PreEffectBusSends.Num();

			const int32 NodeCount = GetSoundCueNodeCount(Cue);
			Session.Log(FString::Printf(TEXT("[OK] info() -> SoundCue, %d nodes, vol=%.2f, pitch=%.2f"),
				NodeCount, (double)Cue->VolumeMultiplier, (double)Cue->PitchMultiplier));
			return Result;
		});

		// ================================================================
		// runtime_instances(opts?)
		// ================================================================
		AssetObj.set_function("runtime_instances", [Cue, &Session](
			sol::table /*self*/,
			sol::optional<sol::table> OptsOpt,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			if (!IsValid(Cue))
			{
				Session.Log(TEXT("[FAIL] runtime_instances -> asset no longer valid"));
				return sol::lua_nil;
			}

			sol::table Opts = OptsOpt.value_or(Lua.create_table());
			int32 PIEInstance = 0;
			FString PIEInstanceError;
			if (!TryReadSoundCuePIEInstance(
				Opts,
				PIEInstance,
				PIEInstanceError))
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] runtime_instances -> %s"),
					*PIEInstanceError));
				return sol::lua_nil;
			}

			UWorld* World = UE::NeoStack::Playtest::ResolvePIEWorld(PIEInstance);
			if (!World)
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] runtime_instances -> PIE instance %d not found"),
					PIEInstance));
				return sol::lua_nil;
			}

			FSoundCueRuntimeSnapshot Snapshot;
			if (!CaptureSoundCueRuntimeSnapshot(Cue, World, Snapshot))
			{
				Session.Log(TEXT("[FAIL] runtime_instances -> PIE world has no audio device"));
				return sol::lua_nil;
			}

			sol::table Result = Lua.create_table();
			Result["pie_instance"] = PIEInstance;
			Result["world_name"] = TCHAR_TO_UTF8(*World->GetName());
			Result["audio_device_id"] =
				TCHAR_TO_UTF8(*LexToString(Snapshot.AudioDeviceId));
			Result["total_active_sound_count"] = Snapshot.TotalActiveSoundCount;
			Result["active_sound_count"] = Snapshot.ActiveSounds.Num();

			int32 TotalWaveCount = 0;
			sol::table ActiveSounds = Lua.create_table();
			for (int32 ActiveIndex = 0; ActiveIndex < Snapshot.ActiveSounds.Num(); ++ActiveIndex)
			{
				const FSoundCueRuntimeActiveSoundSnapshot& ActiveSnapshot =
					Snapshot.ActiveSounds[ActiveIndex];
				sol::table Active = Lua.create_table();
				Active["index"] = ActiveIndex + 1;
				Active["instance_id"] = TCHAR_TO_UTF8(*ActiveSnapshot.InstanceId);
				Active["audio_component_id"] =
					TCHAR_TO_UTF8(*ActiveSnapshot.AudioComponentId);
				Active["audio_component_name"] =
					TCHAR_TO_UTF8(*ActiveSnapshot.AudioComponentName);
				Active["owner_name"] = TCHAR_TO_UTF8(*ActiveSnapshot.OwnerName);
				Active["playback_time"] = ActiveSnapshot.PlaybackTime;
				Active["volume"] = ActiveSnapshot.Volume;
				Active["pitch"] = ActiveSnapshot.Pitch;
				Active["playing_audio"] = ActiveSnapshot.bPlayingAudio;
				Active["paused"] = ActiveSnapshot.bPaused;
				Active["virtualized"] = ActiveSnapshot.bVirtualized;
				Active["wave_instance_count"] = ActiveSnapshot.Waves.Num();
				TotalWaveCount += ActiveSnapshot.Waves.Num();

				sol::table Waves = Lua.create_table();
				for (int32 WaveIndex = 0; WaveIndex < ActiveSnapshot.Waves.Num(); ++WaveIndex)
				{
					const FSoundCueRuntimeWaveSnapshot& WaveSnapshot =
						ActiveSnapshot.Waves[WaveIndex];
					sol::table Wave = Lua.create_table();
					Wave["index"] = WaveIndex + 1;
					Wave["wave_path"] = TCHAR_TO_UTF8(*WaveSnapshot.WavePath);
					Wave["wave_name"] = TCHAR_TO_UTF8(*WaveSnapshot.WaveName);
					Wave["wave_instance_hash"] =
						TCHAR_TO_UTF8(*WaveSnapshot.WaveInstanceHash);
					Wave["sound_submix"] =
						TCHAR_TO_UTF8(*WaveSnapshot.SoundSubmixPath);
					Wave["volume"] = WaveSnapshot.Volume;
					Wave["audible_volume"] = WaveSnapshot.AudibleVolume;
					Wave["actual_volume"] = WaveSnapshot.ActualVolume;
					Wave["distance_attenuation"] =
						WaveSnapshot.DistanceAttenuation;
					Wave["occlusion_attenuation"] =
						WaveSnapshot.OcclusionAttenuation;
					Wave["dynamic_volume"] = WaveSnapshot.DynamicVolume;
					Wave["pitch"] = WaveSnapshot.Pitch;
					Wave["listener_distance"] = WaveSnapshot.ListenerDistance;
					Wave["playback_time"] = WaveSnapshot.PlaybackTime;
					Wave["playback_percent"] = WaveSnapshot.PlaybackPercent;
					Wave["submix_send_count"] = WaveSnapshot.SubmixSendCount;
					Wave["bus_send_count"] = WaveSnapshot.BusSendCount;
					Wave["started"] = WaveSnapshot.bStarted;
					Wave["finished"] = WaveSnapshot.bFinished;
					Wave["playing"] = WaveSnapshot.bPlaying;
					Wave["enable_bus_sends"] = WaveSnapshot.bEnableBusSends;
					Wave["enable_base_submix"] =
						WaveSnapshot.bEnableBaseSubmix;
					Wave["enable_submix_sends"] =
						WaveSnapshot.bEnableSubmixSends;
					Wave["looping_mode"] =
						LoopingModeToString(WaveSnapshot.LoopingMode);
					Waves[WaveIndex + 1] = Wave;
				}
				Active["waves"] = Waves;
				ActiveSounds[ActiveIndex + 1] = Active;
			}
			Result["wave_instance_count"] = TotalWaveCount;
			Result["active_sounds"] = ActiveSounds;

			Session.Log(FString::Printf(
				TEXT("[OK] runtime_instances -> %d active sounds, %d wave instances in PIE %d"),
				Snapshot.ActiveSounds.Num(),
				TotalWaveCount,
				PIEInstance));
			return Result;
		});

		// ================================================================
		// list(type?)
		// ================================================================
		AssetObj.set_function("list", [Cue, &Session](sol::table Self,
			sol::optional<std::string> TypeOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = Self["info"];
				if (InfoFn.valid()) return InfoFn(Self);
				return sol::lua_nil;
			}

			if (!IsValid(Cue))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> asset no longer valid"), *FType));
				return sol::lua_nil;
			}

			// ---- nodes ----
			if (FType.Equals(TEXT("nodes"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("node"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				int32 NodeCount = 0;
				if (!BuildSoundCueNodeList(Cue, Lua, Result, NodeCount))
				{
					Session.Log(TEXT("[FAIL] list(\"nodes\") -> not available in non-editor builds"));
					return sol::lua_nil;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"nodes\") -> %d"), NodeCount));
				return Result;
			}

			// ---- concurrency ----
			if (FType.Equals(TEXT("concurrency"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (const TObjectPtr<USoundConcurrency>& Conc : Cue->ConcurrencySet)
				{
					if (!Conc) continue;
					sol::table E = Lua.create_table();
					E["name"] = TCHAR_TO_UTF8(*Conc->GetName());
					E["path"] = TCHAR_TO_UTF8(*Conc->GetPathName());
	#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				E["max_count"] = Conc->Concurrency.GetMaxCount();
#else
				E["max_count"] = Conc->Concurrency.MaxCount;
#endif
					Result[Idx++] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"concurrency\") -> %d"), Idx - 1));
				return Result;
			}

			// ---- submix_sends ----
			if (FType.Equals(TEXT("submix_sends"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Cue->SoundSubmixSends.Num(); i++)
				{
					const FSoundSubmixSendInfo& Send = Cue->SoundSubmixSends[i];
					sol::table E = Lua.create_table();
					E["index"] = i + 1;
					E["submix"] = Send.SoundSubmix ? TCHAR_TO_UTF8(*Send.SoundSubmix->GetPathName()) : "None";
					E["send_level"] = Send.SendLevel;
					E["control_method"] = SendLevelControlToString(Send.SendLevelControlMethod);
					E["stage"] = SubmixSendStageToString(Send.SendStage);
					E["min_send_level"] = Send.MinSendLevel;
					E["max_send_level"] = Send.MaxSendLevel;
					E["min_send_distance"] = Send.MinSendDistance;
					E["max_send_distance"] = Send.MaxSendDistance;
					Result[i + 1] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"submix_sends\") -> %d"), Cue->SoundSubmixSends.Num()));
				return Result;
			}

			// ---- bus_sends / pre_effect_bus_sends ----
			if (FType.Equals(TEXT("bus_sends"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("pre_effect_bus_sends"), ESearchCase::IgnoreCase))
			{
				const bool bPreEffect = FType.Equals(TEXT("pre_effect_bus_sends"), ESearchCase::IgnoreCase);
				const TArray<FSoundSourceBusSendInfo>& Sends = bPreEffect ? Cue->PreEffectBusSends : Cue->BusSends;

				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Sends.Num(); i++)
				{
					const FSoundSourceBusSendInfo& Send = Sends[i];
					sol::table E = Lua.create_table();
					E["index"] = i + 1;
					if (Send.SoundSourceBus)
						E["source_bus"] = TCHAR_TO_UTF8(*Send.SoundSourceBus->GetPathName());
					if (Send.AudioBus)
						E["audio_bus"] = TCHAR_TO_UTF8(*Send.AudioBus->GetPathName());
					E["send_level"] = Send.SendLevel;
					E["control_method"] = BusSendControlToString(Send.SourceBusSendLevelControlMethod);
					E["min_send_level"] = Send.MinSendLevel;
					E["max_send_level"] = Send.MaxSendLevel;
					E["min_send_distance"] = Send.MinSendDistance;
					E["max_send_distance"] = Send.MaxSendDistance;
					Result[i + 1] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"%s\") -> %d"), *FType, Sends.Num()));
				return Result;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: nodes, concurrency, submix_sends, bus_sends, pre_effect_bus_sends"), *FType));
			return sol::lua_nil;
		});
	});
}

REGISTER_LUA_BINDING(SoundCue, SoundCueDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	BindSoundCue(Lua, Session);
});

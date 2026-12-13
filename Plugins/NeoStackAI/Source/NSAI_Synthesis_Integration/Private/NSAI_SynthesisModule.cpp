#ifndef WITH_NSAI_SYNTHESIS_INTEGRATION
#define WITH_NSAI_SYNTHESIS_INTEGRATION 0
#endif
#if WITH_NSAI_SYNTHESIS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Blueprint/AssetTypeAliasRegistry.h"

namespace
{
	const TCHAR* SynthesisExtensionId = TEXT("neostack.synthesis");

	TMap<FString, FString> BuildSynthesisAssetAliases()
	{
		return {
			{ TEXT("audioimpulseresponse"), TEXT("/Script/Synthesis.AudioImpulseResponse") },
			{ TEXT("audio_impulse_response"), TEXT("/Script/Synthesis.AudioImpulseResponse") },
			{ TEXT("modularsynthpresetbank"), TEXT("/Script/Synthesis.ModularSynthPresetBank") },
			{ TEXT("modular_synth_preset_bank"), TEXT("/Script/Synthesis.ModularSynthPresetBank") },
			{ TEXT("monowavetablesynthpreset"), TEXT("/Script/Synthesis.MonoWaveTableSynthPreset") },
			{ TEXT("mono_wave_table_synth_preset"), TEXT("/Script/Synthesis.MonoWaveTableSynthPreset") },
			{ TEXT("sourceeffectbitcrusherpreset"), TEXT("/Script/Synthesis.SourceEffectBitCrusherPreset") },
			{ TEXT("source_effect_bitcrusher_preset"), TEXT("/Script/Synthesis.SourceEffectBitCrusherPreset") },
			{ TEXT("sourceeffectchoruspreset"), TEXT("/Script/Synthesis.SourceEffectChorusPreset") },
			{ TEXT("source_effect_chorus_preset"), TEXT("/Script/Synthesis.SourceEffectChorusPreset") },
			{ TEXT("sourceeffectconvolutionreverbpreset"), TEXT("/Script/Synthesis.SourceEffectConvolutionReverbPreset") },
			{ TEXT("source_effect_convolution_reverb_preset"), TEXT("/Script/Synthesis.SourceEffectConvolutionReverbPreset") },
			{ TEXT("sourceeffectdynamicsprocessorpreset"), TEXT("/Script/Synthesis.SourceEffectDynamicsProcessorPreset") },
			{ TEXT("source_effect_dynamics_processor_preset"), TEXT("/Script/Synthesis.SourceEffectDynamicsProcessorPreset") },
			{ TEXT("sourceeffecteqpreset"), TEXT("/Script/Synthesis.SourceEffectEQPreset") },
			{ TEXT("source_effect_eq_preset"), TEXT("/Script/Synthesis.SourceEffectEQPreset") },
			{ TEXT("sourceeffectenvelopefollowerpreset"), TEXT("/Script/Synthesis.SourceEffectEnvelopeFollowerPreset") },
			{ TEXT("source_effect_envelope_follower_preset"), TEXT("/Script/Synthesis.SourceEffectEnvelopeFollowerPreset") },
			{ TEXT("sourceeffectfilterpreset"), TEXT("/Script/Synthesis.SourceEffectFilterPreset") },
			{ TEXT("source_effect_filter_preset"), TEXT("/Script/Synthesis.SourceEffectFilterPreset") },
			{ TEXT("sourceeffectfoldbackdistortionpreset"), TEXT("/Script/Synthesis.SourceEffectFoldbackDistortionPreset") },
			{ TEXT("source_effect_foldback_distortion_preset"), TEXT("/Script/Synthesis.SourceEffectFoldbackDistortionPreset") },
			{ TEXT("sourceeffectmotionfilterpreset"), TEXT("/Script/Synthesis.SourceEffectMotionFilterPreset") },
			{ TEXT("source_effect_motion_filter_preset"), TEXT("/Script/Synthesis.SourceEffectMotionFilterPreset") },
			{ TEXT("sourceeffectmidspreaderpreset"), TEXT("/Script/Synthesis.SourceEffectMidSideSpreaderPreset") },
			{ TEXT("sourceeffectmidsidespreaderpreset"), TEXT("/Script/Synthesis.SourceEffectMidSideSpreaderPreset") },
			{ TEXT("source_effect_mid_side_spreader_preset"), TEXT("/Script/Synthesis.SourceEffectMidSideSpreaderPreset") },
			{ TEXT("sourceeffectpannerpreset"), TEXT("/Script/Synthesis.SourceEffectPannerPreset") },
			{ TEXT("source_effect_panner_preset"), TEXT("/Script/Synthesis.SourceEffectPannerPreset") },
			{ TEXT("sourceeffectphaserpreset"), TEXT("/Script/Synthesis.SourceEffectPhaserPreset") },
			{ TEXT("source_effect_phaser_preset"), TEXT("/Script/Synthesis.SourceEffectPhaserPreset") },
			{ TEXT("sourceeffectringmodulationpreset"), TEXT("/Script/Synthesis.SourceEffectRingModulationPreset") },
			{ TEXT("source_effect_ring_modulation_preset"), TEXT("/Script/Synthesis.SourceEffectRingModulationPreset") },
			{ TEXT("sourceeffectsimpledelaypreset"), TEXT("/Script/Synthesis.SourceEffectSimpleDelayPreset") },
			{ TEXT("source_effect_simple_delay_preset"), TEXT("/Script/Synthesis.SourceEffectSimpleDelayPreset") },
			{ TEXT("sourceeffectstereodelaypreset"), TEXT("/Script/Synthesis.SourceEffectStereoDelayPreset") },
			{ TEXT("source_effect_stereo_delay_preset"), TEXT("/Script/Synthesis.SourceEffectStereoDelayPreset") },
			{ TEXT("sourceeffectwaveshaperpreset"), TEXT("/Script/Synthesis.SourceEffectWaveShaperPreset") },
			{ TEXT("source_effect_wave_shaper_preset"), TEXT("/Script/Synthesis.SourceEffectWaveShaperPreset") },
			{ TEXT("submixeffectdelaypreset"), TEXT("/Script/Synthesis.SubmixEffectDelayPreset") },
			{ TEXT("submix_effect_delay_preset"), TEXT("/Script/Synthesis.SubmixEffectDelayPreset") },
			{ TEXT("submixeffectconvolutionreverbpreset"), TEXT("/Script/Synthesis.SubmixEffectConvolutionReverbPreset") },
			{ TEXT("submix_effect_convolution_reverb_preset"), TEXT("/Script/Synthesis.SubmixEffectConvolutionReverbPreset") },
			{ TEXT("submixeffectflexiverbpreset"), TEXT("/Script/Synthesis.SubmixEffectFlexiverbPreset") },
			{ TEXT("submix_effect_flexiverb_preset"), TEXT("/Script/Synthesis.SubmixEffectFlexiverbPreset") },
			{ TEXT("submixeffectfilterpreset"), TEXT("/Script/Synthesis.SubmixEffectFilterPreset") },
			{ TEXT("submix_effect_filter_preset"), TEXT("/Script/Synthesis.SubmixEffectFilterPreset") },
			{ TEXT("submixeffectmultibandcompressorpreset"), TEXT("/Script/Synthesis.SubmixEffectMultibandCompressorPreset") },
			{ TEXT("submix_effect_multiband_compressor_preset"), TEXT("/Script/Synthesis.SubmixEffectMultibandCompressorPreset") },
			{ TEXT("submixeffectstereodelaypreset"), TEXT("/Script/Synthesis.SubmixEffectStereoDelayPreset") },
			{ TEXT("submix_effect_stereo_delay_preset"), TEXT("/Script/Synthesis.SubmixEffectStereoDelayPreset") },
			{ TEXT("submixeffectstereotoquadpreset"), TEXT("/Script/Synthesis.SubmixEffectStereoToQuadPreset") },
			{ TEXT("submix_effect_stereo_to_quad_preset"), TEXT("/Script/Synthesis.SubmixEffectStereoToQuadPreset") },
			{ TEXT("submixeffecttapdelaypreset"), TEXT("/Script/Synthesis.SubmixEffectTapDelayPreset") },
			{ TEXT("submix_effect_tap_delay_preset"), TEXT("/Script/Synthesis.SubmixEffectTapDelayPreset") }
		};
	}

	TArray<FString> BuildSynthesisAssetAliasNames()
	{
		return {
			TEXT("audioimpulseresponse"),
			TEXT("audio_impulse_response"),
			TEXT("modularsynthpresetbank"),
			TEXT("modular_synth_preset_bank"),
			TEXT("monowavetablesynthpreset"),
			TEXT("mono_wave_table_synth_preset"),
			TEXT("sourceeffectbitcrusherpreset"),
			TEXT("source_effect_bitcrusher_preset"),
			TEXT("sourceeffectchoruspreset"),
			TEXT("source_effect_chorus_preset"),
			TEXT("sourceeffectconvolutionreverbpreset"),
			TEXT("source_effect_convolution_reverb_preset"),
			TEXT("sourceeffectdynamicsprocessorpreset"),
			TEXT("source_effect_dynamics_processor_preset"),
			TEXT("sourceeffecteqpreset"),
			TEXT("source_effect_eq_preset"),
			TEXT("sourceeffectenvelopefollowerpreset"),
			TEXT("source_effect_envelope_follower_preset"),
			TEXT("sourceeffectfilterpreset"),
			TEXT("source_effect_filter_preset"),
			TEXT("sourceeffectfoldbackdistortionpreset"),
			TEXT("source_effect_foldback_distortion_preset"),
			TEXT("sourceeffectmotionfilterpreset"),
			TEXT("source_effect_motion_filter_preset"),
			TEXT("sourceeffectmidspreaderpreset"),
			TEXT("sourceeffectmidsidespreaderpreset"),
			TEXT("source_effect_mid_side_spreader_preset"),
			TEXT("sourceeffectpannerpreset"),
			TEXT("source_effect_panner_preset"),
			TEXT("sourceeffectphaserpreset"),
			TEXT("source_effect_phaser_preset"),
			TEXT("sourceeffectringmodulationpreset"),
			TEXT("source_effect_ring_modulation_preset"),
			TEXT("sourceeffectsimpledelaypreset"),
			TEXT("source_effect_simple_delay_preset"),
			TEXT("sourceeffectstereodelaypreset"),
			TEXT("source_effect_stereo_delay_preset"),
			TEXT("sourceeffectwaveshaperpreset"),
			TEXT("source_effect_wave_shaper_preset"),
			TEXT("submixeffectdelaypreset"),
			TEXT("submix_effect_delay_preset"),
			TEXT("submixeffectconvolutionreverbpreset"),
			TEXT("submix_effect_convolution_reverb_preset"),
			TEXT("submixeffectflexiverbpreset"),
			TEXT("submix_effect_flexiverb_preset"),
			TEXT("submixeffectfilterpreset"),
			TEXT("submix_effect_filter_preset"),
			TEXT("submixeffectmultibandcompressorpreset"),
			TEXT("submix_effect_multiband_compressor_preset"),
			TEXT("submixeffectstereodelaypreset"),
			TEXT("submix_effect_stereo_delay_preset"),
			TEXT("submixeffectstereotoquadpreset"),
			TEXT("submix_effect_stereo_to_quad_preset"),
			TEXT("submixeffecttapdelaypreset"),
			TEXT("submix_effect_tap_delay_preset")
		};
	}

	FNeoStackExtensionDescriptor BuildSynthesisDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = SynthesisExtensionId;
		Descriptor.DisplayName = TEXT("Synthesis and DSP Effects");
		Descriptor.ModuleName = TEXT("NSAI_Synthesis_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Synthesis source and submix effect preset assets.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("synthesis"), TEXT("dsp") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_SynthesisModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildSynthesisAssetAliases());
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildSynthesisDescriptor());
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(SynthesisExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildSynthesisAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_SynthesisModule, NSAI_Synthesis_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAISynthesisIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAISynthesisIntegrationUnavailableModule, NSAI_Synthesis_Integration)
#endif

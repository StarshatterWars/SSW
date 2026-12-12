/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (c) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         HUDSounds.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	HUDSounds singleton class utility implementation
*/

#include "HUDSounds.h"

#include "AudioConfig.h"
#include "AudioRouting.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
    const TCHAR* CueNames[] = {
        TEXT("mfd_mode"), TEXT("nav_mode"), TEXT("wep_mode"), TEXT("wep_disp"),
        TEXT("hud_mode"), TEXT("hud_widget"), TEXT("shield_level"), TEXT("AlarmLoop"),
        TEXT("tac_accept"), TEXT("tac_reject")
    };
    static_assert(UE_ARRAY_COUNT(CueNames) == HUDSounds::SND_TAC_REJECT + 1);
    TStrongObjectPtr<USoundBase> Cues[UE_ARRAY_COUNT(CueNames)];
    TWeakObjectPtr<UObject> PlaybackContext;
    TWeakObjectPtr<UAudioComponent> RedAlert;
}

void HUDSounds::Initialize(UObject* Context)
{
    if (PlaybackContext.Get() == Context && Context) return;
    Close();
    if (!Context) return;
    PlaybackContext = Context;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(CueNames); ++Index)
        Cues[Index].Reset(SSWAudioRouting::LoadAsset(CueNames[Index]));
}

void HUDSounds::Close()
{
    StopSound(SND_RED_ALERT);
    for (auto& Cue : Cues) Cue.Reset();
    PlaybackContext.Reset();
}

void HUDSounds::PlaySound(int Index)
{
    if (Index < 0 || Index >= UE_ARRAY_COUNT(Cues)) Index = SND_MFD_MODE;
    auto* Context = PlaybackContext.Get();
    auto* Cue = Cues[Index].Get();
    if (!Context || !Cue || (Index == SND_RED_ALERT && RedAlert.IsValid())) return;

    const float Volume = SSWAudioRouting::VolumeMultiplier(AudioConfig::GuiVolume());
    if (auto* Audio = UGameplayStatics::CreateSound2D(Context, Cue, Volume, 1.f, 0.f, nullptr, false, true))
    {
        Audio->bIsUISound = true;
        SSWAudioRouting::Route(Audio, EStarshatterAudioChannel::Effects);
        if (Index == SND_RED_ALERT) RedAlert = Audio;
        Audio->Play();
    }
}

void HUDSounds::StopSound(int Index)
{
    if (Index != SND_RED_ALERT) return;
    if (auto* Audio = RedAlert.Get()) Audio->Stop();
    RedAlert.Reset();
}

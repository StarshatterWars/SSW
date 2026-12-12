/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright 2025-2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo, Destroyer Studios LLC
    Copyright © 1997-2004. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         MusicTrack.cpp
    AUTHOR:       Carlos Bott


    OVERVIEW
    ========
    MusicTrack class implementation
*/

#include "MusicTrack.h"
#include "AudioRouting.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWave.h"

#include "AudioConfig.h"
#include "Game.h"
#include "MusicManager.h"
#include "Sound.h"
#include "Starshatter.h"
#include "GameStructs.h"

#include "Logging/LogMacros.h"

#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "SSWRuntimeSubsystem.h"


DEFINE_LOG_CATEGORY_STATIC(LogStarshatterAudio, Log, All);

// +-------------------------------------------------------------------+

static const double FADE_TIME = 1.5;
static const double SILENCE = -5000;

// +-------------------------------------------------------------------+

MusicTrack::MusicTrack(const Text& txt, MusicMode m, int n)
    : name(txt)
    , state(NONE)
    , mode(m)
    , index(n)
    , fade(0)
    , fade_time(FADE_TIME)
{
    long max_vol = 0;

    if (mode >= MusicMode::FLIGHT)
        max_vol = AudioConfig::GameMusic();
    else
        max_vol = AudioConfig::MenuMusic();

    if (max_vol <= AudioConfig::Silence())
        return;

    name.setSensitive(false);
    Asset.Reset(SSWAudioRouting::LoadAsset(UTF8_TO_TCHAR(name.data())));
    SetVolume(static_cast<long>(SILENCE));
}

MusicTrack::~MusicTrack()
{
    if (auto* Component = Playback.Get()) Component->Stop();
}

void MusicTrack::StartPlayback()
{
    if (bStarted || !Asset.IsValid()) return;
    Playback = SSWAudioRouting::Play2D(USound::GetWorldFromContext(), Asset.Get(),
        EStarshatterAudioChannel::Music, SSWAudioRouting::VolumeMultiplier(CurrentVolume));
    if (Playback.IsValid())
    {
        bStarted = true;
        PlaybackStartedAt = FPlatformTime::Seconds();
    }
}

int MusicTrack::CompletedLoops() const
{
    const double Duration = GetTotalTime();
    if (!Asset.IsValid() || !Asset->IsLooping() || !bStarted || Duration <= 0.0) return 0;
    return FMath::FloorToInt32((FPlatformTime::Seconds() - PlaybackStartedAt) / Duration);
}

// +--------------------------------------------------------------------+

void MusicTrack::ExecFrame()
{
    bool music_pause = false;

    // --- NEW: Get GameMode from RuntimeSubsystem ---
    UWorld* World = GEngine ? GEngine->GetCurrentPlayWorld() : nullptr;
    if (World)
    {
        UGameInstance* GI = World->GetGameInstance();
        if (GI)
        {
            if (USSWRuntimeSubsystem* RuntimeSS =
                GI->GetSubsystem<USSWRuntimeSubsystem>())
            {
                music_pause =
                    (RuntimeSS->GetGameMode() == EGameMode::PLAY) &&
                    Game::Paused();
            }
        }
    }

    if (Asset.IsValid() && !music_pause)
    {
        double fvol = 1.0;
        long volume = 0;

        switch (state)
        {
        case PLAY:
            StartPlayback();
            SetVolume(volume);
            break;

        case FADE_IN:
            StartPlayback();

            if (fade > 0)
            {
                fvol = fade / fade_time;
                volume = (long)(fvol * SILENCE);
                SetVolume(volume);
            }

            if (fade < 0.01)
                state = PLAY;
            break;

        case FADE_OUT:
            StartPlayback();

            if (fade > 0)
            {
                fvol = 1.0 - fade / fade_time;
                volume = (long)(fvol * SILENCE);
                SetVolume(volume);
            }

            if (fade < 0.01)
                state = STOP;
            break;

        case STOP:
            if (auto* Component = Playback.Get()) Component->Stop();
            Playback.Reset();
            break;

        default:
            break;
        }

        if (fade > 0)
            fade -= Game::GUITime();

        if (fade < 0)
            fade = 0;
    }
}

// +--------------------------------------------------------------------+

void
MusicTrack::Play()
{
    state = PLAY;
    fade = 0;
}

void
MusicTrack::Stop()
{
    state = STOP;
    fade = 0;
}

void
MusicTrack::FadeIn()
{
    if (state != FADE_IN && state != PLAY) {
        state = FADE_IN;
        fade = fade_time;
    }
}

void
MusicTrack::FadeOut()
{
    if (state != FADE_OUT && state != STOP) {
        state = FADE_OUT;
        fade = fade_time;
    }
}

// +--------------------------------------------------------------------+

int MusicTrack::IsReady() const
{
    return Asset.IsValid() && !bStarted;
}

int MusicTrack::IsPlaying() const
{
    const auto* Component = Playback.Get();
    return Component && Component->IsPlaying();
}

int MusicTrack::IsDone() const
{
    return !Asset.IsValid() || (bStarted && !IsPlaying()) || CompletedLoops() >= 5;
}

int MusicTrack::IsLooped() const
{
    return IsDone() || CompletedLoops() >= 4;
}

long MusicTrack::GetVolume() const
{
    return CurrentVolume;
}

void MusicTrack::SetVolume(long Volume)
{
    const long MaxVolume = mode >= MusicMode::FLIGHT ? AudioConfig::GameMusic() : AudioConfig::MenuMusic();
    CurrentVolume = FMath::Min(Volume, MaxVolume);
    if (auto* Component = Playback.Get())
        Component->SetVolumeMultiplier(SSWAudioRouting::VolumeMultiplier(CurrentVolume));
}

double MusicTrack::GetTotalTime() const
{
    if (const auto* Wave = Cast<USoundWave>(Asset.Get())) return Wave->Duration;
    const double Duration = Asset.IsValid() ? Asset->GetDuration() : 0.0;
    return Duration > 0.0 && Duration < INDEFINITELY_LOOPING_DURATION ? Duration : 0.0;
}

double MusicTrack::GetTimeRemaining() const
{
    return FMath::Max(0.0, GetTotalTime() - GetTimeElapsed());
}

double MusicTrack::GetTimeElapsed() const
{
    if (!IsPlaying()) return 0.0;
    const double Elapsed = FPlatformTime::Seconds() - PlaybackStartedAt;
    const double Duration = GetTotalTime();
    return Duration > 0.0 && Asset->IsLooping() ? FMath::Fmod(Elapsed, Duration) : Elapsed;
}

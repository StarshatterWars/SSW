/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright 2025-2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo, Destroyer Studios LLC
    Copyright © 1997-2004. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         MusicTrack.h
    AUTHOR:       Carlos Bott


    OVERVIEW
    ========
    MusicTrack class
*/

#pragma once

#include "Types.h"
#include "List.h"
#include "Text.h"
#include "GameStructs.h"
#include "UObject/StrongObjectPtr.h"

// +-------------------------------------------------------------------+

class USoundBase;
class UAudioComponent;

// +-------------------------------------------------------------------+

class MusicTrack
{
public:
    enum STATE { NONE, FADE_IN, PLAY, FADE_OUT, STOP };

    MusicTrack(const Text& name, MusicMode mode = MusicMode::NONE, int index = 0);
    virtual ~MusicTrack();

    // Operations:
    virtual void      ExecFrame();

    virtual void      Play();
    virtual void      Stop();
    virtual void      FadeIn();
    virtual void      FadeOut();

    // accessors / mutators
    const Text& Name()      const { return name; }
    int               GetState()  const { return state; }
    MusicMode         GetMode()   const { return mode; }
    int               GetIndex()  const { return index; }

    int               IsReady()   const;
    int               IsPlaying() const;
    int               IsDone()    const;
    int               IsLooped()  const;

    virtual long      GetVolume() const;
    virtual void      SetVolume(long v);

    virtual double    GetTotalTime()     const;
    virtual double    GetTimeRemaining() const;
    virtual double    GetTimeElapsed()   const;

    virtual double    GetFadeTime()      const { return fade_time; }
    virtual void      SetFadeTime(double t) { fade_time = t; }

protected:
    Text              name;
    TStrongObjectPtr<USoundBase> Asset;
    TWeakObjectPtr<UAudioComponent> Playback;
    double PlaybackStartedAt = 0.0;
    long CurrentVolume = 0;
    bool bStarted = false;
    void StartPlayback();
    int CompletedLoops() const;
    int               state;
    MusicMode         mode;
    int               index;
    double            fade;
    double            fade_time;
};

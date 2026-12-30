#pragma once

#include "Engine/Scene.h"

namespace SSWColorGrade
{
    inline constexpr float OrionCameraExposureBias = -1.25f;

    inline void Apply(FPostProcessSettings& Settings)
    {
        // Cool shadows and softly warm practicals, with neutral midtones for faces and hull colors.
        Settings.bOverride_ColorSaturation = true;
        Settings.ColorSaturation = FVector4(0.95, 0.96, 0.98, 1.0);
        Settings.bOverride_ColorGainShadows = true;
        Settings.ColorGainShadows = FVector4(0.93, 0.98, 1.05, 1.0);
        Settings.bOverride_ColorGainHighlights = true;
        Settings.ColorGainHighlights = FVector4(1.02, 1.0, 0.97, 1.0);
    }

    inline void ApplyOrionInterior(FPostProcessSettings& Settings)
    {
        Apply(Settings);
        // Keep the duty lighting subdued without lifting the space camera's blacks.
        Settings.bOverride_ColorContrast = true;
        Settings.ColorContrast = FVector4(1.,1.,1.,.90);
        Settings.bOverride_ColorGammaShadows = true;
        Settings.ColorGammaShadows = FVector4(1.,1.,1.,1.10);
        // Roll off fixture, display and polished metal peaks while preserving cabin midtones.
        Settings.ColorGainHighlights *= FVector4(.76, .78, .80, 1.0);
        Settings.bOverride_FilmShoulder = true;
        Settings.FilmShoulder = .19f;
        Settings.bOverride_BloomIntensity = true;
        Settings.BloomIntensity = .035f;
    }
}

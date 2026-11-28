#pragma once

namespace SSWTravelEffects
{
    // Convert full-size art dimensions at the presentation boundary.
    inline constexpr float ArtScale = 1.f / 100.f;
    // Camera-relative envelope dimensions preserve coverage at the external camera near plane.
    inline constexpr float CameraTunnelRadius = 1200.f;
    inline constexpr float CameraTunnelLength = 16000.f;
    inline constexpr float CameraTunnelBackOffset = 2000.f;
    inline constexpr float GateRingLength = 2400.f * ArtScale;
    inline constexpr float GateRingScale = 5.f * ArtScale;
    inline constexpr float GateFallbackRadius = 1000.f * ArtScale;
    inline constexpr float GateEmissiveMultiplier = 0.25f;
}

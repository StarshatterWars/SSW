// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Standalone PCG graph generation (UE 5.8+). Declarations live in the public
// header NSAIPCGStandaloneGeneration.h (shared with NSAI_Vegetation_Integration);
// this header forwards to it and mirrors the gate for source-level checks.

#pragma once

#include "NSAIPCGStandaloneGeneration.h"

// Gate mirror: execution sources are exported only when
// ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8).
#if NSAI_PCG_STANDALONE_GENERATION && !(ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8))
#error "NSAI_PCG_STANDALONE_GENERATION requires UE 5.8+ (PCG execution sources)"
#endif

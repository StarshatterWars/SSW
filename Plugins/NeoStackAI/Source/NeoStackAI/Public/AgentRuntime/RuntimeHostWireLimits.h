// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

namespace NeoStackRuntimeWire
{
// Keep aligned with the runtime-host-v1 contract. JSON bytes only;
// the JSONL newline is framing overhead, not part of the contract budget.
constexpr int32 MaxFrameBytes = 20 * 1024 * 1024;
constexpr int32 LegacyMaxFrameBytes = 4 * 1024 * 1024;
constexpr int64 MaxQueuedWriteBytes = 2ll * (MaxFrameBytes + 1);
}

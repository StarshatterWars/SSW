// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

namespace NeoStackCodexProjectMcpConfig
{
// A bounded, deliberately conservative TOML editor. Ordinary tables, quoted
// keys, strings, numbers, booleans, arrays and inline tables are preserved raw.
// Unsupported syntax (including array tables/dates and dotted/inline aliases of
// the server being managed) is refused; no lossy TOML-to-JSON conversion occurs.
struct FEntry { bool bPresent = false; int32 Begin = 0, End = 0; };
bool Inspect(const TArray<uint8>& Bytes, FEntry& Out, TFunctionRef<bool()> Cancelled);
bool Merge(const TArray<uint8>& Bytes, const TArray<uint8>* Entry,
	TArray<uint8>& Out, TFunctionRef<bool()> Cancelled);
TArray<uint8> EntryBytes(const FString& Executable, const FString& Project);
}

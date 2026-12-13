// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
namespace NeoStackSettingsPersistence
{
/** Replaces Path with an already verified sibling file without deleting Path first.
 * Does not create files, change permissions, or clean up the caller-owned sibling. */
bool ReplacePreparedSibling(const FString& Path, const FString& PreparedPath);
/** Writes and verifies a sibling temporary file, then atomically replaces the target. */
bool WriteChecked(const FString& Path, const FString& Contents, FString& Error);
}

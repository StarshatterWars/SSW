// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Playtest/Recording/PlaytestRecordingTypes.h"

class FJsonObject;

namespace PlaytestRecordingManifest
{
	TSharedRef<FJsonObject> ToJson(const FPlaytestRecordingSummary& Summary);
	bool Save(const FPlaytestRecordingSummary& Summary, FString& OutError);
}

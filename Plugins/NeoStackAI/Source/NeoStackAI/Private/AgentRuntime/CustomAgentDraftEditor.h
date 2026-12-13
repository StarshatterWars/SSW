// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "AgentRuntime/CustomAgentDraftPersistence.h"

class SWidget;
class UACPSettings;
class FRuntimeHostSessionBridge;
namespace NeoStackCustomAgents
{
TSharedRef<SWidget> BuildCustomAgentDraftEditor(TWeakObjectPtr<UACPSettings> Settings);

#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildCustomAgentDraftEditorForTest(const FDraftFiles& Files, FACPCustomAgentDraft& Live, FRuntimeHostSessionBridge* Runtime = nullptr);
bool CanApplyCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget);
void ReloadCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget);
void SetCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget, const FACPCustomAgentDraft& Draft);
FACPCustomAgentDraft GetCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget);
bool SaveCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget);
FString GetCustomAgentDraftStatusForTest(const TSharedRef<SWidget>& Widget);
bool CustomAgentDraftHasTimerForTest(const TSharedRef<SWidget>& Widget);
bool CustomAgentDraftDetailsAreDetachedForTest(const TSharedRef<SWidget>& Widget);
#endif
}

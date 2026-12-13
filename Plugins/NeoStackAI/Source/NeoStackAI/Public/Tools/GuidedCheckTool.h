// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class FNeoStackToolRegistry;
class FNeoStackToolBase;
class UWorld;
namespace NeoStackGuidedCheck { struct FLevel; }
namespace UE::NeoStack
{
inline constexpr const TCHAR* GuidedCheckToolName = TEXT("neostack_guided_check");
void RegisterGuidedCheckTool(FNeoStackToolRegistry& Registry);
bool IsOwnedGuidedCheckTool(const FNeoStackToolBase* Tool);
/** Fixed read-only sample seam, also exercised with owned test worlds; never selects or loads a world. */
bool InspectCurrentGuidedEditorLevel(NeoStackGuidedCheck::FLevel& Result, FString& Error);
bool InspectGuidedEditorLevel(UWorld* EditorWorld, NeoStackGuidedCheck::FLevel& Result, FString& Error);
}

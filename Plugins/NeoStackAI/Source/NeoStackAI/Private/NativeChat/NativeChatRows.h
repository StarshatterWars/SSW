// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatDocument.h"
#include "Widgets/Input/SButton.h"
namespace NeoStackNativeChat
{
class FNativeTextSelectionGroup;
DECLARE_DELEGATE_ThreeParams(FOnNativeToolImage, const FGuid&, int32, int32);
TSharedRef<SWidget> MakeNativeImageMenu(const FTranscriptBlockPtr& Row, FOnNativeToolImage OpenImage, bool bAllowExternalActions = true, FName Tag = "NativeChat.MessageImages");
TSharedRef<SWidget> MakeActivityRow(const FTranscriptBlockPtr& Row, FOnClicked Toggle, int32 CodeSize = 9, FOnNativeToolImage OpenImage = FOnNativeToolImage(), bool bAllowExternalActions = true, TSharedPtr<SWidget> ToolActions = nullptr, FOnClicked OpenDetails = {});
TSharedRef<SWidget> MakeAnswerFooter(const FTranscriptBlockPtr& Row, FOnClicked Copy);
TSharedRef<SWidget> MakeMarkdownTable(const FTranscriptBlockPtr& Row, FSimpleDelegate OnSelectionInteraction = FSimpleDelegate(), int32 ReadingSize = 10, int32 CodeSize = 9, bool bAllowContextMenu = true, FSimpleDelegate OnDisplayedGeometryChanged = FSimpleDelegate(), TSharedPtr<FNativeTextSelectionGroup> SelectionGroup = nullptr);
#if WITH_DEV_AUTOMATION_TESTS
void RefreshMarkdownTableForTest(const TSharedRef<SWidget>& Widget);
#endif
}

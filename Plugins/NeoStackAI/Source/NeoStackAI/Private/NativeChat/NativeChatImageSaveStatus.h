// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ACPSessionManager.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Widgets/SCompoundWidget.h"
class STextBlock;
class SButton;

namespace NeoStackNativeChat
{
// Metadata-only view of one immutable accepted-image identity. The manager must
// outlive the widget; native image shutdown stops these before module teardown.
class SNativeImageSaveStatus : public SCompoundWidget
{
public:
 SLATE_BEGIN_ARGS(SNativeImageSaveStatus) : _Manager(nullptr) {}
  SLATE_ARGUMENT(FACPSessionManager*, Manager)
  SLATE_ARGUMENT(FACPToolImageReadToken, Identity)
 SLATE_END_ARGS()
 void Construct(const FArguments& Args);
 ~SNativeImageSaveStatus() override;
 void Stop();
private:
 void Refresh();
 FReply Retry();
 void SaveChanged(const FString& SessionId, const FGuid& MessageId, const FGuid& AttachmentId);
 void MessageChanged(const FString& SessionId, int32 MessageIndex, uint64);
 void SessionClosed(const FString& SessionId);
 FACPSessionManager* Manager = nullptr;
 FACPToolImageReadToken Identity;
 bool bStopped = false, bCanRetry = false;
 TSharedPtr<STextBlock> Label;
 TSharedPtr<SButton> RetryButton;
 FDelegateHandle SaveHandle, MessageHandle, CloseHandle;
 FNativeSettingsWake Wake{*this};
};
}

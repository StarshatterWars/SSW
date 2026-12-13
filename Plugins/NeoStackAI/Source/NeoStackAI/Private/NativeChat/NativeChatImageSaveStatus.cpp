// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatImageSaveStatus.h"
#include "NativeChat/NativeChatStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat
{
namespace
{
FText SaveText(EACPUserImageSaveState State)
{
 switch (State)
 {
 case EACPUserImageSaveState::Preparing: return NSLOCTEXT("NeoStackNativeChat", "ImagePreparing", "Preparing this image…");
 case EACPUserImageSaveState::NotRequested: return NSLOCTEXT("NeoStackNativeChat", "ImageNotSaved", "This image is available now but has not been saved with the chat.");
 case EACPUserImageSaveState::Saving: return NSLOCTEXT("NeoStackNativeChat", "ImageSaving", "Saving the original image with this chat…");
 case EACPUserImageSaveState::Saved: return NSLOCTEXT("NeoStackNativeChat", "ImageSaved", "Saved with this chat.");
 case EACPUserImageSaveState::Busy: return NSLOCTEXT("NeoStackNativeChat", "ImageSaveBusy", "Image saving is busy. The original is still available here; retry when ready.");
 case EACPUserImageSaveState::Failed: return NSLOCTEXT("NeoStackNativeChat", "ImageSaveFailed", "This image could not be saved. The original is still available here; you can retry saving it.");
 case EACPUserImageSaveState::MissingOriginal: return NSLOCTEXT("NeoStackNativeChat", "ImageOriginalGone", "The original image is no longer available, and no saved copy is recorded. To use an image again, attach it in a new message.");
 case EACPUserImageSaveState::Unavailable: return NSLOCTEXT("NeoStackNativeChat", "ImageSaveUnavailable", "Saving this image is unavailable in this session.");
 default: return NSLOCTEXT("NeoStackNativeChat", "ImageSaveStale", "This image changed or is no longer in the active chat. Open its Images menu again.");
 }
}
}
void SNativeImageSaveStatus::Construct(const FArguments& Args)
{
 Manager = Args._Manager; Identity = Args._Identity;
 const auto& Style = FNativeChatStyle::Get();
 ChildSlot[SNew(SVerticalBox)
  + SVerticalBox::Slot().AutoHeight()[SAssignNew(Label, STextBlock).Tag("NativeChat.ImageSaveStatus").Font(Style.LabelFont).AutoWrapText(true)]
  + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 4, 0, 0)
   [SAssignNew(RetryButton, SButton).Tag("NativeChat.ImageSaveRetry").ButtonStyle(&Style.QuietButton)
    .Text(NSLOCTEXT("NeoStackNativeChat", "ImageRetrySaving", "Retry saving"))
    .OnClicked(FOnClicked::CreateSP(this, &SNativeImageSaveStatus::Retry))]];
 if (Manager)
 {
  SaveHandle = Manager->OnUserImageSaveChanged.AddSP(this, &SNativeImageSaveStatus::SaveChanged);
  MessageHandle = Manager->OnSessionMessageChanged.AddSP(this, &SNativeImageSaveStatus::MessageChanged);
  CloseHandle = Manager->OnSessionClosed.AddSP(this, &SNativeImageSaveStatus::SessionClosed);
 }
 Refresh();
}
SNativeImageSaveStatus::~SNativeImageSaveStatus() { Stop(); }
void SNativeImageSaveStatus::Stop()
{
 if (bStopped) return;
 bStopped = true; bCanRetry = false;
 if (Manager)
 {
  Manager->OnUserImageSaveChanged.Remove(SaveHandle);
  Manager->OnSessionMessageChanged.Remove(MessageHandle);
  Manager->OnSessionClosed.Remove(CloseHandle);
 }
 Manager = nullptr;
 if (RetryButton) RetryButton->SetEnabled(false);
 Wake.Stop();
}
void SNativeImageSaveStatus::Refresh()
{
 if (bStopped) return;
 const FACPUserImageSaveSnapshot State = Manager ? Manager->ReadUserImageSaveState(Identity) : FACPUserImageSaveSnapshot();
 bCanRetry = State.bCanRetry;
 Label->SetText(SaveText(State.State));
 RetryButton->SetVisibility(bCanRetry || State.State == EACPUserImageSaveState::Saving ? EVisibility::Visible : EVisibility::Collapsed);
 RetryButton->SetEnabled(bCanRetry);
 Wake.Request();
}
FReply SNativeImageSaveStatus::Retry()
{
 if (bStopped || !Manager || !bCanRetry) return FReply::Handled();
 const auto KeepAlive = SharedThis(this);
 // UI enablement is advisory. The action validates the original identity again.
 Manager->RetryUserImageSave(Identity);
 if (!bStopped) Refresh();
 return FReply::Handled();
}
void SNativeImageSaveStatus::SaveChanged(const FString& SessionId, const FGuid& MessageId, const FGuid& AttachmentId)
{
 if (SessionId.IsEmpty() || (SessionId.Equals(Identity.SessionId, ESearchCase::CaseSensitive)
  && MessageId == Identity.MessageId && AttachmentId == Identity.Header.GetSaveIdentity())) Refresh();
}
void SNativeImageSaveStatus::MessageChanged(const FString& SessionId, int32 MessageIndex, uint64)
{
 if (SessionId.Equals(Identity.SessionId, ESearchCase::CaseSensitive) && (MessageIndex == INDEX_NONE || MessageIndex == Identity.MessageIndex)) Refresh();
}
void SNativeImageSaveStatus::SessionClosed(const FString& SessionId)
{
 if (!SessionId.Equals(Identity.SessionId, ESearchCase::CaseSensitive)) return;
 Label->SetText(SaveText(EACPUserImageSaveState::Stale)); Stop();
}
}

// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/PromptImageCapture.h"
#include <atomic>

namespace NeoStackPromptImages
{
namespace
{
// Shared accounting survives the last captured string. Display snapshots retain
// only image counts/IDs; canonical messages share these immutable bytes.
TSharedRef<std::atomic<int64>, ESPMode::ThreadSafe> Budget()
{
 static const auto Used = MakeShared<std::atomic<int64>, ESPMode::ThreadSafe>(0);
 return Used;
}
bool Reserve(const TSharedRef<std::atomic<int64>, ESPMode::ThreadSafe>& Used, int64 Characters)
{
 int64 Current = Used->load();
 while (Characters <= MaxRetainedCharacters - Current)
  if (Used->compare_exchange_weak(Current, Current + Characters)) return true;
 return false;
}
}
TSharedPtr<const FString, ESPMode::ThreadSafe> RetainEncoded(FString&& Encoded)
{
 const int64 Characters = Encoded.Len(); const auto Used = Budget();
 if (Characters <= 0 || Characters > MaxEncodedCharacters || !Reserve(Used, Characters)) return {};
 return MakeShareable(new FString(MoveTemp(Encoded)),
  [Used, Characters](const FString* Bytes) { delete Bytes; Used->fetch_sub(Characters); });
}
TArray<FACPToolResultImage> DescribeImages(const FACPUserPromptPresentation& Presentation)
{
 TArray<FACPToolResultImage> Images;
 // Presentation's validated schema permits at most 32 attachments.
 for (int32 Index = 0; Index < FMath::Min(32, Presentation.Attachments.Num()); ++Index)
 {
  const auto& Attachment = Presentation.Attachments[Index];
  if (Attachment.Kind != TEXT("ImageAsset") || !Attachment.Id.IsValid()) continue;
  FACPToolResultImage Image; Image.AttachmentId = Attachment.Id;
  Image.MimeType = Attachment.MimeType.IsSet() ? Attachment.MimeType->Left(128) : FString();
  Image.Width = Attachment.Width.Get(0); Image.Height = Attachment.Height.Get(0);
  Images.Add(MoveTemp(Image));
 }
 return Images;
}
bool MatchesAttachment(const FACPChatMessage& Message, const FACPToolResultImage& Image)
{
 if (!Image.AttachmentId.IsValid()) return true;
 if (Message.Role != EACPMessageRole::User || !Message.PromptPresentation) return false;
 const auto* Attachment = Message.PromptPresentation->Attachments.FindByPredicate([&](const auto& Item)
 { return Item.Id == Image.AttachmentId && Item.Kind == TEXT("ImageAsset"); });
 return Attachment && (!Attachment->MimeType.IsSet() || Attachment->MimeType.GetValue() == Image.MimeType);
}
TArray<FACPToolResultImage> TakeAcceptedImages(FACPAgentPrompt& Prompt)
{
 if (!Prompt.Presentation) return {};
 auto Images = DescribeImages(*Prompt.Presentation);
 for (auto& Image : Images)
 {
  auto* Source = Prompt.Attachments.FindByPredicate([&](const auto& Item)
  { return Item.AttachmentId == Image.AttachmentId && Item.Type == EACPAttachmentType::ImageAsset; });
  if (!Source) continue;
  auto& Input = Source->ImageAttachment;
  if (Input.MimeType != Image.MimeType || (Image.MimeType != TEXT("image/png") && Image.MimeType != TEXT("image/jpeg"))
   || Input.ImageBase64.IsEmpty() || Input.ImageBase64.Len() > MaxEncodedCharacters
   || Input.Width < 0 || Input.Height < 0 || Input.Width > 4096 || Input.Height > 4096 || int64(Input.Width) * Input.Height > MaxPixels) continue;
  Image.CapturedBase64 = RetainEncoded(MoveTemp(Input.ImageBase64));
 }
 return Images;
}
}

// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/PromptImageCapture.h"
#include "AgentRuntime/PromptPresentation.h"
#include "ACPSessionManager.h"
#include "ACPAttachmentManager.h"
#include "Chat/ChatStore.h"
#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatStoredSources.h"
#include "NativeChat/NativeChatSnapshot.h"
#include "NativeChat/NativeChatImagePreview.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/Base64.h"
#include "Modules/ModuleManager.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatUserImageCaptureTest, "NeoStack.NativeChat.Images.UserCaptureAndIdentity",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatUserImageCaptureTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 static_assert(NeoStackPromptImages::MaxEncodedCharacters == NativeImageEncodedLimit && NeoStackPromptImages::MaxPixels == NativeImagePixelLimit);
 auto& Decoder = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
 TArray<FColor> Pixels; Pixels.Add(FColor(40, 180, 70, 255)); TArray64<uint8> Compressed;
 Decoder.CompressImage(Compressed, EImageFormat::PNG, FImageView(Pixels.GetData(), 1, 1));
 const FString Png = FBase64::Encode(Compressed.GetData(), static_cast<uint32>(Compressed.Num()));
 if (!TestTrue(TEXT("Generate a valid owned PNG fixture"), !Png.IsEmpty())) return false;
 auto MakePrompt = [&](const FString& Data)
 {
  FACPAgentPrompt Prompt; Prompt.Text = TEXT("Describe this exact attached image.");
  FACPContextAttachment Attachment; Attachment.Type = EACPAttachmentType::ImageAsset;
  Attachment.ImageAttachment.DisplayName = TEXT("original.png"); Attachment.ImageAttachment.Path = TEXT("/not-read/original.png");
  Attachment.ImageAttachment.ImageBase64 = Data; Attachment.ImageAttachment.MimeType = TEXT("image/png");
  Attachment.ImageAttachment.Width = Attachment.ImageAttachment.Height = 1;
  Prompt.Attachments.Add(MoveTemp(Attachment)); FString Error;
  Prompt.Presentation = NeoStackPromptPresentation::Capture(Prompt, Prompt.Text, {}, false, Error); return Prompt;
 };
 auto Prompt = MakePrompt(Png);
 if (!TestTrue(TEXT("Original prompt metadata is valid"), Prompt.Presentation.IsValid())) return false;
 const FGuid AttachmentId = Prompt.Attachments[0].AttachmentId;
 FString Before, After, Error; NeoStackPromptPresentation::Serialize(*Prompt.Presentation, Before, Error);
 // This exact serializer populates the bridge's retained QueuedPrompts JSON.
 // Its image values must own the original bytes when transport is delayed.
 const auto QueuedContent = FACPAttachmentManager::SerializeForPrompt(Prompt.Attachments);
 auto Images = NeoStackPromptImages::TakeAcceptedImages(Prompt);
 if (!TestTrue(TEXT("Accepted attachment retains exact GUID and immutable bytes"), Images.Num() == 1 && Images[0].AttachmentId == AttachmentId && Images[0].CapturedBase64 && *Images[0].CapturedBase64 == Png)) return false;
 TestTrue(TEXT("Transfer does not make a second encoded payload copy"), Prompt.Attachments[0].ImageAttachment.ImageBase64.IsEmpty() && Images[0].Base64Data.IsEmpty());
 NeoStackPromptPresentation::Serialize(*Prompt.Presentation, After, Error);
 TestEqual(TEXT("Provider/replay presentation contract stays byte-for-byte unchanged"), After, Before);
 int32 QueuedImages = 0;
 for (const auto& Value : QueuedContent)
 {
  const auto Block = Value->AsObject(); FString Type;
  if (Block && Block->TryGetStringField(TEXT("type"), Type) && Type == TEXT("image"))
  { ++QueuedImages; TestEqual(TEXT("Actual delayed-send JSON still owns original submitted bytes after capture move"), Block->GetStringField(TEXT("data")), Png); }
 }
 TestEqual(TEXT("Exactly one original image remains in delayed-send JSON"), QueuedImages, 1);

 bool bNotified = false, bNotificationOwnsCapture = false;
 FACPSessionManager Manager(false); const FString Id = TEXT("owned-user-image-fixture");
 Manager.OnSessionMessageAdded.AddLambda([&](const FString&, const FACPChatMessage& Notified)
 {
  bNotified = true;
  for (const auto& Part : Notified.ContentBlocks) for (const auto& Image : Part.ToolResultImages) bNotificationOwnsCapture |= Image.CapturedBase64.IsValid();
 });
 FACPActiveSession Session; Session.Metadata.SessionId = Id; Session.bIsLoadingHistory = true;
 Manager.ActiveSessions.Add(Id, MoveTemp(Session));
 // AddUserMessage retains its existing queued notification. Drain it while
 // this private manager still lives; fixture never opens the production store.
 ON_SCOPE_EXIT { FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread); };
 Manager.AddUserMessage(Id, Prompt.Text, {}, FString(), false, Prompt.Presentation, MoveTemp(Images));
 if (!TestTrue(TEXT("Actual accepted user message was recorded"), Manager.ActiveSessions[Id].Messages.Num() == 1
  && Manager.ActiveSessions[Id].Messages[0].ContentBlocks.Num() == 1 && Manager.ActiveSessions[Id].Messages[0].ContentBlocks[0].ToolResultImages.Num() == 1)) return false;
 FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
 TestTrue(TEXT("Queued message notification owns metadata without captured bytes"), bNotified && !bNotificationOwnsCapture);
 auto& Message = Manager.ActiveSessions[Id].Messages[0];
 TestTrue(TEXT("Single-text-block prompt contract remains valid"), NeoStackPromptPresentation::MatchesMessage(*Prompt.Presentation, Message));
 const auto& Captured = Message.ContentBlocks[0].ToolResultImages[0];
 const auto SharedBytes = Captured.CapturedBase64;
 FACPToolImageReadToken Token;
 if (!TestTrue(TEXT("Actual chunked active reader admits captured attachment"), Manager.BeginSessionToolImageRead(Id, 0, Message.MessageId, 0, 0, NativeImageEncodedLimit, Token, Error))) return false;
 TestTrue(TEXT("Read token carries exact GUID and no captured payload ownership"), Token.Header.AttachmentId == AttachmentId && !Token.Header.CapturedBase64 && Token.Header.Base64Data.IsEmpty());
 FACPToolImageReadChunk Chunk; FString Read;
 while (Read.Len() < Token.EncodedCharacters)
 {
  if (!TestTrue(TEXT("Actual slice succeeds"), Manager.ReadSessionToolImageSlice(Token, Read.Len(), Chunk, Error)) || Chunk.Count <= 0) return false;
  TestTrue(TEXT("Every image copy stays within the lock slice cap"), Chunk.Count <= FACPTranscriptSnapshotSlice::MaxCharacters);
  Read.AppendChars(Chunk.Characters, Chunk.Count);
 }
 TestEqual(TEXT("Captured reader returns original bytes without reading original path"), Read, Png);
 TestTrue(TEXT("Final zero-byte read validates image identity"), Manager.ReadSessionToolImageSlice(Token, Read.Len(), Chunk, Error) && Chunk.Count == 0);

 // The actual codec writes metadata only: no multi-MiB decode/write is added
 // to synchronous AddUserMessage persistence and no historical image is invented.
 const FString Saved = FNeoStackChatStore::MessageToJson(Id, Message);
 TestTrue(TEXT("Stored form contains the original attachment ID but no inline captured bytes"), Saved.Contains(AttachmentId.ToString(EGuidFormats::DigitsWithHyphens)) && !Saved.Contains(Png));
 TestTrue(TEXT("Serialization leaves active immutable bytes and missing sidecar unchanged"), Captured.CapturedBase64 == SharedBytes && Captured.StoredFileName.IsEmpty());
 TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Saved), Object);
 FACPChatMessage Parsed;
 if (!TestTrue(TEXT("Actual stored parser accepts current user image metadata"), FNeoStackChatStore::ParseMessageObject(Id, Object, Parsed, false)
  && Parsed.ContentBlocks.Num() == 1 && Parsed.ContentBlocks[0].ToolResultImages.Num() == 1)) return false;
 TestTrue(TEXT("Closed history does not claim retained user image bytes"), Parsed.ContentBlocks[0].ToolResultImages[0].AttachmentId == AttachmentId && !Parsed.ContentBlocks[0].ToolResultImages[0].CapturedBase64 && Parsed.ContentBlocks[0].ToolResultImages[0].StoredFileName.IsEmpty());
 FTranscriptDocument Document; Document.UpdateMessage(Parsed, 1); FTranscriptPresentation Presentation; TArray<FTranscriptBlockPtr> Rows;
 Presentation.Rebuild(Document, {Parsed.MessageId}, Rows);
 TestTrue(TEXT("User prompt gets one exact image action on its first body block"), Rows.Num() == 1 && Rows[0]->Presentation->ImageCount == 1 && Rows[0]->Presentation->ImagePartIndex == 0);
 TestFalse(TEXT("Ordinary display copies no encoded payload into text"), Document.CopyMessageText(Parsed.MessageId).Contains(Png));

 const auto StoredBlock = Object->GetArrayField(TEXT("contentBlocks"))[0]->AsObject();
 const auto StoredImage = StoredBlock->GetArrayField(TEXT("images"))[0]->AsObject();
 StoredImage->SetStringField(TEXT("attachmentId"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
 FACPChatMessage RefusedStored;
 TestFalse(TEXT("Stored image must match the recorded attachment GUID"), FNeoStackChatStore::ParseMessageObject(Id, Object, RefusedStored, false));
 StoredImage->SetNumberField(TEXT("attachmentId"), 1);
 TestFalse(TEXT("Stored attachment identity cannot be coerced from another JSON type"), FNeoStackChatStore::ParseMessageObject(Id, Object, RefusedStored, false));
 StoredBlock->RemoveField(TEXT("images"));
 FACPChatMessage Older;
 TestTrue(TEXT("Older presentation-only history retains exact unavailable image metadata"), FNeoStackChatStore::ParseMessageObject(Id, Object, Older, false)
  && Older.ContentBlocks.Num() == 1 && Older.ContentBlocks[0].ToolResultImages.Num() == 1 && Older.ContentBlocks[0].ToolResultImages[0].AttachmentId == AttachmentId
  && !Older.ContentBlocks[0].ToolResultImages[0].CapturedBase64 && Older.ContentBlocks[0].ToolResultImages[0].StoredFileName.IsEmpty());

 // This exercises an already represented stored image block, not unsupported
 // ACP agent_message_chunk image parsing. No sidecar is created or read here.
 FACPChatMessage Standalone; Standalone.Role = EACPMessageRole::Assistant;
 FACPContentBlock ImagePart; ImagePart.Type = EACPContentBlockType::Image;
 FACPToolResultImage Recorded; Recorded.MimeType = TEXT("image/png"); Recorded.StoredFileName = FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png");
 const FString RecordedName = Recorded.StoredFileName;
 ImagePart.ToolResultImages.Add(MoveTemp(Recorded)); Standalone.ContentBlocks.Add(MoveTemp(ImagePart));
 TSharedPtr<FJsonObject> StandaloneObject; FACPChatMessage ParsedStandalone;
 FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FNeoStackChatStore::MessageToJson(Id, Standalone)), StandaloneObject);
 if (!TestTrue(TEXT("Actual stored parser preserves represented standalone image identity"), FNeoStackChatStore::ParseMessageObject(Id, StandaloneObject, ParsedStandalone, false)
  && ParsedStandalone.MessageId == Standalone.MessageId && ParsedStandalone.ContentBlocks.Num() == 1 && ParsedStandalone.ContentBlocks[0].Type == EACPContentBlockType::Image)) return false;
 Document.UpdateMessage(ParsedStandalone, 1); Presentation.Rebuild(Document, {ParsedStandalone.MessageId}, Rows);
 TestTrue(TEXT("Represented standalone image exposes its exact first-part image menu"), !Rows.IsEmpty() && Rows[0]->Presentation->ImageCount == 1 && Rows[0]->Presentation->ImagePartIndex == 0);

 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Start private image worker"), Jobs.Start(1, 4))) return false;
 FStoredSourceRetirement Sources(Jobs); FBackgroundJobScope Scope;
 ON_SCOPE_EXIT { Jobs.Shutdown(); Sources.Shutdown(); };
 auto PageFuture = Jobs.Submit<FStoredTranscriptPage>(Scope, [&Sources, Parsed, ParsedStandalone](const FBackgroundJobCancellation&) mutable
 {
  FNeoStackStoredMessagePage Page; FNeoStackStoredMessage Entry; Entry.MessageIndex = 9; Entry.Message = MoveTemp(Parsed); Page.Messages.Add(MoveTemp(Entry));
  FNeoStackStoredMessage StandaloneEntry; StandaloneEntry.MessageIndex = 14; StandaloneEntry.Message = MoveTemp(ParsedStandalone); Page.Messages.Add(MoveTemp(StandaloneEntry));
  return Sources.AdoptPage(MoveTemp(Page), 7);
 });
 if (!TestTrue(TEXT("Metadata-only saved adoption completes"), PageFuture.WaitFor(FTimespan::FromSeconds(5)))) return false;
 auto Page = PageFuture.Consume(); FStoredToolImageReference Reference; FText LookupError;
 TestTrue(TEXT("Saved missing sidecar is explicit rather than using today's source file"), Page.IsSet() && !FindStoredToolImage(Page->Entries[0], 0, 0, Reference, LookupError) && LookupError.ToString().Contains(TEXT("no saved sidecar")));
 TestTrue(TEXT("Represented saved standalone image retains its exact recorded sidecar reference"), Page.IsSet() && Page->Entries.Num() == 2 && FindStoredToolImage(Page->Entries[1], 0, 0, Reference, LookupError) && Reference.FileName == RecordedName);
 auto Decode = Jobs.Submit<FNativeDecodedImage>(Scope, [Read = MoveTemp(Read), &Decoder](const FBackgroundJobCancellation& Cancel) mutable
 { FACPToolResultImage Image; Image.MimeType = TEXT("image/png"); Image.Base64Data = MoveTemp(Read); return DecodeNativeImagePreview(MoveTemp(Image), Decoder, Cancel); });
 if (!TestTrue(TEXT("Captured bytes decode on owned worker"), Decode.WaitFor(FTimespan::FromSeconds(5)))) return false;
 const auto Decoded = Decode.Consume(); TestTrue(TEXT("Actual original PNG reaches bounded decoder"), Decoded.IsSet() && Decoded->Error.IsEmpty() && Decoded->Width == 1 && Decoded->Height == 1);
 Message.ContentBlocks[0].ToolResultImages[0].AttachmentId = FGuid::NewGuid();
 TestFalse(TEXT("Changed attachment GUID rejects a retained token even without a revision notification"), Manager.ReadSessionToolImageSlice(Token, 0, Chunk, Error));
 TestFalse(TEXT("Changed attachment GUID cannot start another read"), Manager.BeginSessionToolImageRead(Id, 0, Message.MessageId, 0, 0, NativeImageEncodedLimit, Token, Error));

 auto Huge = MakePrompt(FString::ChrN(NeoStackPromptImages::MaxEncodedCharacters + 1, 'A'));
 auto Refused = NeoStackPromptImages::TakeAcceptedImages(Huge);
 TestTrue(TEXT("Oversize source keeps attachment identity without retaining preview bytes"), Refused.Num() == 1 && Refused[0].AttachmentId.IsValid() && !Refused[0].CapturedBase64 && !Huge.Attachments[0].ImageAttachment.ImageBase64.IsEmpty());
 // Global captured-data admission includes every canonical owner, not only
 // the visible 200-message window. Releasing owners returns the same budget.
 TArray<TSharedPtr<const FString, ESPMode::ThreadSafe>> Held;
 int64 Retained = 0; int32 Rejected = 0;
 for (int32 Index = 0; Index < 6; ++Index)
 {
  auto Large = MakePrompt(FString::ChrN(NeoStackPromptImages::MaxEncodedCharacters, 'A'));
  auto Captures = NeoStackPromptImages::TakeAcceptedImages(Large);
  if (Captures[0].CapturedBase64) { Retained += Captures[0].CapturedBase64->Len(); Held.Add(Captures[0].CapturedBase64); }
  else ++Rejected;
 }
 TestTrue(TEXT("Aggregate captured data stays bounded across prompts"), Retained <= NeoStackPromptImages::MaxRetainedCharacters && Rejected > 0);
 Held.Reset();
 auto RetryPrompt = MakePrompt(Png); auto RetryCapture = NeoStackPromptImages::TakeAcceptedImages(RetryPrompt);
 TestTrue(TEXT("Releasing canonical snapshot owners returns capture budget"), RetryCapture.Num() == 1 && RetryCapture[0].CapturedBase64);
 return true;
}
#endif

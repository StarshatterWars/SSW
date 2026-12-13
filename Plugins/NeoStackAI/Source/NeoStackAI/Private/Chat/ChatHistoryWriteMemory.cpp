// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatHistoryWriter.h"

uint64 MeasureNeoStackHistoryWrite(const FNeoStackHistoryWrite& Write)
{
 // Charge every shared reference conservatively, plus control-block headroom.
 // Once the store's 8 MiB payload limit is exceeded, stop traversal immediately.
 constexpr uint64 Limit = 8 * 1024 * 1024;
 uint64 Bytes = sizeof(Write) + 64;
 const auto Add = [&](uint64 Size) { Bytes = Size > Limit || Bytes > Limit - Size ? MAX_uint64 : Bytes + Size; };
 const auto Text = [&](const FString& Value) { Add(Value.GetAllocatedSize()); };
 const auto Contexts = [&](const TArray<FACPMessageContext>& Values)
 {
  Add(Values.GetAllocatedSize()); if (Bytes > Limit) return;
  for (const auto& C : Values) { Text(C.Path); Text(C.DisplayName); Text(C.ErrorMessage); if (Bytes > Limit) return; }
 };
 Text(Write.SessionId); Text(Write.Metadata.SessionId); Text(Write.Metadata.AgentName);
 Text(Write.Metadata.Title); Text(Write.Metadata.ModelId); Text(Write.Metadata.AgentSessionId);
 if (Write.ProviderBinding)
 {
  const auto& B = Write.ProviderBinding.GetValue();
  Text(B.ProviderId); Text(B.Transport); Text(B.AgentConfigId); Text(B.ResumeCursorJson); Text(B.RuntimePayloadJson); Text(B.Status);
 }
 Add(Write.Messages.GetAllocatedSize()); if (Bytes > Limit) return MAX_uint64;
 for (const auto& Message : Write.Messages)
 {
  Text(Message.ProviderText); Contexts(Message.Contexts); Add(Message.ContentBlocks.GetAllocatedSize());
  if (Bytes > Limit) return MAX_uint64;
  if (Message.JournalLink)
  { Add(sizeof(*Message.JournalLink) + 64); Text(Message.JournalLink->CommandId); Text(Message.JournalLink->FirstRecord.SessionId); }
  if (Message.PromptPresentation)
  {
   const auto& P = *Message.PromptPresentation; Add(sizeof(P) + 64); Text(P.CommandId); Text(P.DisplayText); Contexts(P.Contexts);
   Add(P.Attachments.GetAllocatedSize()); if (Bytes > Limit) return MAX_uint64;
   for (const auto& A : P.Attachments)
   { Text(A.Kind); Text(A.Label); if (A.Reference) Text(*A.Reference); if (A.MimeType) Text(*A.MimeType); if (Bytes > Limit) return MAX_uint64; }
  }
  for (const auto& Block : Message.ContentBlocks)
  {
   Text(Block.Text); Text(Block.ToolCallId); Text(Block.ToolName); Text(Block.ToolArguments); Text(Block.ToolCallKind);
   Text(Block.ToolCallStatus); Text(Block.ParentToolCallId); Text(Block.ToolResultContent);
   Add(Block.ToolResultImages.GetAllocatedSize()); if (Bytes > Limit) return MAX_uint64;
   for (const auto& Image : Block.ToolResultImages)
   {
    Text(Image.Base64Data); Text(Image.MimeType); Text(Image.StoredFileName); Text(Image.CaptureError);
    if (Image.CapturedBase64) { Add(sizeof(FString) + 64); Text(*Image.CapturedBase64); }
    if (Image.CaptureEligibility) Add(sizeof(TAtomic<bool>) + 64);
    if (Image.SidecarPublication) { Add(sizeof(FACPImageSidecarPublication) + 64); Text(Image.SidecarPublication->FileName); }
    if (Bytes > Limit) return MAX_uint64;
   }
  }
 }
 return Bytes;
}

// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/AssistantImageCapture.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/Base64.h"

namespace NeoStackAssistantImages
{
FACPAssistantImageSource Describe(const FJsonObject& Content)
{
 FACPAssistantImageSource Out;
 const auto Mime = Content.TryGetField(TEXT("mimeType"));
 if (!Mime || Mime->Type != EJson::String || Mime->GetMemoryFootprint() > 1024
  || !Mime->TryGetString(Out.MimeType) || Out.MimeType.Len() > 128
  || (Out.MimeType != TEXT("image/png") && Out.MimeType != TEXT("image/jpeg")))
 { Out.MimeType.Empty(); Out.Error = TEXT("This assistant image format is unavailable. PNG and JPEG inline images are supported."); return Out; }
 const auto Data = Content.TryGetField(TEXT("data"));
 // String footprint is constant-time in installed UE5.8 JsonValue.h. Do not
 // traverse an object or copy the encoded scalar on this thread.
 if (!Data || Data->Type != EJson::String)
 { Out.Error = TEXT("This assistant image has no inline data. Remote URLs and local paths are not downloaded or read."); return Out; }
 if (Data->GetMemoryFootprint() > SIZE_T(MaxSourceCharacters + 1) * sizeof(TCHAR) + 256)
 { Out.Error = TEXT("This assistant image exceeds the supported message size."); return Out; }
 Out.EncodedValue = Data;
 return Out;
}

FACPToolResultImage Capture(const FJsonValue* Source, const FString& Mime,
 IImageWrapperModule& Images, const TAtomic<bool>& Eligibility, const NeoStackNativeChat::FBackgroundJobCancellation& Cancel)
{
 check(!IsInGameThread());
 FACPToolResultImage Out; Out.MimeType = Mime;
 const auto Cancelled = [&] { return Cancel.IsCancelled() || !Eligibility.Load(); };
 const auto Fail = [&](const TCHAR* Reason) { Out.CaptureError = Reason; return MoveTemp(Out); };
 if (Cancelled()) return Fail(TEXT("Image preparation was cancelled."));
 FString Encoded;
 if (!Source || Source->Type != EJson::String || !Source->TryGetString(Encoded)
  || Encoded.IsEmpty() || Encoded.Len() > MaxSourceCharacters)
  return Fail(TEXT("This assistant image has missing or oversized inline data."));
 TArray<uint8> Bytes;
 if (Cancelled() || !FBase64::Decode(Encoded, Bytes) || Bytes.IsEmpty()
  || Bytes.Num() > NeoStackPromptImages::MaxCompressedBytes)
  return Fail(TEXT("This assistant image has invalid inline data."));
 const EImageFormat Format = Mime == TEXT("image/png") ? EImageFormat::PNG
  : Mime == TEXT("image/jpeg") ? EImageFormat::JPEG : EImageFormat::Invalid;
 if (Format == EImageFormat::Invalid || Images.DetectImageFormat(Bytes.GetData(), Bytes.Num()) != Format)
  return Fail(TEXT("This assistant image does not match its reported PNG or JPEG format."));
 if (Cancelled()) return Fail(TEXT("Image preparation was cancelled."));
 auto Header = Images.CreateImageWrapper(Format);
 if (!Header || !Header->SetCompressed(Bytes.GetData(), Bytes.Num()))
  return Fail(TEXT("This assistant image could not be read."));
 const int64 Width = Header->GetWidth(), Height = Header->GetHeight();
 if (Width <= 0 || Height <= 0 || Width > 4096 || Height > 4096
  || Width * Height > NeoStackPromptImages::MaxPixels || Header->GetBitDepth() > 8)
  return Fail(TEXT("This assistant image exceeds the supported dimensions or color depth."));
 if (Cancelled()) return Fail(TEXT("Image preparation was cancelled."));
 Out.CapturedBase64 = NeoStackPromptImages::RetainEncoded(MoveTemp(Encoded));
 if (!Out.CapturedBase64) return Fail(TEXT("Image memory is full. This image was not retained."));
 Out.Width = static_cast<int32>(Width); Out.Height = static_cast<int32>(Height);
 return Out;
}
}

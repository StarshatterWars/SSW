// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ACPTypes.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
class IImageWrapperModule;

namespace NeoStackAssistantImages
{
// hostd's complete JSON payload cap is 512 KiB. This is only an upper bound
// on the scalar: the actual transport includes metadata/JSON overhead too.
constexpr int32 MaxSourceCharacters = 512 * 1024;
FACPAssistantImageSource Describe(const FJsonObject& Content);
// Worker only. Source is borrowed from the service's GT-owned pending pin.
FACPToolResultImage Capture(const FJsonValue* Source, const FString& Mime,
 IImageWrapperModule& Images, const TAtomic<bool>& Eligibility, const NeoStackNativeChat::FBackgroundJobCancellation& Cancel);
}

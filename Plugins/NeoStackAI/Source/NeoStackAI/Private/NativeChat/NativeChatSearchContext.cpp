// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSearchContext.h"
namespace NeoStackNativeChat
{
FNativeSearchContext BuildNativeSearchContext(const FString& Source, int32 Offset, int32 Length)
{
	FNativeSearchContext Result;
	if (Offset < 0 || Length <= 0 || Length > 128 || Offset > Source.Len() - Length) return Result;
	int32 Start = FMath::Max(0, Offset - 48);
	// Do not cut a UTF-16 pair at either display boundary. This does not claim
	// grapheme shaping; the exact selected source range stays unchanged.
	if (Start > 0 && uint32(Source[Start]) >= 0xDC00 && uint32(Source[Start]) <= 0xDFFF) --Start;
	int32 End = Start + FMath::Min(240, Source.Len() - Start);
	if (End < Source.Len() && End > 0 && uint32(Source[End - 1]) >= 0xD800 && uint32(Source[End - 1]) <= 0xDBFF) --End;
	Result.Text = (Start ? TEXT("…") : TEXT("")) + Source.Mid(Start, End - Start);
	if (End < Source.Len()) Result.Text += TEXT("…");
	Result.Text.ReplaceInline(TEXT("\r"), TEXT(" ")); Result.Text.ReplaceInline(TEXT("\n"), TEXT(" ")); Result.Text.ReplaceInline(TEXT("\t"), TEXT(" "));
	Result.HitOffset = (Start ? 1 : 0) + Offset - Start;
	Result.Highlight = Result.Text.Mid(Result.HitOffset, Length);
	return Result;
}
}

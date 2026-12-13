// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

namespace NeoStackNativeChat
{
constexpr int32 MaxNativeJsonDepth = 16;

// Eligibility preflight, not a replacement JSON validator. UE deserializes
// iteratively, but destroying its nested shared DOM values recurses. Bound
// depth before constructing that DOM, including malformed/duplicate-key input.
inline bool IsNativeJsonArgumentSafe(const FString& Text, int32 MaxCharacters = 64 * 1024 - 1)
{
 if (MaxCharacters < 0 || Text.Len() > MaxCharacters) return false;
 TCHAR Containers[MaxNativeJsonDepth];
 int32 Depth = 0;
 bool bInString = false, bEscaped = false;
 for (const TCHAR Character : Text)
 {
  if (bInString)
  {
   if (bEscaped) bEscaped = false;
   else if (Character == TEXT('\\')) bEscaped = true;
   else if (Character == TEXT('"')) bInString = false;
   continue;
  }
  if (Character == TEXT('"')) bInString = true;
  else if (Character == TEXT('{') || Character == TEXT('['))
  {
   if (Depth == MaxNativeJsonDepth) return false;
   Containers[Depth++] = Character;
  }
  else if (Character == TEXT('}') || Character == TEXT(']'))
  {
   if (Depth == 0 || Containers[Depth - 1] != (Character == TEXT('}') ? TEXT('{') : TEXT('['))) return false;
   --Depth;
  }
 }
 return Depth == 0 && !bInString;
}
}

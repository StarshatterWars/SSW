// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Tools/UEToolsetsBridgePolicy.h"

#include "Dom/JsonValue.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	FCriticalSection GExecutionGuardLock;
	bool GExecutionInFlight = false;

	bool MatchesAny(const FString& Name, const TArray<FString>& Patterns)
	{
		for (FString Pattern : Patterns)
		{
			Pattern.TrimStartAndEndInline();
			if (!Pattern.IsEmpty() && Name.MatchesWildcard(Pattern, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}
}

namespace UE::NeoStack::ToolsetsBridge
{
	bool IsExecutionAllowed(
		const FString& FullyQualifiedToolName,
		const TArray<FString>& AllowedPatterns,
		const TArray<FString>& BlockedPatterns,
		FString* OutReason)
	{
		if (FullyQualifiedToolName.IsEmpty())
		{
			if (OutReason)
			{
				*OutReason = TEXT("The fully qualified UE tool name is empty.");
			}
			return false;
		}

		if (MatchesAny(FullyQualifiedToolName, BlockedPatterns))
		{
			if (OutReason)
			{
				*OutReason = FString::Printf(
					TEXT("UE tool '%s' is blocked by NeoStack policy."),
					*FullyQualifiedToolName);
			}
			return false;
		}

		if (AllowedPatterns.IsEmpty() || !MatchesAny(FullyQualifiedToolName, AllowedPatterns))
		{
			if (OutReason)
			{
				*OutReason = FString::Printf(
					TEXT("UE tool '%s' is not in NeoStack's curated allow list."),
					*FullyQualifiedToolName);
			}
			return false;
		}

		return true;
	}

	TSharedPtr<FJsonValue> ParseJsonValueOrString(const FString& Json)
	{
		TSharedPtr<FJsonValue> Parsed;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid())
		{
			return Parsed;
		}

		// Some engine versions only accept object/array JSON at the document
		// root for the FJsonValue overload. Wrapping once lets scalar JSON
		// values (including the reflected FString transport layer) decode too.
		TArray<TSharedPtr<FJsonValue>> WrappedValues;
		const TSharedRef<TJsonReader<>> WrappedReader =
			TJsonReaderFactory<>::Create(TEXT("[") + Json + TEXT("]"));
		if (FJsonSerializer::Deserialize(WrappedReader, WrappedValues)
			&& WrappedValues.Num() == 1
			&& WrappedValues[0].IsValid())
		{
			return WrappedValues[0];
		}
		return MakeShared<FJsonValueString>(Json);
	}

	bool TryAcquireExecutionGuard()
	{
		FScopeLock Lock(&GExecutionGuardLock);
		if (GExecutionInFlight)
		{
			return false;
		}
		GExecutionInFlight = true;
		return true;
	}

	void ReleaseExecutionGuard()
	{
		FScopeLock Lock(&GExecutionGuardLock);
		GExecutionInFlight = false;
	}

	bool IsExecutionGuardActive()
	{
		FScopeLock Lock(&GExecutionGuardLock);
		return GExecutionInFlight;
	}
}

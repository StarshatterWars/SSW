// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ManagedAgentReadiness.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
namespace NeoStackManagedReadiness
{
FText Describe(const TArray<TSharedPtr<FJsonValue>>& Rows, const FString& RegistryId)
{
	for (int32 Index = 0; Index < FMath::Min(Rows.Num(), 64); ++Index)
	{
		if (!Rows[Index] || Rows[Index]->Type != EJson::Object) continue;
		const auto Row = Rows[Index]->AsObject(); FString Id, Installed, Error;
		if (!Row || !Row->TryGetStringField(TEXT("agentId"), Id) || Id != RegistryId) continue;
		bool Updating = false, Checking = false, Restart = false;
		Row->TryGetBoolField(TEXT("updating"), Updating); Row->TryGetBoolField(TEXT("checking"), Checking);
		Row->TryGetBoolField(TEXT("restartRecommended"), Restart);
		Row->TryGetStringField(TEXT("installedVersion"), Installed); Row->TryGetStringField(TEXT("error"), Error);
		if (Updating) return FText::FromString(TEXT("Downloading and validating an agent update. You can keep drafting or switch chats."));
		if (Checking) return FText::FromString(TEXT("Checking agent updates while this session starts."));
		if (!Error.IsEmpty()) return FText::FromString(Installed.IsEmpty()
			? TEXT("Agent setup needs attention. Check Agents in Settings for details and retry.")
			: TEXT("The update check failed; the installed agent remains available. Check Agents in Settings to retry."));
		if (Restart) return FText::FromString(TEXT("A newer agent is installed for new sessions. Existing sessions keep their running version."));
		return FText::GetEmpty();
	}
	return FText::GetEmpty();
}
}

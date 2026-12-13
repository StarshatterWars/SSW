// Copyright 2026 Betide Studio. All Rights Reserved.

#include "ACPRequests.h"
#include "ACPAttachmentManager.h"
#include "ACPSettings.h"
#include "ACPTypes.h"

namespace ACPRequests
{
	TSharedRef<FJsonObject> MakeTextContentBlock(const FString& Text)
	{
		TSharedRef<FJsonObject> Block = MakeShared<FJsonObject>();
		Block->SetStringField(TEXT("type"), TEXT("text"));
		Block->SetStringField(TEXT("text"), Text);
		return Block;
	}

	TArray<TSharedPtr<FJsonValue>> BuildPromptContent(
		const FString& AgentName,
		const FACPAgentPrompt& Prompt,
		bool bFirstPromptInSession)
	{
		TArray<TSharedPtr<FJsonValue>> Content;

		// System-prompt block, honoring the agent's delivery mode.
		if (const UACPSettings* Settings = UACPSettings::Get())
		{
			const ESystemPromptDelivery Delivery = Settings->GetSystemPromptDeliveryForAgent(AgentName);
			const bool bShouldPrepend = (Delivery == ESystemPromptDelivery::EveryUserMessage)
				|| (Delivery == ESystemPromptDelivery::FirstUserMessage && bFirstPromptInSession);
			if (bShouldPrepend)
			{
				const FString EffectivePrompt = Settings->GetEffectiveSystemPromptAppend();
				if (!EffectivePrompt.IsEmpty())
				{
					TSharedPtr<FJsonObject> SysBlock = MakeShared<FJsonObject>();
					SysBlock->SetStringField(TEXT("type"), TEXT("text"));
					SysBlock->SetStringField(TEXT("text"),
						TEXT("<system-instructions>\n") + EffectivePrompt + TEXT("\n</system-instructions>"));

					// Assistant-only audience so it never renders as user text.
					TSharedPtr<FJsonObject> Annotations = MakeShared<FJsonObject>();
					TArray<TSharedPtr<FJsonValue>> Audience;
					Audience.Add(MakeShared<FJsonValueString>(TEXT("assistant")));
					Annotations->SetArrayField(TEXT("audience"), Audience);
					SysBlock->SetObjectField(TEXT("annotations"), Annotations);

					Content.Add(MakeShared<FJsonValueObject>(SysBlock));
				}
			}
		}

		// Attachment context blocks come before the user text.
		TArray<TSharedPtr<FJsonValue>> AttachmentBlocks =
			FACPAttachmentManager::SerializeForPrompt(Prompt.Attachments);
		for (const TSharedPtr<FJsonValue>& Block : AttachmentBlocks)
		{
			Content.Add(Block);
		}

		Content.Add(MakeShared<FJsonValueObject>(MakeTextContentBlock(Prompt.Text)));
		return Content;
	}
}

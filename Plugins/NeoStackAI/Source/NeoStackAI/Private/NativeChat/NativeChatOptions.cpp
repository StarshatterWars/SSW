// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatOptions.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "ACPSettings.h"
#include "AgentService.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Chat/ChatModelRegistry.h"
#include "Chat/ChatSessionManager.h"
#include "Chat/ChatTypes.h"
#include "Serialization/JsonSerializer.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatOptions"

namespace NeoStackNativeChat
{
FString FAgentOption::CurrentLabel() const
{
	if (bBoolean) return Current == TEXT("true") ? TEXT("On") : TEXT("Off");
	const FOptionChoice* Choice = Choices.FindByPredicate([&](const FOptionChoice& C) { return C.Value == Current; });
	return Choice ? Choice->Name : Current;
}

TArray<FAgentOption> ParseConfigOptions(const TArray<TSharedPtr<FJsonValue>>& Values)
{
	TArray<FAgentOption> Result;
	for (const auto& Value : Values)
	{
		if (!Value || Value->Type != EJson::Object) continue;
		const auto Object = Value->AsObject();
		FAgentOption Option; FString Type;
		if (!Object->TryGetStringField(TEXT("id"), Option.Id) || Option.Id.IsEmpty()
			|| !Object->TryGetStringField(TEXT("type"), Type)) continue;
		if (Result.ContainsByPredicate([&](const FAgentOption& Existing) { return Existing.Id == Option.Id; })) continue;
		Object->TryGetStringField(TEXT("name"), Option.Name);
		if (Option.Name.IsEmpty()) Option.Name = Option.Id;
		Object->TryGetStringField(TEXT("description"), Option.Description);
		Object->TryGetStringField(TEXT("category"), Option.Category);
		if (Type == TEXT("boolean"))
		{
			bool Current = false;
			if (!Object->HasTypedField<EJson::Boolean>(TEXT("currentValue"))
				|| !Object->TryGetBoolField(TEXT("currentValue"), Current)) continue;
			Option.bBoolean = true; Option.Current = Current ? TEXT("true") : TEXT("false");
		}
		else if (Type == TEXT("select"))
		{
			Object->TryGetStringField(TEXT("currentValue"), Option.Current);
			const TArray<TSharedPtr<FJsonValue>>* Choices = nullptr;
			if (Object->TryGetArrayField(TEXT("options"), Choices))
			{
				auto AddChoice = [&](const TSharedPtr<FJsonValue>& Item, const FString& Group)
				{
					if (!Item || Item->Type != EJson::Object) return;
					FOptionChoice Choice;
					if (!Item->AsObject()->TryGetStringField(TEXT("value"), Choice.Value)) return;
					if (Option.Choices.ContainsByPredicate([&](const FOptionChoice& C) { return C.Value == Choice.Value; })) return;
					Item->AsObject()->TryGetStringField(TEXT("name"), Choice.Name);
					if (Choice.Name.IsEmpty()) Choice.Name = Choice.Value;
					Item->AsObject()->TryGetStringField(TEXT("description"), Choice.Description);
					Choice.Group = Group; Option.Choices.Add(MoveTemp(Choice));
				};
				for (const auto& Item : *Choices)
				{
					if (!Item || Item->Type != EJson::Object) continue;
					const TArray<TSharedPtr<FJsonValue>>* GroupChoices = nullptr;
					if (Item->AsObject()->TryGetArrayField(TEXT("options"), GroupChoices))
					{
						FString Group; Item->AsObject()->TryGetStringField(TEXT("name"), Group);
						for (const auto& Nested : *GroupChoices) AddChoice(Nested, Group);
					}
					else AddChoice(Item, FString());
				}
			}
		}
		else continue;
		Result.Add(MoveTemp(Option));
	}
	return Result;
}

TArray<FAgentOption> ReadAgentOptions(const FString& SessionId, const FString& AgentName)
{
	const FACPActiveSession* Session = FACPSessionManager::Get().GetActiveSession(SessionId);
	if (!Session || Session->Metadata.AgentName != AgentName) return {};
	auto& Bridge = FRuntimeHostSessionBridge::Get();
	TArray<FAgentOption> Result = ParseConfigOptions(Bridge.GetConfigOptions(SessionId));
	const bool HasModel = Result.ContainsByPredicate([](const FAgentOption& O) { return O.IsModel(); });
	const bool HasReasoning = Result.ContainsByPredicate([](const FAgentOption& O) { return O.IsReasoning(); });
	const bool HasMode = Result.ContainsByPredicate([](const FAgentOption& O) { return O.IsMode(); });
	if (FACPAgentManager::Get().IsChatGatewayAgent(AgentName))
	{
		const auto Live = FChatSessionManager::Get().FindSession(SessionId);
		if (!Live) return Result;
		FACPAgentConfig Config; FACPAgentManager::Get().GetAgentConfig(AgentName, Config);
		FAgentOption Model;
		Model.Id = TEXT("model"); Model.Name = TEXT("Model"); Model.Category = TEXT("model"); Model.Source = EOptionSource::GatewayModel;
		Model.Current = Live->GetModelSelection();
		if (Model.Current.IsEmpty()) Model.Current = FChatModelRegistry::Get().GetSelectedModel();
		bool SupportsReasoning = false;
		for (const auto& M : FChatModelRegistry::Get().GetAllModelsFlat())
		{
			if (!Config.GatewayProviderId.IsEmpty() && M.ProviderId != Config.GatewayProviderId) continue;
			Model.Choices.Add({M.GetPrefixedId(), M.DisplayName, M.Description, M.ProviderDisplayName});
			if (M.GetPrefixedId() == Model.Current) SupportsReasoning = M.bSupportsReasoning;
		}
		if (!HasModel && !Model.Choices.IsEmpty()) Result.Add(MoveTemp(Model));
		if (!HasReasoning && SupportsReasoning)
		{
			FAgentOption Reasoning;
			Reasoning.Id = TEXT("thinking"); Reasoning.Name = TEXT("Reasoning"); Reasoning.Category = TEXT("thought_level");
			Reasoning.Source = EOptionSource::GatewayReasoning;
			Reasoning.Current = ChatTypes::ReasoningEffortToString(Live->GetReasoningEffort());
			for (const FString& Value : {FString(TEXT("none")), FString(TEXT("low")), FString(TEXT("medium")), FString(TEXT("high"))})
				Reasoning.Choices.Add({Value, Value, FString(), FString()});
			Result.Add(MoveTemp(Reasoning));
		}
		return Result;
	}
	// Legacy ACP adapters may publish model/mode state instead of generic options.
	if (!HasModel)
	{
		const auto State = Bridge.GetModelState(SessionId);
		FAgentOption Model; Model.Id = TEXT("model"); Model.Name = TEXT("Model"); Model.Category = TEXT("model");
		Model.Source = EOptionSource::RuntimeConfig; Model.Current = State.CurrentModelId;
		for (const auto& M : State.AvailableModels) Model.Choices.Add({M.ModelId, M.Name, M.Description, M.ProviderDisplayName});
		if (!Model.Choices.IsEmpty()) Result.Add(MoveTemp(Model));
	}
	if (!HasMode)
	{
		const auto State = Bridge.GetModeState(SessionId);
		FAgentOption Mode; Mode.Id = TEXT("mode"); Mode.Name = TEXT("Mode"); Mode.Category = TEXT("mode");
		Mode.Source = EOptionSource::RuntimeConfig; Mode.Current = State.CurrentModeId;
		for (const auto& M : State.AvailableModes) Mode.Choices.Add({M.ModeId, M.Name, M.Description, FString()});
		if (!Mode.Choices.IsEmpty()) Result.Add(MoveTemp(Mode));
	}
	if (!HasReasoning && Bridge.SupportsReasoningControl(SessionId))
	{
		FAgentOption Reasoning; Reasoning.Id = TEXT("thinking"); Reasoning.Name = TEXT("Reasoning"); Reasoning.Category = TEXT("thought_level");
		Reasoning.Source = EOptionSource::RuntimeReasoning; Reasoning.Current = Bridge.GetReasoningEffort(SessionId);
		for (const FString& Value : Bridge.GetReasoningEfforts(SessionId)) Reasoning.Choices.Add({Value, Value, FString(), FString()});
		Result.Add(MoveTemp(Reasoning));
	}
	return Result;
}

bool ApplyAgentOption(const FString& SessionId, const FString& AgentName, const FString& OptionId, const FString& Value, FString& Error)
{
	// Revalidate against this session's current catalog, never a stale open menu.
	const auto Options = ReadAgentOptions(SessionId, AgentName);
	const FAgentOption* Option = Options.FindByPredicate([&](const FAgentOption& O) { return O.Id == OptionId; });
	if (!Option || (Option->bBoolean ? Value != TEXT("true") && Value != TEXT("false")
		: !Option->Choices.ContainsByPredicate([&](const FOptionChoice& C) { return C.Value == Value; })))
	{
		Error = LOCTEXT("ThatSettingIsNoLongerAvailableInThisSession1f2863", "That setting is no longer available in this session.").ToString(); return false;
	}
	bool Accepted = false;
	switch (Option->Source)
	{
	case EOptionSource::Generic:
	{
		FString ValueJson = Value;
		if (!Option->bBoolean)
		{
			ValueJson.Reset();
			TArray<TSharedPtr<FJsonValue>> Wrapped{MakeShared<FJsonValueString>(Value)};
			FJsonSerializer::Serialize(Wrapped, TJsonWriterFactory<>::Create(&ValueJson));
			ValueJson = ValueJson.TrimStartAndEnd().Mid(1); ValueJson.LeftChopInline(1);
		}
		TSharedPtr<FJsonObject> Result;
		const FString Json = FAgentService::Get().SetSessionConfigOption(SessionId, OptionId, ValueJson);
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Result) && Result)
		{
			Result->TryGetBoolField(TEXT("accepted"), Accepted);
			if (!Accepted) Result->TryGetStringField(TEXT("message"), Error);
		}
		break;
	}
	case EOptionSource::RuntimeConfig: Accepted = FRuntimeHostSessionBridge::Get().SetSessionConfigValue(SessionId, OptionId, Value); break;
	case EOptionSource::RuntimeReasoning: Accepted = FRuntimeHostSessionBridge::Get().SetReasoningEffort(SessionId, Value); break;
	case EOptionSource::GatewayModel:
	case EOptionSource::GatewayReasoning:
		if (const auto Live = FChatSessionManager::Get().FindSession(SessionId))
		{
			if (Option->Source == EOptionSource::GatewayModel) Live->SetModelSelection(Value);
			else Live->SetReasoningEffort(ChatTypes::ReasoningEffortFromString(Value));
			Accepted = true;
		}
		break;
	}
	if (!Accepted && Error.IsEmpty()) Error = LOCTEXT("TheAgentIsNotReadyToChangeSettingsTryAgainWhenItIsConnec51eb46", "The agent is not ready to change settings. Try again when it is connected.").ToString();
	return Accepted;
}

void PersistConfirmedOption(const FString& AgentName, const FAgentOption& Option)
{
	if (Option.Source == EOptionSource::GatewayModel) FChatModelRegistry::Get().SetSelectedModel(Option.Current);
	if (UACPSettings* Settings = UACPSettings::Get())
	{
		if (Option.IsModel()) Settings->SaveModelForAgent(AgentName, Option.Current);
		else if (Option.IsMode()) Settings->SaveModeForAgent(AgentName, Option.Current);
		else if (Option.IsReasoning()) Settings->SaveReasoningForAgent(AgentName, Option.Current);
	}
}

FString ModelLabel(const FString& ModelId, const TArray<FACPModelInfo>& LiveModels, const TArray<FChatModelInfo>& RegistryModels)
{
	if (ModelId.IsEmpty()) return FString();
	const FACPModelInfo* Live = LiveModels.FindByPredicate([&](const FACPModelInfo& M) { return M.ModelId == ModelId; });
	if (Live && !Live->Name.IsEmpty()) return Live->Name;
	// Gateway chats record the prefixed id ("<provider>:<model>"); a bare id
	// could name a different model under another provider, so never match it.
	const FChatModelInfo* Known = RegistryModels.FindByPredicate([&](const FChatModelInfo& M) { return M.GetPrefixedId() == ModelId; });
	if (Known && !Known->DisplayName.IsEmpty()) return Known->DisplayName;
	return ModelId;
}

FText SessionSourceLabel(const FString& AgentName, const FString& Model)
{
	if (AgentName.IsEmpty()) return Model.IsEmpty() ? FText::GetEmpty() : FText::FromString(Model);
	if (Model.IsEmpty()) return FText::FromString(AgentName);
	return FText::Format(LOCTEXT("SessionSource", "{0} · {1}"), FText::FromString(AgentName), FText::FromString(Model));
}
}

#undef LOCTEXT_NAMESPACE

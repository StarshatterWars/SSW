// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Tools/UEToolsetsBridgeTool.h"

#include "ACPSettings.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tools/UEToolsetsBridgePolicy.h"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

#ifndef WITH_UE_TOOLSET_REGISTRY
#define WITH_UE_TOOLSET_REGISTRY 0
#endif

namespace
{
	FString JsonObjectToString(const TSharedRef<FJsonObject>& Object)
	{
		FString Output;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Output);
		FJsonSerializer::Serialize(Object, Writer);
		return Output;
	}

	bool TrySerializeObjectField(
		const TSharedPtr<FJsonObject>& Args,
		const FString& FieldName,
		FString& OutJson)
	{
		if (!Args.IsValid() || !Args->HasTypedField<EJson::Object>(FieldName))
		{
			return false;
		}
		const TSharedPtr<FJsonObject> Object = Args->GetObjectField(FieldName);
		if (!Object.IsValid())
		{
			return false;
		}
		OutJson = JsonObjectToString(Object.ToSharedRef());
		return true;
	}

	bool IsJsonObjectString(const FString& Json)
	{
		TSharedPtr<FJsonObject> Parsed;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		return FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid();
	}

	TSharedPtr<FJsonObject> MakeStringProperty(const FString& Description)
	{
		TSharedPtr<FJsonObject> Prop = MakeShared<FJsonObject>();
		Prop->SetStringField(TEXT("type"), TEXT("string"));
		Prop->SetStringField(TEXT("description"), Description);
		return Prop;
	}

	FToolResult MakeUnavailableResult(const FString& Detail = FString())
	{
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetBoolField(TEXT("available"), false);
		Root->SetStringField(
			TEXT("error"),
			Detail.IsEmpty()
				? TEXT("UE ToolsetRegistry is not available in this engine build or is not enabled.")
				: Detail);
		return FToolResult::Fail(JsonObjectToString(Root));
	}

#if WITH_UE_TOOLSET_REGISTRY
	const TCHAR* RegistryClassPath = TEXT("/Script/ToolsetRegistry.ToolsetRegistry");
	const FName ReturnValueName(TEXT("ReturnValue"));

	struct FBridgeDescriptor
	{
		FString ToolsetName;
		FString ToolName;

		FString GetFullName() const
		{
			return ToolsetName + TEXT(".") + ToolName;
		}
	};

	struct FBridgeCallState
	{
		FGuid HandleId;
		FString Action;
		FString ToolsetName;
		FString ToolName;
		FNeoStackToolBase::FResultCallback OnComplete;
		TStrongObjectPtr<UObject> AsyncResult;
		FTSTicker::FDelegateHandle PollTicker;
		double DeadlineSeconds = 0.0;
		bool bCallerCompleted = false;
		bool bOwnsExecutionGuard = false;
	};

	TMap<FGuid, TSharedPtr<FBridgeCallState>> GActiveBridgeCalls;

	UClass* ResolveRegistryClass(FString& OutError)
	{
		UClass* RegistryClass = FindObject<UClass>(nullptr, RegistryClassPath);
		if (!RegistryClass)
		{
			// Load by name only. NeoStack intentionally has no link-time dependency
			// on Epic's NoRedist ToolsetRegistry module.
			FModuleManager::Get().LoadModule(TEXT("ToolsetRegistry"));
			RegistryClass = LoadObject<UClass>(nullptr, RegistryClassPath);
		}
		if (!RegistryClass)
		{
			OutError = TEXT(
				"UE ToolsetRegistry is unavailable. Enable the experimental ToolsetRegistry plugin and restart the editor.");
		}
		return RegistryClass;
	}

	bool SetStringParameter(
		UFunction* Function,
		void* Params,
		const FName Name,
		const FString& Value,
		FString& OutError)
	{
		FStrProperty* Property = CastField<FStrProperty>(Function->FindPropertyByName(Name));
		if (!Property)
		{
			OutError = FString::Printf(
				TEXT("UE ToolsetRegistry reflection contract changed: missing string parameter '%s'."),
				*Name.ToString());
			return false;
		}
		Property->SetPropertyValue_InContainer(Params, Value);
		return true;
	}

	bool InvokeRegistryAvailability(UClass* RegistryClass, bool& bOutAvailable, FString& OutError)
	{
		UFunction* Function = RegistryClass
			? RegistryClass->FindFunctionByName(TEXT("IsAvailable"))
			: nullptr;
		if (!Function)
		{
			OutError = TEXT("UE ToolsetRegistry reflection contract changed: IsAvailable was not found.");
			return false;
		}

		FStructOnScope Params(Function);
		RegistryClass->GetDefaultObject()->ProcessEvent(Function, Params.GetStructMemory());
		FBoolProperty* ReturnProperty =
			CastField<FBoolProperty>(Function->FindPropertyByName(ReturnValueName));
		if (!ReturnProperty)
		{
			OutError = TEXT("UE ToolsetRegistry reflection contract changed: IsAvailable has no bool return value.");
			return false;
		}
		bOutAvailable = ReturnProperty->GetPropertyValue_InContainer(Params.GetStructMemory());
		return true;
	}

	bool InvokeRegistryStringFunction(
		UClass* RegistryClass,
		const FName FunctionName,
		FString& OutValue,
		FString& OutError)
	{
		UFunction* Function = RegistryClass
			? RegistryClass->FindFunctionByName(FunctionName)
			: nullptr;
		if (!Function)
		{
			OutError = FString::Printf(
				TEXT("UE ToolsetRegistry reflection contract changed: %s was not found."),
				*FunctionName.ToString());
			return false;
		}

		FStructOnScope Params(Function);
		RegistryClass->GetDefaultObject()->ProcessEvent(Function, Params.GetStructMemory());
		FStrProperty* ReturnProperty =
			CastField<FStrProperty>(Function->FindPropertyByName(ReturnValueName));
		if (!ReturnProperty)
		{
			OutError = FString::Printf(
				TEXT("UE ToolsetRegistry reflection contract changed: %s has no string return value."),
				*FunctionName.ToString());
			return false;
		}
		OutValue = ReturnProperty->GetPropertyValue_InContainer(Params.GetStructMemory());
		return true;
	}

	UObject* InvokeRegistryExecute(
		UClass* RegistryClass,
		const FBridgeDescriptor& Descriptor,
		const FString& ArgumentsJson,
		FString& OutError)
	{
		UFunction* Function = RegistryClass
			? RegistryClass->FindFunctionByName(TEXT("ExecuteTool"))
			: nullptr;
		if (!Function)
		{
			OutError = TEXT("UE ToolsetRegistry reflection contract changed: ExecuteTool was not found.");
			return nullptr;
		}

		FStructOnScope Params(Function);
		void* Memory = Params.GetStructMemory();
		if (!SetStringParameter(Function, Memory, TEXT("ToolsetName"), Descriptor.ToolsetName, OutError)
			|| !SetStringParameter(Function, Memory, TEXT("ToolName"), Descriptor.ToolName, OutError)
			|| !SetStringParameter(Function, Memory, TEXT("JsonInput"), ArgumentsJson, OutError))
		{
			return nullptr;
		}

		RegistryClass->GetDefaultObject()->ProcessEvent(Function, Memory);
		FObjectPropertyBase* ReturnProperty =
			CastField<FObjectPropertyBase>(Function->FindPropertyByName(ReturnValueName));
		if (!ReturnProperty)
		{
			OutError = TEXT("UE ToolsetRegistry reflection contract changed: ExecuteTool has no object return value.");
			return nullptr;
		}
		UObject* Result = ReturnProperty->GetObjectPropertyValue_InContainer(Memory);
		if (!Result)
		{
			OutError = TEXT("UE ToolsetRegistry ExecuteTool returned no async result.");
		}
		return Result;
	}

	bool TryReadAsyncResult(
		UObject* AsyncResult,
		bool& bOutComplete,
		FString& OutValue,
		FString& OutError)
	{
		bOutComplete = false;
		if (!AsyncResult)
		{
			OutError = TEXT("UE ToolsetRegistry async result was released unexpectedly.");
			bOutComplete = true;
			return false;
		}

		FBoolProperty* CompleteProperty =
			FindFProperty<FBoolProperty>(AsyncResult->GetClass(), TEXT("bIsComplete"));
		FStrProperty* ErrorProperty =
			FindFProperty<FStrProperty>(AsyncResult->GetClass(), TEXT("Error"));
		if (!CompleteProperty || !ErrorProperty)
		{
			OutError = TEXT(
				"UE ToolsetRegistry reflection contract changed: async completion properties were not found.");
			bOutComplete = true;
			return false;
		}

		bOutComplete = CompleteProperty->GetPropertyValue_InContainer(AsyncResult);
		if (!bOutComplete)
		{
			return true;
		}

		OutError = ErrorProperty->GetPropertyValue_InContainer(AsyncResult);
		if (!OutError.IsEmpty())
		{
			return false;
		}

		UFunction* GetValueFunction = AsyncResult->FindFunction(TEXT("GetValueAsJsonString"));
		if (!GetValueFunction)
		{
			OutError = TEXT(
				"UE ToolsetRegistry reflection contract changed: GetValueAsJsonString was not found.");
			return false;
		}
		FStructOnScope Params(GetValueFunction);
		AsyncResult->ProcessEvent(GetValueFunction, Params.GetStructMemory());
		FStrProperty* ReturnProperty =
			CastField<FStrProperty>(GetValueFunction->FindPropertyByName(ReturnValueName));
		if (!ReturnProperty)
		{
			OutError = TEXT(
				"UE ToolsetRegistry reflection contract changed: GetValueAsJsonString has no string return value.");
			return false;
		}
		OutValue = ReturnProperty->GetPropertyValue_InContainer(Params.GetStructMemory());
		return true;
	}

	void CompleteCaller(TSharedPtr<FBridgeCallState> State, const FToolResult& Result)
	{
		check(IsInGameThread());
		if (!State.IsValid() || State->bCallerCompleted)
		{
			return;
		}
		State->bCallerCompleted = true;
		if (State->PollTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(State->PollTicker);
			State->PollTicker.Reset();
		}
		GActiveBridgeCalls.Remove(State->HandleId);
		State->AsyncResult.Reset();
		if (State->bOwnsExecutionGuard)
		{
			State->bOwnsExecutionGuard = false;
			UE::NeoStack::ToolsetsBridge::ReleaseExecutionGuard();
		}
		State->OnComplete(Result);
	}

	TValueOrError<FBridgeDescriptor, FString> MakeToolDescriptor(
		FString ToolsetName,
		FString ToolName)
	{
		ToolsetName.TrimStartAndEndInline();
		ToolName.TrimStartAndEndInline();
		if (ToolName.IsEmpty())
		{
			return MakeError(FString(TEXT("'tool_name' is required for action 'call'.")));
		}

		if (ToolsetName.IsEmpty())
		{
			int32 LastDotIndex = INDEX_NONE;
			if (!ToolName.FindLastChar(TEXT('.'), LastDotIndex)
				|| LastDotIndex <= 0
				|| LastDotIndex >= ToolName.Len() - 1)
			{
				return MakeError(FString(
					TEXT("'toolset_name' is required unless 'tool_name' is fully qualified.")));
			}
			ToolsetName = ToolName.Left(LastDotIndex);
			ToolName.RightChopInline(LastDotIndex + 1);
		}
		else
		{
			const FString Prefix = ToolsetName + TEXT(".");
			if (ToolName.StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				ToolName.RightChopInline(Prefix.Len());
			}
		}

		FBridgeDescriptor Descriptor;
		Descriptor.ToolsetName = MoveTemp(ToolsetName);
		Descriptor.ToolName = MoveTemp(ToolName);
		return MakeValue(MoveTemp(Descriptor));
	}

	bool IsAllowedByNeoStack(const FString& FullName, FString& OutReason)
	{
		const UACPSettings* Settings = GetDefault<UACPSettings>();
		if (!Settings)
		{
			OutReason = TEXT("NeoStack settings are unavailable; UE tool execution is denied.");
			return false;
		}
		return UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(
			FullName,
			Settings->UEToolsetAllowedCalls,
			Settings->UEToolsetBlockedCalls,
			&OutReason);
	}

	bool GetSchemaArray(
		TArray<TSharedPtr<FJsonValue>>& OutSchemas,
		FString& OutSchemasJson,
		FString& OutError)
	{
		UClass* RegistryClass = ResolveRegistryClass(OutError);
		if (!RegistryClass)
		{
			return false;
		}
		bool bAvailable = false;
		if (!InvokeRegistryAvailability(RegistryClass, bAvailable, OutError))
		{
			return false;
		}
		if (!bAvailable)
		{
			OutError = TEXT("UE ToolsetRegistry reports that it is unavailable in the current editor context.");
			return false;
		}
		if (!InvokeRegistryStringFunction(
			RegistryClass,
			TEXT("GetAllToolsetJsonSchemas"),
			OutSchemasJson,
			OutError))
		{
			return false;
		}

		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(OutSchemasJson);
		if (!FJsonSerializer::Deserialize(Reader, OutSchemas))
		{
			OutError = TEXT("UE ToolsetRegistry returned malformed schema JSON.");
			return false;
		}
		return true;
	}

	FString GetLocalToolName(const FString& ToolsetName, const FString& FullToolName)
	{
		const FString Prefix = ToolsetName + TEXT(".");
		return FullToolName.StartsWith(Prefix, ESearchCase::CaseSensitive)
			? FullToolName.RightChop(Prefix.Len())
			: FullToolName;
	}

	TSharedPtr<FJsonObject> MakeToolSummary(
		const FString& ToolsetName,
		const TSharedPtr<FJsonObject>& ToolSchema)
	{
		if (!ToolSchema.IsValid())
		{
			return nullptr;
		}
		FString FullName;
		if (!ToolSchema->TryGetStringField(TEXT("name"), FullName) || FullName.IsEmpty())
		{
			return nullptr;
		}

		FString PolicyReason;
		TSharedPtr<FJsonObject> Tool = MakeShared<FJsonObject>();
		Tool->SetStringField(TEXT("name"), GetLocalToolName(ToolsetName, FullName));
		Tool->SetStringField(TEXT("full_name"), FullName);
		Tool->SetBoolField(TEXT("enabled"), true);
		Tool->SetBoolField(TEXT("execution_allowed"), IsAllowedByNeoStack(FullName, PolicyReason));
		if (!PolicyReason.IsEmpty())
		{
			Tool->SetStringField(TEXT("policy_reason"), PolicyReason);
		}
		return Tool;
	}

	FToolResult MakeToolsetListResult()
	{
		TArray<TSharedPtr<FJsonValue>> Schemas;
		FString SchemasJson;
		FString Error;
		if (!GetSchemaArray(Schemas, SchemasJson, Error))
		{
			return MakeUnavailableResult(Error);
		}

		TArray<TSharedPtr<FJsonValue>> ToolsetsJson;
		for (const TSharedPtr<FJsonValue>& SchemaValue : Schemas)
		{
			const TSharedPtr<FJsonObject> Schema =
				SchemaValue.IsValid() && SchemaValue->Type == EJson::Object
				? SchemaValue->AsObject()
				: nullptr;
			if (!Schema.IsValid())
			{
				continue;
			}

			FString Name;
			if (!Schema->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty())
			{
				continue;
			}
			TSharedPtr<FJsonObject> Toolset = MakeShared<FJsonObject>();
			Toolset->SetStringField(TEXT("name"), Name);
			Toolset->SetStringField(TEXT("version"), Schema->GetStringField(TEXT("version")));
			Toolset->SetStringField(TEXT("description"), Schema->GetStringField(TEXT("description")));
			Toolset->SetBoolField(TEXT("enabled"), true);

			TArray<TSharedPtr<FJsonValue>> Tools;
			const TArray<TSharedPtr<FJsonValue>>* SchemaTools = nullptr;
			if (Schema->TryGetArrayField(TEXT("tools"), SchemaTools) && SchemaTools)
			{
				for (const TSharedPtr<FJsonValue>& ToolValue : *SchemaTools)
				{
					const TSharedPtr<FJsonObject> Tool =
						MakeToolSummary(
							Name,
							ToolValue.IsValid() && ToolValue->Type == EJson::Object
								? ToolValue->AsObject()
								: nullptr);
					if (Tool.IsValid())
					{
						Tools.Add(MakeShared<FJsonValueObject>(Tool));
					}
				}
			}
			Toolset->SetArrayField(TEXT("tools"), MoveTemp(Tools));
			ToolsetsJson.Add(MakeShared<FJsonValueObject>(Toolset));
		}

		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetBoolField(TEXT("available"), true);
		Root->SetStringField(TEXT("execution_policy"), TEXT("curated_allow_list"));
		Root->SetArrayField(TEXT("toolsets"), MoveTemp(ToolsetsJson));
		return FToolResult::Ok(JsonObjectToString(Root));
	}

	FToolResult MakeToolsetDescribeResult(const FString& ToolsetName)
	{
		if (ToolsetName.IsEmpty())
		{
			return FToolResult::Fail(TEXT("'toolset_name' is required for action 'describe'."));
		}

		TArray<TSharedPtr<FJsonValue>> Schemas;
		FString SchemasJson;
		FString Error;
		if (!GetSchemaArray(Schemas, SchemasJson, Error))
		{
			return MakeUnavailableResult(Error);
		}

		for (const TSharedPtr<FJsonValue>& SchemaValue : Schemas)
		{
			const TSharedPtr<FJsonObject> Schema =
				SchemaValue.IsValid() && SchemaValue->Type == EJson::Object
				? SchemaValue->AsObject()
				: nullptr;
			FString Name;
			if (!Schema.IsValid()
				|| !Schema->TryGetStringField(TEXT("name"), Name)
				|| !Name.Equals(ToolsetName, ESearchCase::IgnoreCase))
			{
				continue;
			}

			TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetBoolField(TEXT("available"), true);
			Root->SetStringField(TEXT("name"), Name);
			Root->SetStringField(TEXT("version"), Schema->GetStringField(TEXT("version")));
			Root->SetStringField(TEXT("description"), Schema->GetStringField(TEXT("description")));
			Root->SetBoolField(TEXT("enabled"), true);
			Root->SetObjectField(TEXT("schema"), Schema);
			FString SchemaJson;
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&SchemaJson);
			FJsonSerializer::Serialize(Schema.ToSharedRef(), Writer);
			Root->SetStringField(TEXT("schema_json"), SchemaJson);

			TArray<TSharedPtr<FJsonValue>> Tools;
			const TArray<TSharedPtr<FJsonValue>>* SchemaTools = nullptr;
			if (Schema->TryGetArrayField(TEXT("tools"), SchemaTools) && SchemaTools)
			{
				for (const TSharedPtr<FJsonValue>& ToolValue : *SchemaTools)
				{
					const TSharedPtr<FJsonObject> Tool =
						MakeToolSummary(
							Name,
							ToolValue.IsValid() && ToolValue->Type == EJson::Object
								? ToolValue->AsObject()
								: nullptr);
					if (Tool.IsValid())
					{
						Tools.Add(MakeShared<FJsonValueObject>(Tool));
					}
				}
			}
			Root->SetArrayField(TEXT("tools"), MoveTemp(Tools));
			return FToolResult::Ok(JsonObjectToString(Root));
		}

		return FToolResult::Fail(
			FString::Printf(TEXT("Toolset '%s' was not found or is disabled."), *ToolsetName));
	}

	FToolResult MakeToolsetSchemasResult()
	{
		TArray<TSharedPtr<FJsonValue>> Schemas;
		FString SchemasJson;
		FString Error;
		if (!GetSchemaArray(Schemas, SchemasJson, Error))
		{
			return MakeUnavailableResult(Error);
		}

		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetBoolField(TEXT("available"), true);
		Root->SetArrayField(TEXT("schemas"), Schemas);
		Root->SetStringField(TEXT("schemas_json"), SchemasJson);
		return FToolResult::Ok(JsonObjectToString(Root));
	}

	FToolResult MakeCallSuccess(const TSharedPtr<FBridgeCallState>& State, const FString& RawResult)
	{
		FString ResultJson = RawResult;
		TSharedPtr<FJsonValue> Parsed =
			UE::NeoStack::ToolsetsBridge::ParseJsonValueOrString(ResultJson);
		// UToolCallAsyncResultString::GetValueAsJsonString serializes its FString
		// value, while that FString is itself the ToolsetRegistry JSON payload.
		// Some reflected return paths add two string layers, so peel strings only
		// while each layer remains valid JSON and cap the depth defensively.
		for (int32 Layer = 0;
			Layer < 4 && Parsed.IsValid() && Parsed->Type == EJson::String;
			++Layer)
		{
			FString InnerJson;
			if (Parsed->TryGetString(InnerJson))
			{
				if (InnerJson == ResultJson)
				{
					break;
				}
				ResultJson = MoveTemp(InnerJson);
				Parsed = UE::NeoStack::ToolsetsBridge::ParseJsonValueOrString(ResultJson);
			}
		}
		// Reflected UFunction calls conventionally wrap their sole return value
		// as {"returnValue": ...}. Expose that value directly while retaining
		// result_json for transport-level compatibility.
		if (Parsed.IsValid() && Parsed->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> ParsedObject = Parsed->AsObject();
			if (ParsedObject.IsValid() && ParsedObject->Values.Num() == 1)
			{
				if (const TSharedPtr<FJsonValue>* ReturnValue =
					ParsedObject->Values.Find(TEXT("returnValue")))
				{
					Parsed = *ReturnValue;
				}
			}
		}
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetBoolField(TEXT("available"), true);
		Root->SetStringField(TEXT("action"), State->Action);
		Root->SetStringField(TEXT("toolset_name"), State->ToolsetName);
		Root->SetStringField(TEXT("tool_name"), State->ToolName);
		Root->SetField(TEXT("result"), Parsed);
		Root->SetStringField(TEXT("result_json"), ResultJson);

		if (State->Action.Equals(TEXT("skill_list"), ESearchCase::IgnoreCase)
			&& Parsed.IsValid()
			&& Parsed->Type == EJson::Object)
		{
			TArray<TSharedPtr<FJsonValue>> Skills;
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Parsed->AsObject()->Values)
			{
				TSharedPtr<FJsonObject> Skill = MakeShared<FJsonObject>();
				Skill->SetStringField(TEXT("path"), Pair.Key);
				FString Description;
				if (Pair.Value.IsValid() && Pair.Value->TryGetString(Description))
				{
					Skill->SetStringField(TEXT("description"), Description);
				}
				Skills.Add(MakeShared<FJsonValueObject>(Skill));
			}
			Root->SetBoolField(TEXT("read_only"), true);
			Root->SetStringField(TEXT("source"), TEXT("UE UAgentSkill assets"));
			Root->SetArrayField(TEXT("skills"), MoveTemp(Skills));
		}
		else if (State->Action.Equals(TEXT("skill_details"), ESearchCase::IgnoreCase)
			&& Parsed.IsValid()
			&& Parsed->Type == EJson::Object)
		{
			TArray<TSharedPtr<FJsonValue>> Skills;
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Parsed->AsObject()->Values)
			{
				TSharedPtr<FJsonObject> Skill = MakeShared<FJsonObject>();
				Skill->SetStringField(TEXT("path"), Pair.Key);
				Skill->SetField(TEXT("details"), Pair.Value);
				if (Pair.Value.IsValid() && Pair.Value->Type == EJson::Object)
				{
					FString Instructions;
					if (Pair.Value->AsObject()->TryGetStringField(TEXT("instructions"), Instructions)
						|| Pair.Value->AsObject()->TryGetStringField(TEXT("Instructions"), Instructions))
					{
						Skill->SetStringField(TEXT("instructions"), Instructions);
					}
				}
				Skills.Add(MakeShared<FJsonValueObject>(Skill));
			}
			Root->SetBoolField(TEXT("read_only"), true);
			Root->SetStringField(TEXT("source"), TEXT("UE UAgentSkill assets"));
			Root->SetArrayField(TEXT("skills"), MoveTemp(Skills));
		}

		return FToolResult::Ok(JsonObjectToString(Root));
	}

	FString MakeSkillDetailsArguments(const TSharedPtr<FJsonObject>& Args, FString& OutError)
	{
		TArray<FString> Paths;
		FString SinglePath;
		if (Args->TryGetStringField(TEXT("skill_path"), SinglePath) && !SinglePath.IsEmpty())
		{
			Paths.Add(SinglePath);
		}
		if (Args->HasTypedField<EJson::Array>(TEXT("skill_paths")))
		{
			for (const TSharedPtr<FJsonValue>& Value : Args->GetArrayField(TEXT("skill_paths")))
			{
				FString Path;
				if (Value.IsValid() && Value->TryGetString(Path) && !Path.IsEmpty())
				{
					Paths.AddUnique(Path);
				}
			}
		}
		if (Paths.IsEmpty())
		{
			OutError = TEXT("'skill_path' or 'skill_paths' is required for action 'skill_details'.");
			return FString();
		}

		TArray<TSharedPtr<FJsonValue>> PathValues;
		for (const FString& Path : Paths)
		{
			PathValues.Add(MakeShared<FJsonValueString>(Path));
		}
		TSharedRef<FJsonObject> Input = MakeShared<FJsonObject>();
		Input->SetArrayField(TEXT("SkillPaths"), MoveTemp(PathValues));
		return JsonObjectToString(Input);
	}
#endif
}

FString FUEToolsetsBridgeTool::GetName() const
{
	return TEXT("ue_toolsets");
}

FString FUEToolsetsBridgeTool::GetDescription() const
{
	return TEXT(
		"UE 5.8 ToolsetRegistry bridge. list/describe/schemas and skill_list/skill_details are read-only. "
		"call is async, confirmation-required, and restricted by NeoStack's curated allow/block policy. "
		"NeoStack uses runtime reflection so the Fab package does not redistribute or link Epic's NoRedist module. "
		"Timeout or cancellation stops waiting but cannot cancel underlying UE work.");
}

TSharedPtr<FJsonObject> FUEToolsetsBridgeTool::GetInputSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();

	TSharedPtr<FJsonObject> ActionProp = MakeShared<FJsonObject>();
	ActionProp->SetStringField(TEXT("type"), TEXT("string"));
	ActionProp->SetStringField(TEXT("description"), TEXT("Discovery, read-only AgentSkill access, or curated execution."));
	TArray<TSharedPtr<FJsonValue>> ActionEnum;
	for (const TCHAR* Action : {
		TEXT("list"),
		TEXT("describe"),
		TEXT("schemas"),
		TEXT("call"),
		TEXT("skill_list"),
		TEXT("skill_details") })
	{
		ActionEnum.Add(MakeShared<FJsonValueString>(Action));
	}
	ActionProp->SetArrayField(TEXT("enum"), MoveTemp(ActionEnum));
	Props->SetObjectField(TEXT("action"), ActionProp);
	Props->SetObjectField(TEXT("toolset_name"), MakeStringProperty(TEXT("Toolset name for describe and call.")));
	Props->SetObjectField(TEXT("tool_name"), MakeStringProperty(TEXT("Tool name for call; may be fully qualified.")));
	Props->SetObjectField(TEXT("skill_path"), MakeStringProperty(TEXT("One UAgentSkill class path for skill_details.")));

	TSharedPtr<FJsonObject> SkillPathsProp = MakeShared<FJsonObject>();
	SkillPathsProp->SetStringField(TEXT("type"), TEXT("array"));
	SkillPathsProp->SetObjectField(TEXT("items"), MakeStringProperty(TEXT("UAgentSkill class path.")));
	Props->SetObjectField(TEXT("skill_paths"), SkillPathsProp);

	TSharedPtr<FJsonObject> ArgumentsProp = MakeShared<FJsonObject>();
	ArgumentsProp->SetStringField(TEXT("type"), TEXT("object"));
	ArgumentsProp->SetStringField(TEXT("description"), TEXT("JSON object passed to a curated UE tool call."));
	Props->SetObjectField(TEXT("arguments"), ArgumentsProp);
	Props->SetObjectField(TEXT("arguments_json"), MakeStringProperty(
		TEXT("Compatibility input: raw JSON object string. Takes precedence over arguments.")));

	Schema->SetObjectField(TEXT("properties"), Props);
	TArray<TSharedPtr<FJsonValue>> Required;
	Required.Add(MakeShared<FJsonValueString>(TEXT("action")));
	Schema->SetArrayField(TEXT("required"), Required);
	return Schema;
}

void FUEToolsetsBridgeTool::Execute(
	const TSharedPtr<FJsonObject>& Args,
	const FResultCallback& OnComplete)
{
	ExecuteWithHandle(FGuid::NewGuid(), Args, OnComplete);
}

void FUEToolsetsBridgeTool::ExecuteWithHandle(
	const FGuid& HandleId,
	const TSharedPtr<FJsonObject>& Args,
	const FResultCallback& OnComplete)
{
	if (!Args.IsValid())
	{
		OnComplete(FToolResult::Fail(TEXT("Invalid arguments.")));
		return;
	}

	FString Action;
	if (!Args->TryGetStringField(TEXT("action"), Action) || Action.IsEmpty())
	{
		OnComplete(FToolResult::Fail(TEXT("'action' is required.")));
		return;
	}

#if WITH_UE_TOOLSET_REGISTRY
	if (Action.Equals(TEXT("list"), ESearchCase::IgnoreCase))
	{
		OnComplete(MakeToolsetListResult());
		return;
	}
	if (Action.Equals(TEXT("describe"), ESearchCase::IgnoreCase))
	{
		FString ToolsetName;
		Args->TryGetStringField(TEXT("toolset_name"), ToolsetName);
		OnComplete(MakeToolsetDescribeResult(ToolsetName));
		return;
	}
	if (Action.Equals(TEXT("schemas"), ESearchCase::IgnoreCase))
	{
		OnComplete(MakeToolsetSchemasResult());
		return;
	}

	FString ToolsetName;
	FString ToolName;
	FString ArgumentsJson;
	if (Action.Equals(TEXT("skill_list"), ESearchCase::IgnoreCase))
	{
		ToolsetName = TEXT("ToolsetRegistry.AgentSkillToolset");
		ToolName = TEXT("ListSkills");
		ArgumentsJson = TEXT("{}");
	}
	else if (Action.Equals(TEXT("skill_details"), ESearchCase::IgnoreCase))
	{
		ToolsetName = TEXT("ToolsetRegistry.AgentSkillToolset");
		ToolName = TEXT("GetSkills");
		FString Error;
		ArgumentsJson = MakeSkillDetailsArguments(Args, Error);
		if (!Error.IsEmpty())
		{
			OnComplete(FToolResult::Fail(Error));
			return;
		}
	}
	else if (Action.Equals(TEXT("call"), ESearchCase::IgnoreCase))
	{
		Args->TryGetStringField(TEXT("toolset_name"), ToolsetName);
		Args->TryGetStringField(TEXT("tool_name"), ToolName);
		if (!Args->TryGetStringField(TEXT("arguments_json"), ArgumentsJson) || ArgumentsJson.IsEmpty())
		{
			if (!TrySerializeObjectField(Args, TEXT("arguments"), ArgumentsJson))
			{
				ArgumentsJson = TEXT("{}");
			}
		}
		else if (!IsJsonObjectString(ArgumentsJson))
		{
			OnComplete(FToolResult::Fail(TEXT("'arguments_json' must be a valid JSON object string.")));
			return;
		}
	}
	else
	{
		OnComplete(FToolResult::Fail(
			FString::Printf(TEXT("Unknown ue_toolsets action: %s"), *Action)));
		return;
	}

	TValueOrError<FBridgeDescriptor, FString> DescriptorResult =
		MakeToolDescriptor(ToolsetName, ToolName);
	if (DescriptorResult.HasError())
	{
		OnComplete(FToolResult::Fail(DescriptorResult.GetError()));
		return;
	}
	const FBridgeDescriptor Descriptor = DescriptorResult.GetValue();
	const FString FullName = Descriptor.GetFullName();
	FString PolicyReason;
	if (!IsAllowedByNeoStack(FullName, PolicyReason))
	{
		OnComplete(FToolResult::Fail(PolicyReason));
		return;
	}
	if (!UE::NeoStack::ToolsetsBridge::TryAcquireExecutionGuard())
	{
		OnComplete(FToolResult::Fail(
			TEXT("A recursive ue_toolsets dispatch was blocked by NeoStack.")));
		return;
	}

	FString ReflectionError;
	UClass* RegistryClass = ResolveRegistryClass(ReflectionError);
	UObject* AsyncResult = RegistryClass
		? InvokeRegistryExecute(RegistryClass, Descriptor, ArgumentsJson, ReflectionError)
		: nullptr;
	if (!AsyncResult)
	{
		UE::NeoStack::ToolsetsBridge::ReleaseExecutionGuard();
		OnComplete(MakeUnavailableResult(ReflectionError));
		return;
	}

	const UACPSettings* Settings = GetDefault<UACPSettings>();
	const float TimeoutSeconds = FMath::Clamp(
		Settings ? Settings->UEToolsetCallTimeoutSeconds : 30.0f,
		1.0f,
		300.0f);

	TSharedPtr<FBridgeCallState> State = MakeShared<FBridgeCallState>();
	State->HandleId = HandleId.IsValid() ? HandleId : FGuid::NewGuid();
	State->Action = Action;
	State->ToolsetName = Descriptor.ToolsetName;
	State->ToolName = Descriptor.ToolName;
	State->OnComplete = OnComplete;
	State->AsyncResult.Reset(AsyncResult);
	State->DeadlineSeconds = FPlatformTime::Seconds() + TimeoutSeconds;
	State->bOwnsExecutionGuard = true;
	GActiveBridgeCalls.Add(State->HandleId, State);

	// Deliberately no FScopedTransaction here. Toolset execution may finish on
	// a later frame; spanning that boundary would capture unrelated user edits
	// and falsely promise rollback.
	State->PollTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([State](float) -> bool
		{
			bool bComplete = false;
			FString Value;
			FString Error;
			const bool bSuccess =
				TryReadAsyncResult(State->AsyncResult.Get(), bComplete, Value, Error);
			if (bComplete)
			{
				CompleteCaller(
					State,
					bSuccess
						? MakeCallSuccess(State, Value)
						: FToolResult::Fail(Error));
				return false;
			}
			if (FPlatformTime::Seconds() >= State->DeadlineSeconds)
			{
				CompleteCaller(State, FToolResult::Fail(
					TEXT("UE ToolsetRegistry call timed out. NeoStack stopped waiting; underlying UE work may still complete.")));
				return false;
			}
			return true;
		}));
#else
	OnComplete(MakeUnavailableResult());
#endif
}

void FUEToolsetsBridgeTool::CancelHandle(const FGuid& HandleId)
{
#if WITH_UE_TOOLSET_REGISTRY
	if (const TSharedPtr<FBridgeCallState>* State = GActiveBridgeCalls.Find(HandleId))
	{
		// This cancels NeoStack's wait only. UE 5.8 exposes no cancellation API
		// for the reflected async result.
		CompleteCaller(*State, FToolResult::Cancelled());
	}
#endif
}

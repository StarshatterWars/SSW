// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#include "EpicMCPCommon.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "IModelContextProtocolModule.h"
#include "Misc/EngineVersion.h"
#include "ModelContextProtocolSession.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tools/NeoStackToolBase.h"

DEFINE_LOG_CATEGORY(LogNSAIEpicMCP);

namespace NSAIEpicMCP
{
	IModelContextProtocolModule* GetEpicModule()
	{
		// IModelContextProtocolModule::Get() is GetModulePtr on "ModelContextProtocol"
		// (Private/ModelContextProtocolModule.cpp:71-74); it never loads the module.
		return IModelContextProtocolModule::Get();
	}

	bool IsEpicMetaToolName(const FString& ToolName)
	{
		return ToolName.Equals(ListToolsetsName, ESearchCase::IgnoreCase)
			|| ToolName.Equals(DescribeToolsetName, ESearchCase::IgnoreCase)
			|| ToolName.Equals(CallToolName, ESearchCase::IgnoreCase);
	}

	FString SerializeJson(const TSharedRef<FJsonObject>& Object, bool bPretty)
	{
		FString Out;
		if (bPretty)
		{
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
			FJsonSerializer::Serialize(Object, Writer);
		}
		else
		{
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
			FJsonSerializer::Serialize(Object, Writer);
		}
		return Out;
	}

	FString SerializeJsonValue(const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return TEXT("null");
		}
		switch (Value->Type)
		{
		case EJson::Object:
			return SerializeJson(Value->AsObject().ToSharedRef());
		case EJson::Array:
		{
			FString Out;
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
			FJsonSerializer::Serialize(Value->AsArray(), Writer);
			return Out;
		}
		case EJson::String:
			return Value->AsString();
		case EJson::Number:
			return FString::SanitizeFloat(Value->AsNumber());
		case EJson::Boolean:
			return Value->AsBool() ? TEXT("true") : TEXT("false");
		default:
			return TEXT("null");
		}
	}

	TSharedPtr<FJsonValue> ParseJsonValue(const FString& Text)
	{
		TSharedPtr<FJsonValue> Parsed;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid())
		{
			return Parsed;
		}
		return nullptr;
	}

	TSharedRef<FJsonObject> MakeErrorObject(const FString& Error)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetBoolField(TEXT("ok"), false);
		Object->SetStringField(TEXT("error"), Error);
		return Object;
	}

	TSharedRef<FJsonObject> MakeOkObject()
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetBoolField(TEXT("ok"), true);
		return Object;
	}

	FString EngineVersionString()
	{
		return FEngineVersion::Current().ToString(EVersionComponent::Patch);
	}

	FString RequestIdKey(const FModelContextProtocolToolRequestId& RequestId)
	{
		if (!RequestId.RequestId.IsValid())
		{
			return TEXT("<none>");
		}
		// Type-prefixed so the number 1 and the string "1" never collide.
		switch (RequestId.RequestId->Type)
		{
		case EJson::Number:
			return FString::Printf(TEXT("n:%s"), *FString::SanitizeFloat(RequestId.RequestId->AsNumber()));
		case EJson::String:
			return FString::Printf(TEXT("s:%s"), *RequestId.RequestId->AsString());
		default:
			return FString::Printf(TEXT("v:%s"), *SerializeJsonValue(RequestId.RequestId));
		}
	}

	FModelContextProtocolToolResult ConvertToolResult(const FToolResult& Result)
	{
		TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Content;

		TSharedPtr<FJsonObject> Text = MakeShared<FJsonObject>();
		Text->SetStringField(TEXT("type"), TEXT("text"));
		Text->SetStringField(TEXT("text"), Result.Output);
		Content.Add(MakeShared<FJsonValueObject>(Text));

		for (const FToolResultImage& Image : Result.Images)
		{
			TSharedPtr<FJsonObject> ImageObject = MakeShared<FJsonObject>();
			ImageObject->SetStringField(TEXT("type"), TEXT("image"));
			ImageObject->SetStringField(TEXT("data"), Image.Base64Data);
			ImageObject->SetStringField(TEXT("mimeType"), Image.MimeType);
			Content.Add(MakeShared<FJsonValueObject>(ImageObject));
		}

		Root->SetArrayField(TEXT("content"), Content);
		if (!Result.bSuccess)
		{
			Root->SetBoolField(TEXT("isError"), true);
		}
		return FModelContextProtocolToolResult(Root);
	}

	FModelContextProtocolToolResult MakeStructuredResult(const TSharedRef<FJsonObject>& Structured, const FString& TextSummary)
	{
		TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Content;
		TSharedPtr<FJsonObject> Text = MakeShared<FJsonObject>();
		Text->SetStringField(TEXT("type"), TEXT("text"));
		Text->SetStringField(TEXT("text"), TextSummary.IsEmpty() ? SerializeJson(Structured) : TextSummary);
		Content.Add(MakeShared<FJsonValueObject>(Text));
		Root->SetArrayField(TEXT("content"), Content);
		Root->SetObjectField(TEXT("structuredContent"), Structured);
		return FModelContextProtocolToolResult(Root);
	}

	void NormalizeEpicResult(const FModelContextProtocolToolResult& Result, const TSharedRef<FJsonObject>& Out)
	{
		bool bIsError = false;
		FString Text;
		TArray<TSharedPtr<FJsonValue>> Content;

		if (Result.JsonObject.IsValid())
		{
			Result.JsonObject->TryGetBoolField(TEXT("isError"), bIsError);
			const TArray<TSharedPtr<FJsonValue>>* ContentArray = nullptr;
			if (Result.JsonObject->TryGetArrayField(TEXT("content"), ContentArray) && ContentArray)
			{
				Content = *ContentArray;
				for (const TSharedPtr<FJsonValue>& Block : Content)
				{
					const TSharedPtr<FJsonObject>* BlockObject = nullptr;
					if (!Block.IsValid() || !Block->TryGetObject(BlockObject) || !BlockObject || !BlockObject->IsValid())
					{
						continue;
					}
					FString BlockType;
					(*BlockObject)->TryGetStringField(TEXT("type"), BlockType);
					FString BlockText;
					if (BlockType == TEXT("text") && (*BlockObject)->TryGetStringField(TEXT("text"), BlockText))
					{
						if (!Text.IsEmpty())
						{
							Text += TEXT("\n");
						}
						Text += BlockText;
					}
				}
			}
			const TSharedPtr<FJsonObject>* Structured = nullptr;
			if (Result.JsonObject->TryGetObjectField(TEXT("structuredContent"), Structured) && Structured && Structured->IsValid())
			{
				Out->SetObjectField(TEXT("structured"), *Structured);
			}
		}

		Out->SetBoolField(TEXT("is_error"), bIsError);
		Out->SetStringField(TEXT("text"), Text);
		Out->SetArrayField(TEXT("content"), Content);
	}
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION

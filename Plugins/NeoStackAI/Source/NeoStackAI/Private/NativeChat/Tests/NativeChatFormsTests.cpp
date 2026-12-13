// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatForms.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatFormValidationTest,"NeoStack.NativeChat.Forms.TypedValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatFormValidationTest::RunTest(const FString&)
{
	TSharedPtr<FJsonObject> Request;
	const FString Json=TEXT(R"json({"message":"Choose the test settings","mode":{"requestedSchema":{"required":["name","count","enabled","targets"],"properties":{
		"name":{"type":"string"},"count":{"type":"integer","minimum":1,"maximum":8},
		"enabled":{"type":"boolean","default":false},"targets":{"type":"array","items":{"type":"string","enum":["A","B"]}},
		"model":{"type":"string","oneOf":[{"const":"stable-id","title":"Readable model","description":"Use this model for the current project."}]}
	}}}})json");
	TestTrue(TEXT("Nested ACP schema parses"),FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Request));
	if (!Request) return false;
	auto Model=NeoStackNativeChat::ParseElicitationForm(Request.ToSharedRef());
	TestEqual(TEXT("Every supported field is retained"),Model.Fields.Num(),5);
	auto Field=[&](const TCHAR* Id)->NeoStackNativeChat::FFormField& { return *Model.Fields.FindByPredicate([&](const auto& F) { return F.Id==Id; }); };
	TestTrue(TEXT("Titled schema choice retains its supporting description"),Field(TEXT("model")).Choices.ContainsByPredicate([](const auto& Choice)
	{ return Choice.Value==TEXT("stable-id") && Choice.Description==TEXT("Use this model for the current project."); }));
	TSharedRef<FJsonObject> Content=MakeShared<FJsonObject>(); FString Error;
	TestFalse(TEXT("Required empty answers cannot be submitted"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	Field(TEXT("name")).Value=TEXT("Test"); Field(TEXT("count")).Value=TEXT("1.5"); Field(TEXT("targets")).Selected.Add(TEXT("A"));
	TestFalse(TEXT("Integer fields reject fractions rather than silently truncating"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	Field(TEXT("count")).Value=TEXT("9");
	TestFalse(TEXT("Numeric maximum is enforced"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	Field(TEXT("count")).Value=TEXT("2"); Field(TEXT("model")).Value=TEXT("unknown");
	TestFalse(TEXT("A stale/unknown enum value cannot be sent"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	Field(TEXT("model")).Value=TEXT("stable-id");
	TestTrue(TEXT("False required booleans and valid typed answers are accepted"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	TestTrue(TEXT("Boolean remains a JSON boolean"),Content->HasTypedField<EJson::Boolean>(TEXT("enabled")));
	TestFalse(TEXT("False is preserved, not considered missing"),Content->GetBoolField(TEXT("enabled")));
	TestEqual(TEXT("Readable option labels do not replace stable values"),Content->GetStringField(TEXT("model")),FString(TEXT("stable-id")));
	TestTrue(TEXT("Multi-select remains a JSON array"),Content->HasTypedField<EJson::Array>(TEXT("targets")));
	TestEqual(TEXT("Number remains numeric"),Content->GetNumberField(TEXT("count")),2.0);
	NeoStackNativeChat::FFormField Unsupported; Unsupported.Id=TEXT("nested"); Unsupported.Label=TEXT("Nested object"); Unsupported.bRequired=true; Model.Fields.Add(Unsupported);
	TestFalse(TEXT("Unsupported required controls block submission instead of silently omitting data"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	TestFalse(TEXT("An absent schema cannot accept an empty object"),NeoStackNativeChat::BuildFormContent(NeoStackNativeChat::ParseElicitationForm(MakeShared<FJsonObject>()),Content,Error));
	FACPPermissionRequest EmptyQuestion;
	TestFalse(TEXT("An empty question request cannot submit empty answers"),NeoStackNativeChat::BuildFormContent(NeoStackNativeChat::MakeQuestionForm(EmptyQuestion),Content,Error));
	TSharedRef<FJsonObject> EmptySchema=MakeShared<FJsonObject>(); EmptySchema->SetStringField(TEXT("type"),TEXT("object"));
	TSharedRef<FJsonObject> EmptyRequest=MakeShared<FJsonObject>(); EmptyRequest->SetObjectField(TEXT("requestedSchema"),EmptySchema);
	TestTrue(TEXT("An explicitly advertised empty object form remains valid"),NeoStackNativeChat::BuildFormContent(NeoStackNativeChat::ParseElicitationForm(EmptyRequest),Content,Error));
	EmptySchema->SetStringField(TEXT("required"),TEXT("malformed"));
	TestFalse(TEXT("Malformed required declarations cannot accept an empty response"),NeoStackNativeChat::ParseElicitationForm(EmptyRequest).bSchemaValid);
	EmptySchema->SetArrayField(TEXT("required"),{MakeShared<FJsonValueString>(TEXT("missing"))});
	EmptySchema->SetObjectField(TEXT("properties"),MakeShared<FJsonObject>());
	TestFalse(TEXT("Required fields absent from properties are rejected"),NeoStackNativeChat::ParseElicitationForm(EmptyRequest).bSchemaValid);
	EmptySchema->SetArrayField(TEXT("required"),{}); EmptySchema->SetStringField(TEXT("type"),TEXT("string"));
	TestFalse(TEXT("Non-object root schemas do not accept object responses"),NeoStackNativeChat::ParseElicitationForm(EmptyRequest).bSchemaValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatQuestionFormTest,"NeoStack.NativeChat.Forms.QuestionWireShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatQuestionFormTest::RunTest(const FString&)
{
	FACPPermissionRequest Request; Request.bIsAskUserQuestion=true;
	FACPQuestion First; First.Question=TEXT("Which target?"); First.Options.Add({TEXT("One"),TEXT("First")}); Request.Questions.Add(First);
	FACPQuestion Second; Second.Question=TEXT("Which features?"); Second.bMultiSelect=true; Second.Options.Add({TEXT("A"),FString()}); Second.Options.Add({TEXT("B"),FString()}); Request.Questions.Add(Second);
	auto Model=NeoStackNativeChat::MakeQuestionForm(Request);
	TestEqual(TEXT("Question choice retains the explanation shown by the WebUI"),Model.Fields[0].Choices[0].Description,FString(TEXT("First")));
	Model.Fields[0].Other=TEXT("My own target"); Model.Fields[1].Selected.Add(TEXT("B")); Model.Fields[1].Selected.Add(TEXT("A"));
	TSharedRef<FJsonObject> Content=MakeShared<FJsonObject>(); FString Error;
	TestTrue(TEXT("Question answers validate"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	TestEqual(TEXT("Other answer matches existing permission response protocol"),Content->GetStringField(TEXT("Which target?")),FString(TEXT("My own target")));
	TestEqual(TEXT("Multi-choice output follows advertised option order"),Content->GetStringField(TEXT("Which features?")),FString(TEXT("A, B")));
	Model.Fields[0].Other.Reset(); Model.Fields[0].Value=TEXT("One");
	TestTrue(TEXT("Described choices still submit normally"),NeoStackNativeChat::BuildFormContent(Model,Content,Error));
	TestEqual(TEXT("Choice description never replaces the selected answer"),Content->GetStringField(TEXT("Which target?")),FString(TEXT("One")));
	TestEqual(TEXT("Display descriptions add no fields to the question response"),Content->Values.Num(),2);
	return true;
}
#endif

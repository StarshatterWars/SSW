// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChatStudioTestFixture.h"
#include "Misc/AutomationTest.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStudioSchemaTest, "NeoStack.NativeChat.Studio.SchemaAndInputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeStudioSchemaTest::RunTest(const FString&)
{
	TArray<TSharedPtr<FNativeStudioModel>> Models; FText Error;
	if (!TestTrue(TEXT("Parse gateway model contract"), ParseNativeStudioModels(StudioTest::Catalog(), Models, Error))) return false;
	TestEqual(TEXT("Both catalog choices are retained"), Models.Num(), 2);
	FNativeStudioDraft Draft; TSharedPtr<FJsonObject> Input;
	TestFalse(TEXT("Required prompt rejects empty generation before dispatch"), BuildNativeStudioInput(*Models[0], Draft, Input, Error));
	Draft.Add(TEXT("prompt"), TEXT("A stone bridge above a forest river"));
	TestTrue(TEXT("Defaults and a prompt produce input"), BuildNativeStudioInput(*Models[0], Draft, Input, Error));
	TestEqual(TEXT("Integer default retains JSON numeric type"), Input->GetIntegerField(TEXT("count")), 1);
	TestTrue(TEXT("Boolean default retains JSON boolean type"), Input->GetBoolField(TEXT("private")));
	for (const TCHAR* Value : {TEXT("0"), TEXT("5"), TEXT("2.5"), TEXT("NaN"), TEXT("1junk"), TEXT("1e999")})
	{ Draft.Add(TEXT("count"), Value); TestFalse(FString::Printf(TEXT("Reject invalid count %s"), Value), BuildNativeStudioInput(*Models[0], Draft, Input, Error)); }
	Draft.Add(TEXT("count"), TEXT("3")); Draft.Add(TEXT("size"), TEXT("invented"));
	TestFalse(TEXT("Unadvertised enum value is not submitted"), BuildNativeStudioInput(*Models[0], Draft, Input, Error));
	Draft.Add(TEXT("size"), TEXT("wide")); TestTrue(TEXT("Supported typed values submit"), BuildNativeStudioInput(*Models[0], Draft, Input, Error));
	FNativeStudioModel ArrayModel; FNativeStudioField Field; Field.Name = TEXT("images"); Field.Type = TEXT("string_array"); Field.bRequired = true; ArrayModel.Fields.Add(Field);
	Draft = {{TEXT("images"), TEXT(" https://example.test/a.png\n\nhttps://example.test/b.png ")}};
	TestTrue(TEXT("Multiline list input uses trimmed nonempty JSON array values"), BuildNativeStudioInput(ArrayModel, Draft, Input, Error));
	TestEqual(TEXT("Two array entries"), Input->GetArrayField(TEXT("images")).Num(), 2);
	const int32 PreviousCount = Models.Num();
	TestFalse(TEXT("Unsupported catalog type is explicit failure"), ParseNativeStudioModels(StudioTest::Catalog().Replace(TEXT("\"integer\""), TEXT("\"object\"")), Models, Error));
	TestEqual(TEXT("Bad refresh does not partially replace prior catalog"), Models.Num(), PreviousCount);
	TestFalse(TEXT("Oversized JSON rejected before parsing"), ParseNativeStudioModels(FString::ChrN(512 * 1024 + 1, TEXT(' ')), Models, Error));
	FNativeStudioJob Job;
	TestTrue(TEXT("Nested results and status parse"), ParseNativeStudioJob(StudioTest::Job(TEXT("succeeded")), Job, Error));
	TestEqual(TEXT("Bounded result traversal finds reported URL"), Job.Results.Num(), 1);
	TestTrue(TEXT("Completed job is terminal"), !Job.IsActive());
	const FString Transcript = TEXT("The gate opens at dawn.\nKeep the original line breaks.");
	TestTrue(TEXT("Canonical transcription text parses"), ParseNativeStudioJob(StudioTest::TextJob(Transcript), Job, Error));
	TestEqual(TEXT("Recorded text is preserved exactly"), Job.ResultText, Transcript);
	TestFalse(TEXT("Short text is not marked truncated"), Job.bResultTextTruncated);
	TestEqual(TEXT("Text and URL results coexist"), Job.Results.Num(), 1);
	TestTrue(TEXT("Text-only transcription has a usable result without a URL"), ParseNativeStudioJob(TEXT(R"({"job":{"id":"scribe","model":"elevenlabs-scribe-v2","status":"succeeded","result":{"text":"A complete transcript."}}})"), Job, Error)
		&& Job.ResultText == TEXT("A complete transcript.") && Job.Results.IsEmpty());
	TestTrue(TEXT("Direct transcription string is accepted"), ParseNativeStudioJob(StudioTest::TextJob(Transcript, TEXT("transcription")), Job, Error));
	TestEqual(TEXT("Transcription alias retains exact output"), Job.ResultText, Transcript);
	TestTrue(TEXT("Other result metadata still parses"), ParseNativeStudioJob(StudioTest::TextJob(Transcript, TEXT("prompt")), Job, Error));
	TestTrue(TEXT("Arbitrary strings are not exposed as generated text"), Job.ResultText.IsEmpty());
	TestTrue(TEXT("Nested text metadata is not output"), ParseNativeStudioJob(TEXT(R"({"job":{"id":"nested","model":"fixture","status":"succeeded","result":{"metadata":{"text":"not the transcript"},"text":42}}})"), Job, Error) && Job.ResultText.IsEmpty());
	TestTrue(TEXT("Long recorded text is bounded"), ParseNativeStudioJob(StudioTest::TextJob(FString::ChrN(32769, TEXT('x'))), Job, Error));
	TestEqual(TEXT("Retained text cap"), Job.ResultText.Len(), 32768);
	TestTrue(TEXT("Truncation is explicit"), Job.bResultTextTruncated);
	const FString SurrogateBoundary = FString::ChrN(32767, TEXT('x')) + TEXT("\U0001F642");
	TestTrue(TEXT("Unicode prefix boundary parses"), ParseNativeStudioJob(StudioTest::TextJob(SurrogateBoundary), Job, Error));
	TestTrue(TEXT("Truncated prefix never ends in a high surrogate"), !Job.bResultTextTruncated || (uint32(Job.ResultText[Job.ResultText.Len() - 1]) < 0xD800 || uint32(Job.ResultText[Job.ResultText.Len() - 1]) > 0xDBFF));
	TestTrue(TEXT("Reusing output resets obsolete text and truncation"), ParseNativeStudioJob(StudioTest::Job(TEXT("succeeded")), Job, Error) && Job.ResultText.IsEmpty() && !Job.bResultTextTruncated);
	for (const TCHAR* Url : {TEXT("file:///C:/secret"), TEXT("javascript:alert(1)"), TEXT("https://user@host/file"), TEXT("https:///bad"), TEXT("https://good.test/\nlaunch")})
		TestFalse(TEXT("Only explicit safe browser URLs become result actions"), IsNativeStudioResultUrl(Url));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStudioStateTest, "NeoStack.NativeChat.Studio.VisibleJobLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeStudioStateTest::RunTest(const FString&)
{
	auto Service = MakeShared<StudioTest::FService>(); auto State = MakeShared<FNativeStudioState>(Service);
	TestEqual(TEXT("Construction issues no reads"), Service->Pending.Num(), 0);
	State->SetActive(true); Service->Complete(TEXT("models"), StudioTest::Catalog()); Service->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
	State->SelectModel(TEXT("fixture-image"));
	TestFalse(TEXT("Invalid input is rejected without a provider call"), State->Submit()); TestEqual(TEXT("No paid request for empty prompt"), Service->SubmitCount, 0);
	State->SetValue(TEXT("prompt"), TEXT("A wooden cabin by a mountain lake"));
	TestTrue(TEXT("Explicit generation dispatches once"), State->Submit());
	TestFalse(TEXT("Repeated submit is rejected while acknowledgement is pending"), State->Submit());
	TestEqual(TEXT("Only the selected model is submitted"), Service->SubmittedModel, FString(TEXT("fixture-image")));
	State->SetActive(false); State->Poll(); TestEqual(TEXT("Hidden panel makes no polling requests"), Service->ReadCount, 0);
	Service->Complete(TEXT("submit"), StudioTest::Job());
	TestEqual(TEXT("Durable acknowledgement retained after navigating away"), State->GetJobs().Num(), 1);
	TestFalse(TEXT("Hidden active job does not arm UI polling"), State->NeedsPolling());
	State->SetActive(true); Service->Complete(TEXT("models"), StudioTest::Catalog()); Service->Complete(TEXT("jobs"), StudioTest::List());
	State->SetValue(TEXT("prompt"), TEXT("Unfinished second prompt")); State->Poll(); auto OldPoll = Service->Take(TEXT("read:fixture-job"));
	TestTrue(TEXT("Active known-cancellable job can be cancelled"), State->Cancel(TEXT("fixture-job")));
	TestFalse(TEXT("Duplicate cancellation blocked"), State->Cancel(TEXT("fixture-job")));
	Service->Complete(TEXT("cancel:fixture-job"), StudioTest::Job(TEXT("cancelled")));
	if (OldPoll) OldPoll(true, StudioTest::Job(TEXT("running")), FString());
	TestEqual(TEXT("Older poll cannot resurrect a cancelled job"), State->GetJobs()[0]->Status, FString(TEXT("cancelled")));
	TestFalse(TEXT("Terminal status stops automatic polling"), State->NeedsPolling());
	TestEqual(TEXT("Job activity preserves unrelated input draft"), State->Value(State->SelectedModel()->Fields[0]), FString(TEXT("Unfinished second prompt")));
	State->Refresh(); auto OldList = Service->Take(TEXT("jobs")); Service->Complete(TEXT("models"), StudioTest::Catalog());
	State->Submit(); Service->Complete(TEXT("submit"), StudioTest::Job(TEXT("queued"), TEXT("new-job")));
	if (OldList) OldList(true, TEXT("{\"jobs\":[]}"), FString());
	TestTrue(TEXT("Older list cannot erase acknowledged submission"), State->GetJobs().ContainsByPredicate([](const auto& Job) { return Job->Id == TEXT("new-job"); }));
	for (int32 I = 0; I < 5; ++I) { State->Poll(); Service->Complete(TEXT("read:new-job"), FString(), false, TEXT("Fixture connection lost.")); }
	TestFalse(TEXT("Five failed updates pause bounded polling"), State->NeedsPolling());
	TestTrue(TEXT("Exact failure plus actionable recovery shown"), State->GetError().ToString().Contains(TEXT("Fixture connection lost.")) && State->GetError().ToString().Contains(TEXT("Refresh")));
	State->Refresh(); Service->Complete(TEXT("models"), StudioTest::Catalog());
	Service->Complete(TEXT("jobs"), StudioTest::TextJob(TEXT("Recorded transcript"), TEXT("text"), true));
	TestTrue(TEXT("Current completed text is actionable"), State->HasTextResult(TEXT("fixture-transcription"), TEXT("Recorded transcript")));
	TestFalse(TEXT("Detached stale text is refused"), State->HasTextResult(TEXT("fixture-transcription"), TEXT("Older transcript")));
	State->SetActive(false);
	TestFalse(TEXT("Hidden text action is refused"), State->HasTextResult(TEXT("fixture-transcription"), TEXT("Recorded transcript")));
	State->SetActive(true); Service->Complete(TEXT("models"), StudioTest::Catalog());
	Service->Complete(TEXT("jobs"), StudioTest::TextJob(TEXT("Recorded transcript"), TEXT("text"), true));
	State->SetAccountScope(TEXT("different-account"));
	TestFalse(TEXT("Previous account's text action is refused"), State->HasTextResult(TEXT("fixture-transcription"), TEXT("Recorded transcript")));
	State->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStudioOwnershipTest, "NeoStack.NativeChat.Studio.AccountAndTeardown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeStudioOwnershipTest::RunTest(const FString&)
{
	auto Service = MakeShared<StudioTest::FService>(); TSharedPtr<FNativeStudioState> State = MakeShared<FNativeStudioState>(Service);
	State->SetAccountScope(TEXT("account-a")); State->SetActive(true);
	auto OldModels = Service->Take(TEXT("models")); auto OldJobs = Service->Take(TEXT("jobs"));
	State->SetAccountScope(TEXT("account-b"));
	if (OldModels) OldModels(true, StudioTest::Catalog(), FString());
	if (OldJobs) OldJobs(true, StudioTest::List(TEXT("succeeded")), FString());
	TestTrue(TEXT("Account switch rejects old account's models and result URLs"), State->GetModels().IsEmpty() && State->GetJobs().IsEmpty());
	Service->Complete(TEXT("models"), StudioTest::Catalog()); Service->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
	State->SelectModel(TEXT("fixture-image")); State->SetValue(TEXT("prompt"), TEXT("Draft survives rejection")); State->Submit();
	Service->Complete(TEXT("submit"), FString(), false, TEXT("Weekly Cloud usage is exhausted."));
	TestEqual(TEXT("Gateway's exact submission failure is retained"), State->GetError().ToString(), FString(TEXT("Weekly Cloud usage is exhausted.")));
	TestEqual(TEXT("Failed submission retains prompt"), State->Value(State->SelectedModel()->Fields[0]), FString(TEXT("Draft survives rejection")));
	State->Submit(); auto LateSubmit = Service->Take(TEXT("submit")); State->Shutdown();
	const uint64 Revision = State->GetJobRevision(); if (LateSubmit) LateSubmit(true, StudioTest::Job(), FString());
	TestEqual(TEXT("Late completion cannot update shut down panel"), State->GetJobRevision(), Revision);
	TWeakPtr<FNativeStudioState> Weak = State; State.Reset();
	TestFalse(TEXT("Service completions cannot retain a closed panel"), Weak.IsValid());
	return true;
}
}
#endif

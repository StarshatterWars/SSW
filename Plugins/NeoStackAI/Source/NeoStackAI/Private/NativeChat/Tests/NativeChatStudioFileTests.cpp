// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChatStudioTestFixture.h"
#include "NativeChat/NativeChatStudioFiles.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStudioFileAdmissionTest, "NeoStack.NativeChat.Studio.FileAdmissionAndEncoding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeStudioFileAdmissionTest::RunTest(const FString&)
{
	const FString Model = TEXT("meshy-v6-image-to-3d");
	TestTrue(TEXT("Advertised scalar image data URI accepts file ingress"), NativeStudioFileKind(Model, TEXT("image_url"), TEXT("string")) == ENativeStudioFileKind::Image);
	TestTrue(TEXT("Advertised audio data URI accepts file ingress"), NativeStudioFileKind(TEXT("elevenlabs-scribe-v2"), TEXT("audio_url"), TEXT("string")) == ENativeStudioFileKind::Audio);
	TestTrue(TEXT("Arbitrary same-named field does not infer data URI support"), NativeStudioFileKind(TEXT("unknown-model"), TEXT("image_url"), TEXT("string")) == ENativeStudioFileKind::None);
	TestTrue(TEXT("Array URL fields are not treated as scalar file inputs"), NativeStudioFileKind(TEXT("nano-banana-2-edit"), TEXT("image_urls"), TEXT("string_array")) == ENativeStudioFileKind::None);
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / (TEXT("studio-file-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png")));
	TArray<uint8> Png; FBase64::Decode(TEXT("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a6X8AAAAASUVORK5CYII="), Png);
	if (!TestTrue(TEXT("Write isolated PNG byte fixture"), FFileHelper::SaveArrayToFile(Png, *Path))) return false;
	const auto Read = ReadNativeStudioFile(Path, ENativeStudioFileKind::Image, [] { return false; });
	TestTrue(TEXT("Worker reader retains exact encoded file bytes and MIME"), Read.File && Read.File->Bytes == Png && Read.File->Mime == TEXT("image/png"));
	TestFalse(TEXT("Cancelled read returns no attachment"), ReadNativeStudioFile(Path, ENativeStudioFileKind::Image, [] { return true; }).File.IsValid());
	TestFalse(TEXT("Image is not admitted to audio field"), ReadNativeStudioFile(Path, ENativeStudioFileKind::Audio, [] { return false; }).File.IsValid());
	int32 Checks = 0;
	TestFalse(TEXT("Cancellation between opening and reading returns no attachment"), ReadNativeStudioFile(Path, ENativeStudioFileKind::Image, [&] { return ++Checks >= 3; }).File.IsValid());
	TArray<uint8> Wrong{1,2,3,4}; FFileHelper::SaveArrayToFile(Wrong, *Path);
	TestFalse(TEXT("Wrong file signature cannot become image data URI"), ReadNativeStudioFile(Path, ENativeStudioFileKind::Image, [] { return false; }).File.IsValid());
	IFileManager::Get().Delete(*Path, false, true);
	if (!Read.File) return false;
	FNativeStudioFiles Files; Files.Add(TEXT("image_url"), Read.File);
	auto Input = MakeShared<FJsonObject>(); Input->SetStringField(TEXT("image_url"), TEXT("local-file"));
	const auto Prepared = PrepareNativeStudioUpload(Model, Input, Files, [] { return false; });
	TestTrue(TEXT("Prepared final UTF-8 envelope is bounded and nonempty"), !Prepared.Utf8.IsEmpty() && Prepared.Utf8.Num() <= NativeStudioMaxPostBytes);
	const auto Utf8 = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Prepared.Utf8.GetData()), Prepared.Utf8.Num());
	TSharedPtr<FJsonObject> Body;
	if (TestTrue(TEXT("Prepared upload is valid JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Utf8.Length(), Utf8.Get())), Body)))
	{
		TestEqual(TEXT("Exact selected model is encoded"), Body->GetStringField(TEXT("model")), Model);
		TestEqual(TEXT("Actual file bytes become canonical data URI"), Body->GetObjectField(TEXT("input"))->GetStringField(TEXT("image_url")), TEXT("data:image/png;base64,") + FBase64::Encode(Png));
	}
	auto Large = MakeShared<FNativeStudioLocalFile, ESPMode::ThreadSafe>(); Large->Kind = ENativeStudioFileKind::Image; Large->Mime = TEXT("image/png"); Large->Bytes.SetNumUninitialized(NativeStudioMaxFileBytes + 1);
	Files.Add(TEXT("image_url"), Large);
	const auto TooLargeFile = PrepareNativeStudioUpload(Model, Input, Files, [] { return false; });
	TestTrue(TEXT("Total file-byte budget refuses oversized retained draft before encoding"), TooLargeFile.Utf8.IsEmpty() && TooLargeFile.Error.ToString().Contains(TEXT("12 MiB")));
	Files.Reset();
	auto OversizeInput = MakeShared<FJsonObject>(); OversizeInput->SetStringField(TEXT("text"), FString::ChrN(7 * 1024 * 1024, TCHAR(0x4e2d)));
	const auto Oversize = PrepareNativeStudioUpload(Model, OversizeInput, Files, [] { return false; });
	TestTrue(TEXT("Actual UTF-8 body budget rejects multibyte JSON above20MiB"), Oversize.Utf8.IsEmpty() && Oversize.Error.ToString().Contains(TEXT("20 MiB")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStudioFileOwnershipTest, "NeoStack.NativeChat.Studio.FileOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeStudioFileOwnershipTest::RunTest(const FString&)
{
	auto Service = MakeShared<StudioTest::FService>(); auto State = MakeShared<FNativeStudioState>(Service);
	State->SetActive(true); Service->Complete(TEXT("models"), StudioTest::FileCatalog()); Service->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
	State->SelectModel(TEXT("meshy-v6-image-to-3d"));
	auto File = MakeShared<FNativeStudioLocalFile, ESPMode::ThreadSafe>(); File->Kind = ENativeStudioFileKind::Image; File->Mime = TEXT("image/png"); File->Name = TEXT("fixture.png"); File->Bytes = {0x89, 'P', 'N', 'G'};
	const auto First = State->CaptureFileTarget(TEXT("image_url"));
	State->SetFileReadPending(First, true);
	TestFalse(TEXT("Reading replacement file blocks paid dispatch"), State->Submit());
	TestEqual(TEXT("No request is made during local preparation"), Service->SubmitCount + Service->PreparedCount, 0);
	State->SetFileReadPending(First, false);
	TestTrue(TEXT("Matching current generation accepts file"), State->SetLocalFile(First, File));
	TestTrue(TEXT("File is held outside editable draft"), State->Value(State->SelectedModel()->Fields[0]).IsEmpty() && State->LocalFile(TEXT("image_url")) == File);
	TestFalse(TEXT("Already consumed attachment generation cannot overwrite it"), State->SetLocalFile(First, File));
	const auto UrlTarget = State->CaptureFileTarget(TEXT("image_url"));
	State->SetValue(TEXT("image_url"), TEXT("https://example.test/new.png"));
	TestFalse(TEXT("Typing a URL invalidates pending file attachment"), State->SetLocalFile(UrlTarget, File));
	TestFalse(TEXT("URL entry removes the previous file"), State->LocalFile(TEXT("image_url")).IsValid());
	const auto AccountTarget = State->CaptureFileTarget(TEXT("image_url")); State->SetAccountScope(TEXT("another-account"));
	TestFalse(TEXT("Account switch rejects late selected file"), State->SetLocalFile(AccountTarget, File));
	Service->Complete(TEXT("models"), StudioTest::FileCatalog()); Service->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
	const auto HideTarget = State->CaptureFileTarget(TEXT("image_url")); State->SetActive(false);
	TestFalse(TEXT("Leaving Studio rejects in-flight file read"), State->SetLocalFile(HideTarget, File));
	State->Shutdown();
	// A synchronous observer can deliver a pending catalog result during Submit's
	// loading notification. It must not send a removed file's placeholder as a URL.
	auto RefreshService = MakeShared<StudioTest::FService>(); auto RefreshState = MakeShared<FNativeStudioState>(RefreshService);
	RefreshState->SetActive(true); RefreshService->Complete(TEXT("models"), StudioTest::FileCatalog()); RefreshService->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
	RefreshState->SelectModel(TEXT("meshy-v6-image-to-3d"));
	TestTrue(TEXT("Attach before catalog race"), RefreshState->SetLocalFile(RefreshState->CaptureFileTarget(TEXT("image_url")), File));
	RefreshState->Refresh(); bool bCatalogDelivered = false;
	RefreshState->OnChanged.AddLambda([&]
	{
		if (RefreshState->IsSubmitting() && !bCatalogDelivered)
		{ bCatalogDelivered = true; RefreshService->Complete(TEXT("models"), TEXT("{\"data\":[]}")); }
	});
	TestFalse(TEXT("Catalog change during admission cancels explicit submission"), RefreshState->Submit());
	TestTrue(TEXT("Catalog observer actually ran"), bCatalogDelivered);
	TestEqual(TEXT("Neither raw placeholder nor stale prepared bytes are dispatched"), RefreshService->SubmitCount + RefreshService->PreparedCount, 0);
	TestFalse(TEXT("Cancelled preparation leaves Generate gate clear"), RefreshState->IsSubmitting());
	RefreshState->Shutdown(); return true;
}
}
#endif

// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatContextPicker.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeContextPickerModelTest, "NeoStack.NativeChat.Composer.ContextPickerModel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeContextPickerModelTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNativeContextCapture Capture; Capture.Session = TEXT("owned-A"); Capture.View = 9; Capture.Draft = 17;
	Capture.Line = 2; Capture.Caret = 10;
	TestTrue(TEXT("Mention can replace an exact cursor-local range inside a draft"), FindNativeContextMention(TEXT("prefix @Fo suffix"), {}, Capture));
	TestTrue(TEXT("Prefix/suffix are outside the replacement"), Capture.Begin == 7 && Capture.Caret == 10 && Capture.Query == TEXT("Fo"));
	const auto Expected = Capture;
	for (int32 Field = 0; Field < 8; ++Field)
	{
		auto Changed = Expected;
		switch (Field)
		{
		case 0: Changed.Session = TEXT("owned-a"); break;
		case 1: ++Changed.View; break;
		case 2: ++Changed.Draft; break;
		case 3: ++Changed.Line; break;
		case 4: ++Changed.Begin; break;
		case 5: ++Changed.Caret; break;
		case 6: Changed.Query = TEXT("fo"); break;
		default: Changed.Session = TEXT("owned-B"); break;
		}
		TestFalse(TEXT("Changed owner/draft/caret/query cannot consume a retained button"), Expected.Same(Changed));
	}
	Capture.Caret = 9;
	TestFalse(TEXT("An email is not context completion"), FindNativeContextMention(TEXT("a@example"), {}, Capture));
	Capture.Caret = 7;
	TestFalse(TEXT("Double-space ends an unselected mention"), FindNativeContextMention(TEXT("@name  "), {}, Capture));
	Capture.Caret = ContextQueryLimit + 2;
	TestFalse(TEXT("Over-limit mentions stay ordinary editable text"), FindNativeContextMention(TEXT("@") + FString::ChrN(ContextQueryLimit + 1, TEXT('a')), {}, Capture));
	const FString Inserted = NativeContextInsertion({TEXT("Source/My File.cpp"), ENativeContextKind::File});
	TestEqual(TEXT("A selected path inserts text plus one space"), Inserted, FString(TEXT("@Source/My File.cpp ")));
	TestEqual(TEXT("A selected folder continues browsing"), NativeContextInsertion({TEXT("/Game/Characters"), ENativeContextKind::Folder}), FString(TEXT("@/Game/Characters/")));
	for (const TCHAR* Path : {TEXT("Source/../secret.cpp"), TEXT("/Engine/Secret"), TEXT("Source//bad"), TEXT("Source/x\n.cpp"), TEXT("C:/outside.cpp"), TEXT("/game"), TEXT("source"), TEXT("/game/Asset"), TEXT("source/File.cpp")})
		TestTrue(TEXT("Out-of-root or malformed result cannot be inserted"), NativeContextInsertion({Path, ENativeContextKind::File}).IsEmpty());
	TestTrue(TEXT("An invalid result kind cannot become an ordinary file insertion"), NativeContextInsertion({TEXT("Source/Valid.cpp"), static_cast<ENativeContextKind>(255)}).IsEmpty());
	FNativeContextCompletedMention Completed; Completed.Session = Capture.Session; Completed.View = Capture.View;
	Completed.Line = Capture.Line; Completed.Begin = 0; Completed.Text = Inserted;
	Capture.Caret = Inserted.Len() + 4;
	TestFalse(TEXT("Typing after an inserted token does not reopen its popup"), FindNativeContextMention(Inserted + TEXT("more"), Completed, Capture));
	const FString NextLine = Inserted + TEXT("and @new"); Capture.Caret = NextLine.Len();
	TestTrue(TEXT("A later new mention can still open"), FindNativeContextMention(NextLine, Completed, Capture));
	TestEqual(TEXT("Only the later query is captured"), Capture.Query, FString(TEXT("new")));

	// Owned disk fixtures exercise the production visitor and cache without
	// loading even the deliberately empty .uasset file or reading file contents.
	const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/NativeContextPicker"));
	const FString Nonce = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Root = Base / Nonce;
	IFileManager::Get().MakeDirectory(*(Root / TEXT("Content/Characters")), true);
	IFileManager::Get().MakeDirectory(*(Root / TEXT("Source")), true);
	const FString Marker = Root / TEXT("owner.txt");
	if (!TestTrue(TEXT("Fixture owns its exact cleanup marker"), FFileHelper::SaveStringToFile(Nonce, *Marker))) return false;
	ON_SCOPE_EXIT
	{
		FString Owner;
		if (FPaths::IsUnderDirectory(Root, Base) && FPaths::GetCleanFilename(Root) == Nonce
			&& FFileHelper::LoadFileToString(Owner, *Marker) && Owner == Nonce)
			IFileManager::Get().DeleteDirectory(*Root, false, true);
	};
	TestTrue(TEXT("Create owned metadata-only asset name"), FFileHelper::SaveStringToFile(TEXT(""), *(Root / TEXT("Content/Characters/Player.uasset"))));
	TestTrue(TEXT("Create owned C++ name"), FFileHelper::SaveStringToFile(TEXT("not read"), *(Root / TEXT("Source/Tool.cpp"))));
	for (int32 Index = 0; Index < 12; ++Index)
		FFileHelper::SaveStringToFile(TEXT("not read"), *(Root / FString::Printf(TEXT("Source/ignored-%d.bin"), Index)));
	FNativeContextPathSource Source(Root);
	const auto Assets = Source.Query(TEXT("Player"), [] { return false; });
	TestTrue(TEXT("Saved content becomes the same /Game package path used by legacy mentions"), Assets.Items.ContainsByPredicate([](const auto& Item)
	{ return Item.Path == TEXT("/Game/Characters/Player") && Item.Kind == ENativeContextKind::Asset; }));
	TestTrue(TEXT("First query performs a finite path collection"), Assets.EntryVisits > 0 && Assets.EntryVisits <= 16384);
	const auto Files = Source.Query(TEXT("Tool"), [] { return false; });
	TestTrue(TEXT("C++ files are searchable from the same catalog"), Files.Items.ContainsByPredicate([](const auto& Item) { return Item.Path == TEXT("Source/Tool.cpp"); }));
	TestTrue(TEXT("Typing filters cached paths instead of rescanning the project"), Source.CatalogBuilds() == 1 && Files.EntryVisits == 0);
	const auto Browse = Source.Query(TEXT("Source/To"), [] { return false; });
	const auto Refined = Source.Query(TEXT("Source/Tool"), [] { return false; });
	TestTrue(TEXT("Partial names within one folder reuse a bounded directory cache"), Browse.EntryVisits > 0 && Refined.EntryVisits == 0 && Refined.Items.Num() == 1);
	Source.Reset();
	const auto Reloaded = Source.Query(TEXT("Tool"), [] { return false; });
	TestTrue(TEXT("Explicit refresh invalidates the snapshot and recollects bounded paths"), Source.CatalogBuilds() == 2 && Reloaded.EntryVisits > 0);
	TestTrue(TEXT("Traversal syntax cannot enumerate outside the project"), Source.Query(TEXT("Source/../secret"), [] { return false; }).Items.IsEmpty());
	FNativeContextLimits Limits; Limits.Entries = 4;
	FNativeContextPathSource Limited(Root, Limits);
	const auto Small = Limited.Query(TEXT("absent"), [] { return false; });
	TestTrue(TEXT("Ineligible entries count against the actual visitor bound"), Small.bLimited && Small.EntryVisits <= 4);
	FNativeContextPathSource Cancelled(Root);
	const auto Empty = Cancelled.Query(TEXT("Player"), [] { return true; });
	TestTrue(TEXT("Cancelled work performs no traversal or cache publication"), Empty.EntryVisits == 0 && Empty.Items.IsEmpty() && Cancelled.CatalogBuilds() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeContextPickerOwnershipTest, "NeoStack.NativeChat.Composer.ContextPickerOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeContextPickerOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!TestTrue(TEXT("Editor Slate is initialized for the actual picker lifecycle"), FSlateApplication::IsInitialized())) return false;
	for (int32 Mode = 0; Mode < 3; ++Mode)
	{
		FNativeChatBackgroundJobs Jobs; // No thread is needed or started: admission retires synchronously.
		TSharedPtr<SWidget> Picker;
		int32 CaptureCalls = 0, ApplyCalls = 0, QueryCalls = 0;
		FNativeContextCallbacks Callbacks;
		Callbacks.Capture = [&](FNativeContextCapture& Out)
		{
			++CaptureCalls;
			Out.Session = TEXT("owned-capture"); Out.View = 7; Out.Draft = 9; Out.Query = TEXT("Tool"); Out.Caret = 5;
			if (Mode == 2) DismissNativeContextPicker(Picker.ToSharedRef());
			else ShutdownNativeContextPicker(Picker.ToSharedRef());
			return true; // A stale successful predicate must not reopen or enqueue work.
		};
		Callbacks.Apply = [&](const auto&, const auto&) { ++ApplyCalls; return true; };
		Picker = BuildNativeContextPicker({}, MoveTemp(Callbacks), Jobs,
			[&](const FString&, bool, const FBackgroundJobCancellation&) { ++QueryCalls; return FNativeContextResults(); });
		ON_SCOPE_EXIT { ShutdownNativeContextPicker(Picker.ToSharedRef()); Jobs.Shutdown(); };
		TestEqual(TEXT("Construction does not query the owner or filesystem"), CaptureCalls + QueryCalls, 0);
		if (Mode == 1)
		{
			bool Accepted = true;
			TestFalse(TEXT("Retired capture cannot consume a key"), NativeContextPickerKey(Picker.ToSharedRef(), FKeyEvent(EKeys::Down, FModifierKeysState(), 0, false, 0, 0), Accepted));
			TestFalse(TEXT("Retired capture cannot claim insertion"), Accepted);
		}
		else RefreshNativeContextPicker(Picker.ToSharedRef());
		TestEqual(TEXT("Admission uses one separately owned capture callback"), CaptureCalls, 1);
		TestTrue(TEXT("Shutdown or newer dismissal wins over the returned capture"), Picker->GetVisibility() == EVisibility::Collapsed);
		TestEqual(TEXT("Reentrant capture cannot submit or apply"), QueryCalls + ApplyCalls, 0);
		TestFalse(TEXT("Shutdown or dismissal leaves no active picker timer"), Picker->HasActiveTimers());
		if (Mode != 2)
		{
			RefreshNativeContextPicker(Picker.ToSharedRef());
			TestEqual(TEXT("Retained refresh does not invoke cleared callbacks"), CaptureCalls, 1);
		}
	}
	return true;
}
#endif

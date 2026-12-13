// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NeoStackUrl.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackUrlTest, "NeoStack.NativeChat.Links.DefaultBrowser",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackUrlTest::RunTest(const FString&)
{
	for (const TCHAR* Web : {TEXT("https://neostack.dev"), TEXT("HTTPS://Claude.com/cai/oauth/authorize?code=true&state=a%20b"),
		TEXT("http://127.0.0.1:62867/?token=x#chat")})
	{
		TestTrue(FString::Printf(TEXT("Web link goes to the default browser: %s"), Web), NeoStackUrl::IsWebUrl(Web));
	}
	for (const TCHAR* Other : {TEXT(""), TEXT("https://"), TEXT("file:///C:/Windows/notepad.exe"), TEXT("C:\\Windows\\notepad.exe"),
		TEXT("mailto:support@neostack.dev"), TEXT("https://a b"), TEXT("https://a\"b"), TEXT("javascript:alert(1)"), TEXT(" https://a")})
	{
		TestFalse(FString::Printf(TEXT("Not treated as a web link: %s"), Other), NeoStackUrl::IsWebUrl(Other));
	}
	TestFalse(TEXT("Overlong links are not web links"), NeoStackUrl::IsWebUrl(TEXT("https://") + FString::ChrN(9000, TEXT('a'))));
	FString Error;
	TestFalse(TEXT("An empty link is refused with a reason"), NeoStackUrl::Open(FString(), &Error));
	TestFalse(TEXT("The reason is set"), Error.IsEmpty());

	const FString Report = NeoStackUrl::DescribeBrowserResolution();
	TestTrue(TEXT("The report names the engine"), Report.Contains(TEXT("Unreal Engine")));
#if PLATFORM_WINDOWS
	TestTrue(TEXT("The report shows what Windows opens"), Report.Contains(TEXT("http: Windows opens")) && Report.Contains(TEXT("https: Windows opens")));
	TestTrue(TEXT("The report shows both registry choices"), Report.Contains(TEXT("UserChoice=")) && Report.Contains(TEXT("UserChoiceLatest=")));
	TestTrue(TEXT("The report shows the engine fallback"), Report.Contains(TEXT("Engine fallback")));
#endif
	return true;
}
#endif

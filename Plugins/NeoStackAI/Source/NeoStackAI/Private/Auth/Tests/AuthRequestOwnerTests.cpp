// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Auth/AuthRequestOwner.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Misc/AutomationTest.h"

namespace NeoStackAuthAsync
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAuthRequestsTest, "NeoStack.NativeChat.Auth.RequestOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAuthRequestsTest::RunTest(const FString&)
{
	auto Owner = MakeShared<FRequestOwner>();
	auto Request = FHttpModule::Get().CreateRequest(); // Inert concrete Curl request; never sent.
	int32 Calls = 0, Dispatches = 0;
	TestFalse(TEXT("Inline completion may still return false"), Owner->Send(Request,
		[&](FHttpRequestPtr, FHttpResponsePtr, bool bOk) { ++Calls; TestFalse(TEXT("Inline rejection is failure"), bOk); },
		[&](const FHttpRequestRef& Http)
		{
			++Dispatches;
			Http->OnProcessRequestComplete().ExecuteIfBound(Http, nullptr, false);
			return false;
		}));
	TestEqual(TEXT("Exactly one callback despite false return"), Calls, 1);
	TestEqual(TEXT("One dispatch"), Dispatches, 1);
	TestTrue(TEXT("Concrete request is explicitly GT completion"), Request->GetDelegateThreadPolicy() == EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	TestTrue(TEXT("Retired request has no plugin delegate"), !Request->OnProcessRequestComplete().IsBound());
	TestTrue(TEXT("Immediate retirement removes idle ticker"), Owner->Num() == 0 && !Owner->HasTicker());

	Calls = 0;
	TestFalse(TEXT("Silent immediate rejection is handled"), Owner->Send(Request,
		[&](FHttpRequestPtr, FHttpResponsePtr, bool) { ++Calls; },
		[](const FHttpRequestRef&) { return false; }));
	TestEqual(TEXT("Silent rejection completes once"), Calls, 1);

	const auto NextRequest = FHttpModule::Get().CreateRequest();
	Owner->Send(Request, [&](FHttpRequestPtr, FHttpResponsePtr, bool)
	{
		TestEqual(TEXT("Old admission retired before reentrant completion"), Owner->Num(), 0);
		Owner->Send(NextRequest, {}, [](const FHttpRequestRef&) { return true; });
	}, [](const FHttpRequestRef&) { return true; });
	Request->OnProcessRequestComplete().ExecuteIfBound(Request, nullptr, false);
	TestEqual(TEXT("Reentrant request remains owned"), Owner->Num(), 1);
	Owner->CancelAll();
	TestTrue(TEXT("CancelAll removes captures but keeps owner usable"), Owner->Num() == 0 && !NextRequest->OnProcessRequestComplete().IsBound());

	TSharedPtr<int32> Marker = MakeShared<int32>(7);
	const TWeakPtr<int32> WeakMarker = Marker;
	Owner->Send(Request, [Marker, &Calls](FHttpRequestPtr, FHttpResponsePtr, bool) { ++Calls; },
		[](const FHttpRequestRef&) { return true; });
	Marker.Reset();
	const int32 BeforeShutdown = Calls;
	Owner->Shutdown();
	TestFalse(TEXT("Shutdown releases caller captures"), WeakMarker.IsValid());
	TestFalse(TEXT("Shutdown unbinds real engine completion before cancellation"), Request->OnProcessRequestComplete().IsBound());
	Request->OnProcessRequestComplete().ExecuteIfBound(Request, nullptr, false);
	TestEqual(TEXT("Late engine delivery cannot call retired consumer"), Calls, BeforeShutdown);
	TestFalse(TEXT("Stopped owner rejects admission"), Owner->Send(Request,
		[&](FHttpRequestPtr, FHttpResponsePtr, bool) { ++Calls; }, [](const FHttpRequestRef&) { return true; }));
	TestEqual(TEXT("Stopped consumers are not invoked"), Calls, BeforeShutdown);

	TSharedPtr<FRequestOwner> Reentrant = MakeShared<FRequestOwner>();
	const TWeakPtr<FRequestOwner> WeakOwner = Reentrant;
	Reentrant->Send(Request, [&](FHttpRequestPtr, FHttpResponsePtr, bool)
	{
		Reentrant->Shutdown();
		Reentrant.Reset();
	}, [](const FHttpRequestRef&) { return true; });
	Request->OnProcessRequestComplete().ExecuteIfBound(Request, nullptr, false);
	TestFalse(TEXT("Callback may stop and release the final external owner"), WeakOwner.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAuthRequestBoundsTest, "NeoStack.NativeChat.Auth.RequestBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAuthRequestBoundsTest::RunTest(const FString&)
{
	double Now = 0;
	const auto Owner = MakeShared<FRequestOwner>([&] { return Now; });
	TArray<FHttpRequestRef> Requests;
	int32 Calls = 0, Sends = 0;
	auto Dispatch = [&](const FHttpRequestRef&) { ++Sends; return true; };
	for (int32 Index = 0; Index < FRequestOwner::MaxOutstanding; ++Index)
	{
		const auto Request = FHttpModule::Get().CreateRequest();
		Requests.Add(Request);
		TestTrue(TEXT("Bounded request admitted"), Owner->Send(Request,
			[&](FHttpRequestPtr, FHttpResponsePtr, bool bOk) { TestFalse(TEXT("Expired request fails"), bOk); ++Calls; }, Dispatch));
	}
	const auto Extra = FHttpModule::Get().CreateRequest();
	TestFalse(TEXT("Over-capacity admission is rejected"), Owner->Send(Extra,
		[&](FHttpRequestPtr, FHttpResponsePtr, bool bOk) { TestFalse(TEXT("Rejection fails"), bOk); ++Calls; }, Dispatch));
	TestEqual(TEXT("Rejected operation never reaches dispatcher"), Sends, FRequestOwner::MaxOutstanding);
	TestEqual(TEXT("Rejection returns one result"), Calls, 1);
	TestEqual(TEXT("Admission remains bounded"), Owner->Num(), FRequestOwner::MaxOutstanding);
	Now = FRequestOwner::MaxLifetimeSeconds + 1;
	Owner->ExpireDue();
	TestEqual(TEXT("Every expired operation completes once"), Calls, FRequestOwner::MaxOutstanding + 1);
	TestTrue(TEXT("Expiry releases all admission and its ticker"), Owner->Num() == 0 && !Owner->HasTicker());
	for (const auto& Request : Requests) TestFalse(TEXT("Expired engine delegate is unbound"), Request->OnProcessRequestComplete().IsBound());

	bool bReentered = false;
	Owner->Send(Extra, [&](FHttpRequestPtr, FHttpResponsePtr, bool)
	{
		bReentered = true;
		Owner->Send(Requests[0], {}, Dispatch);
	}, Dispatch);
	Now += FRequestOwner::MaxLifetimeSeconds + 1;
	Owner->ExpireDue();
	TestTrue(TEXT("Expiry callback may start a new operation"), bReentered && Owner->Num() == 1 && Owner->HasTicker());
	Owner->Shutdown();
	TestFalse(TEXT("Shutdown removes restarted expiry ticker"), Owner->HasTicker());
	return true;
}
}
#endif

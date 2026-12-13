// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatAccountProjects.h"
#include "Gateway/WorkspaceLinkDispatch.h"
#include "Gateway/WorkspaceRequestOwner.h"
#include "HttpModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

namespace NeoStackNativeChat
{
namespace AccountProjectsTestsPrivate
{
FNativeProjectLinkContext TestContext()
{ return {TEXT("user-a"), TEXT("org-a"), TEXT("device-a"), TEXT("workspace-a"), true, false}; }
TSharedRef<FJsonObject> Catalog(const FString& Current, bool bRegistered = true)
{
	auto Result = MakeShared<FJsonObject>(); TArray<TSharedPtr<FJsonValue>> Projects, Workspaces;
	for (const TCHAR* Id : {TEXT("project-a"), TEXT("project-b")})
	{
		auto Row = MakeShared<FJsonObject>(); Row->SetStringField(TEXT("id"), Id); Row->SetStringField(TEXT("name"), FString(Id) + TEXT(" display name"));
		Projects.Add(MakeShared<FJsonValueObject>(Row));
	}
	if (bRegistered)
	{
		auto Row = MakeShared<FJsonObject>(); Row->SetStringField(TEXT("deviceId"), TEXT("device-a")); Row->SetStringField(TEXT("localWorkspaceId"), TEXT("workspace-a"));
		if (Current.IsEmpty()) Row->SetField(TEXT("projectId"), MakeShared<FJsonValueNull>()); else Row->SetStringField(TEXT("projectId"), Current);
		Workspaces.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetArrayField(TEXT("projects"), Projects); Result->SetArrayField(TEXT("workspaces"), Workspaces); return Result;
}
struct FFixture
{
	FNativeProjectLinkContext Context = TestContext();
	TArray<FNativeProjectLinkTransport::FCatalogDone> Reads;
	struct FLink { FString Id; TFunction<bool()> Eligible; FNativeProjectLinkTransport::FLinkDone Done; };
	TArray<FLink> Links;
	TSharedPtr<FNativeAccountProjects> Model;
	FFixture()
	{
		FNativeProjectLinkTransport Transport;
		Transport.ReadContext = [this] { return Context; };
		Transport.Fetch = [this](FNativeProjectLinkTransport::FCatalogDone Done) { Reads.Add(MoveTemp(Done)); };
		Transport.Link = [this](const FString& Id, TFunction<bool()> Eligible, FNativeProjectLinkTransport::FLinkDone Done)
		{ Links.Add({Id, MoveTemp(Eligible), MoveTemp(Done)}); };
		Model = MakeShared<FNativeAccountProjects>(MoveTemp(Transport));
	}
	~FFixture() { if (Model) Model->Shutdown(); Reads.Reset(); Links.Reset(); }
	void Read(TSharedPtr<FJsonObject> Body, bool bOk = true)
	{
		check(!Reads.IsEmpty()); auto Done = MoveTemp(Reads[0]); Reads.RemoveAt(0); Done(bOk, MoveTemp(Body), TEXT("fixture response"));
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountProjectCatalogTest, "NeoStack.NativeChat.Settings.AccountProjects.Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAccountProjectCatalogTest::RunTest(const FString&)
{
	using namespace AccountProjectsTestsPrivate;
	FNativeProjectCatalog Parsed; FString Error; auto Context = TestContext();
	TestTrue(TEXT("Actual catalog shape identifies this device and workspace"), ParseNativeProjectCatalog(Catalog(TEXT("project-b")), Context, Parsed, Error)
		&& Parsed.bWorkspaceRegistered && Parsed.CurrentProjectId == TEXT("project-b") && Parsed.Projects.Num() == 2);
	TestTrue(TEXT("Explicit null is a known unlinked workspace"), ParseNativeProjectCatalog(Catalog(FString()), Context, Parsed, Error)
		&& Parsed.bWorkspaceRegistered && Parsed.CurrentProjectId.IsEmpty());
	TestTrue(TEXT("Absent workspace is distinct from unlink"), ParseNativeProjectCatalog(Catalog(FString(), false), Context, Parsed, Error) && !Parsed.bWorkspaceRegistered);
	Context.DeviceId = TEXT("DEVICE-A");
	TestTrue(TEXT("Opaque device identity is compared exactly"), ParseNativeProjectCatalog(Catalog(TEXT("project-a")), Context, Parsed, Error) && !Parsed.bWorkspaceRegistered);
	Context = TestContext();
	auto Empty = Catalog(FString()); Empty->SetArrayField(TEXT("projects"), {});
	TestTrue(TEXT("No linkable projects is a valid empty state"), ParseNativeProjectCatalog(Empty, Context, Parsed, Error) && Parsed.Projects.IsEmpty());
	TestTrue(TEXT("An unavailable currently linked project is retained, not silently unlinked"), ParseNativeProjectCatalog(Catalog(TEXT("removed-project")), Context, Parsed, Error)
		&& Parsed.CurrentProjectId == TEXT("removed-project"));
	auto DuplicateProject = Catalog(FString());
	auto Values = DuplicateProject->GetArrayField(TEXT("projects"));
	const auto DuplicateValue = Values[0]; Values.Add(DuplicateValue);
	DuplicateProject->SetArrayField(TEXT("projects"), Values);
	auto WrongName = Catalog(FString()); WrongName->GetArrayField(TEXT("projects"))[0]->AsObject()->SetBoolField(TEXT("name"), true);
	auto HugeName = Catalog(FString()); HugeName->GetArrayField(TEXT("projects"))[0]->AsObject()->SetStringField(TEXT("name"), FString::ChrN(513, TEXT('x')));
	for (const auto& Invalid : {MakeShared<FJsonObject>(), DuplicateProject, WrongName, HugeName})
	{
		TestFalse(TEXT("Malformed or duplicate project catalog is rejected wholly"), ParseNativeProjectCatalog(Invalid, Context, Parsed, Error));
		TestTrue(TEXT("Rejected catalog has no partial usable rows"), Parsed.Projects.IsEmpty() && !Parsed.bWorkspaceRegistered);
	}
	auto MissingLink = Catalog(FString()); MissingLink->GetArrayField(TEXT("workspaces"))[0]->AsObject()->RemoveField(TEXT("projectId"));
	TestFalse(TEXT("Missing projectId cannot become a false unlink"), ParseNativeProjectCatalog(MissingLink, Context, Parsed, Error));
	auto InvalidLink = Catalog(FString()); InvalidLink->GetArrayField(TEXT("workspaces"))[0]->AsObject()->SetBoolField(TEXT("projectId"), false);
	TestFalse(TEXT("Wrongly typed current link is not coerced"), ParseNativeProjectCatalog(InvalidLink, Context, Parsed, Error));
	auto Duplicated = Catalog(FString()); auto Workspaces = Duplicated->GetArrayField(TEXT("workspaces"));
	const auto DuplicateWorkspace = Workspaces[0]; Workspaces.Add(DuplicateWorkspace); Duplicated->SetArrayField(TEXT("workspaces"), Workspaces);
	TestFalse(TEXT("Ambiguous matching workspace identity refuses admission"), ParseNativeProjectCatalog(Duplicated, Context, Parsed, Error));
	auto TooLarge = Catalog(FString()); TArray<TSharedPtr<FJsonValue>> Many; Many.Init(MakeShared<FJsonValueNull>(), 513); TooLarge->SetArrayField(TEXT("projects"), Many);
	TestFalse(TEXT("Project count is capped before walking rows"), ParseNativeProjectCatalog(TooLarge, Context, Parsed, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountProjectLifecycleTest, "NeoStack.NativeChat.Settings.AccountProjects.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAccountProjectLifecycleTest::RunTest(const FString&)
{
	using namespace AccountProjectsTestsPrivate;
	FFixture Fixture; auto Model = Fixture.Model;
	TestTrue(TEXT("First context schedules a read only when explicitly reloaded"), Model->ObserveContext() && Fixture.Reads.IsEmpty());
	TestTrue(TEXT("Actual model admits catalog load"), Model->Reload());
	TestTrue(TEXT("Loading cannot offer a stale project mutation"), Model->GetState().IsPending() && !Model->CanApply() && Fixture.Links.IsEmpty());
	Fixture.Read(Catalog(TEXT("project-a")));
	TestTrue(TEXT("Fresh catalog sets confirmed current link"), Model->GetState().bCurrentSnapshot && Model->GetState().Catalog.CurrentProjectId == TEXT("project-a"));
	TestTrue(TEXT("Selecting a project changes only a local draft"), Model->Select(TEXT("project-b")) && Model->CanApply() && Fixture.Links.IsEmpty()
		&& Model->GetState().Catalog.CurrentProjectId == TEXT("project-a"));
	TestTrue(TEXT("Explicit link rechecks the current catalog"), Model->ApplySelection() && Fixture.Reads.Num() == 1 && Fixture.Links.IsEmpty());
	Fixture.Read(Catalog(TEXT("project-a")));
	if (!TestEqual(TEXT("Checked membership dispatches one exact project ID"), Fixture.Links.Num(), 1)) return false;
	TestTrue(TEXT("Request has current eligibility and does not optimistically change link"), Fixture.Links[0].Eligible()
		&& Fixture.Links[0].Id == TEXT("project-b") && Model->GetState().Catalog.CurrentProjectId == TEXT("project-a"));
	Fixture.Links[0].Done(true, FString());
	TestTrue(TEXT("HTTP success still requires authoritative readback"), Model->GetState().Stage == ENativeProjectLinkStage::Verifying && !Model->GetState().bCurrentSnapshot);
	Fixture.Read(Catalog(TEXT("project-b")));
	TestTrue(TEXT("Matching readback confirms the new link"), Model->GetState().bCurrentSnapshot && !Model->GetState().bUnconfirmed
		&& Model->GetState().Catalog.CurrentProjectId == TEXT("project-b") && !Model->CanApply());
	Model->Select(FString()); Model->ApplySelection(); Fixture.Read(Catalog(TEXT("project-b")));
	if (!TestEqual(TEXT("Unlink dispatches once after recheck"), Fixture.Links.Num(), 2)) return false;
	TestTrue(TEXT("Explicit empty ID reaches shared unlink contract"), Fixture.Links[1].Id.IsEmpty());
	Fixture.Links[1].Done(false, TEXT("fixture network failure"));
	TestTrue(TEXT("Failed response retains last observed link and disables blind retry"), Model->GetState().bUnconfirmed && !Model->CanApply()
		&& Model->GetState().Catalog.CurrentProjectId == TEXT("project-b"));
	Model->Reload(); Fixture.Read(Catalog(FString()));
	TestTrue(TEXT("Reload reconciles an unconfirmed unlink that actually succeeded"), Model->GetState().bCurrentSnapshot && !Model->GetState().bUnconfirmed && Model->GetState().Catalog.CurrentProjectId.IsEmpty());
	Model->Select(TEXT("project-a")); Model->ApplySelection();
	auto Removed = Catalog(FString()); Removed->SetArrayField(TEXT("projects"), {}); Fixture.Read(Removed);
	TestEqual(TEXT("Project removed after selection never receives a POST"), Fixture.Links.Num(), 2);
	TestFalse(TEXT("Removed selection requires fresh load"), Model->GetState().bCurrentSnapshot);
	Model->Reload(); Model->Timeout();
	TestTrue(TEXT("Finite timeout exits pending state"), !Model->GetState().IsPending() && !Model->CanApply());
	Model->Reload(); Fixture.Read(Catalog(TEXT("project-a")));
	TestTrue(TEXT("Late timed-out list cannot finish a newer load"), Model->GetState().IsPending());
	Fixture.Read(Catalog(TEXT("project-b")));
	Model->Select(TEXT("project-a")); Model->ApplySelection(); Fixture.Read(Catalog(TEXT("project-b")));
	if (!TestEqual(TEXT("A second checked link is pending"), Fixture.Links.Num(), 3)) return false;
	Fixture.Context.OrganizationId = TEXT("org-b");
	TestFalse(TEXT("Delayed dispatch guard rejects changed organization even before UI refresh"), Fixture.Links[2].Eligible());
	Model->ObserveContext(); Model->Reload();
	Fixture.Links[2].Done(true, FString());
	TestTrue(TEXT("Old link completion cannot change the new organization's pending load"), Model->GetState().Stage == ENativeProjectLinkStage::Loading && !Model->GetState().bHasSnapshot);
	Fixture.Read(Catalog(TEXT("project-b")));
	Model->Select(TEXT("project-a")); Model->ApplySelection(); Fixture.Read(Catalog(TEXT("project-b")));
	if (!TestEqual(TEXT("Close fixture holds an admitted link"), Fixture.Links.Num(), 4)) return false;
	Model->Shutdown();
	TestFalse(TEXT("Close invalidates queued dispatch eligibility"), Fixture.Links[3].Eligible());
	Fixture.Links[3].Done(true, FString());
	TestTrue(TEXT("Late completion after close neither publishes nor schedules readback"), !Model->GetState().bHasSnapshot && Fixture.Reads.IsEmpty());

	FFixture Reentrant;
	Reentrant.Model->ObserveContext(); Reentrant.Model->Reload(); Reentrant.Read(Catalog(TEXT("project-a")));
	Reentrant.Model->Select(TEXT("project-b"));
	Reentrant.Model->OnChanged.AddLambda([&] { if (Reentrant.Model->GetState().Stage == ENativeProjectLinkStage::Checking) Reentrant.Model->Shutdown(); });
	Reentrant.Model->ApplySelection();
	TestTrue(TEXT("Close during pending notification happens before transport admission"), Reentrant.Reads.IsEmpty() && Reentrant.Links.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountProjectBearerTest, "NeoStack.NativeChat.Settings.AccountProjects.DelayedBearer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAccountProjectBearerTest::RunTest(const FString&)
{
	using namespace AccountProjectsTestsPrivate;
	using namespace NeoStackWorkspaceLink;
	for (int32 Case = 0; Case < 5; ++Case)
	{
		FAccountIdentity Current{TEXT("user-a"), TEXT("org-a"), true};
		FCompletion Bearer;
		int32 Dispatched = 0, Failed = 0; bool bEligible = true;
		AwaitBearer([&](FCompletion Done) { Bearer = MoveTemp(Done); }, [&] { return Current; }, [&] { return bEligible; },
			[&](const FString&) { ++Dispatched; }, [&](bool, const FString&) { ++Failed; });
		TestTrue(TEXT("Actual shared dispatch helper waits for bearer without sending"), !!Bearer && Dispatched == 0);
		if (Case == 1) Current.UserId = TEXT("user-b");
		if (Case == 2) Current.OrganizationId = TEXT("org-b");
		if (Case == 3) Current.bSignedIn = false;
		if (Case == 4) bEligible = false;
		Bearer(true, TEXT("dummy-fixture-token"));
		TestEqual(TEXT("Only unchanged signed-in identity and eligible operation reaches HTTP dispatch"), Dispatched, Case == 0 ? 1 : 0);
		TestEqual(TEXT("Stale bearer callback fails without mutation"), Failed, Case == 0 ? 0 : 1);
	}
	int32 Reads = 0, Sends = 0;
	AwaitBearer([](FCompletion Done) { Done(true, TEXT("dummy-fixture-token")); }, [&] { ++Reads; return FAccountIdentity(); }, {},
		[&](const FString&) { ++Sends; }, [](bool, const FString&) {});
	TestTrue(TEXT("Omitted optional guard preserves existing caller behavior"), Reads == 0 && Sends == 1);
	FString Message = TEXT("HTTP 403"), Code;
	TestTrue(TEXT("Bounded structured gateway error preserves state-specific recovery"), ReadFailurePayload(TEXT("{\"error\":\"Workspace is not registered\",\"code\":\"WORKSPACE_NOT_FOUND\"}"), Message, Code)
		&& Message == TEXT("Workspace is not registered") && Code == TEXT("WORKSPACE_NOT_FOUND"));
	Message = TEXT("HTTP 500"); Code.Reset();
	TestFalse(TEXT("Excessively nested error cannot reach recursive DOM destruction"), ReadFailurePayload(FString::ChrN(17, TEXT('[')) + FString::ChrN(17, TEXT(']')), Message, Code));
	TestTrue(TEXT("Refused payload retains generic status without raw-body disclosure"), Message == TEXT("HTTP 500") && Code.IsEmpty());
	ReadFailurePayload(TEXT("{\"error\":true,\"code\":401}"), Message, Code);
	TestTrue(TEXT("Wrongly typed errors are not coerced into recovery codes"), Message == TEXT("HTTP 500") && Code.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountProjectRequestOwnerTest, "NeoStack.NativeChat.Settings.AccountProjects.RequestOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAccountProjectRequestOwnerTest::RunTest(const FString&)
{
	using namespace AccountProjectsTestsPrivate;
	using namespace NeoStackWorkspaceLink;
	const auto Owner = MakeShared<FRequestOwner>();
	int32 Completed = 0;
	const auto State = Owner->Begin([&](const FRequestResult&) { ++Completed; TestEqual(TEXT("Retire before user callback"), Owner->Num(), 0); });
	if (!TestTrue(TEXT("Request admitted before bearer or HTTP work"), State && Owner->Num() == 1)) return false;
	const auto Http = FHttpModule::Get().CreateRequest(); // Inert: never ProcessRequest, no URL or network.
	TestTrue(TEXT("Real engine request is attached before dispatch"), Owner->Attach(State.ToSharedRef(), Http));
	Http->OnProcessRequestComplete().BindLambda([&](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
	{ Owner->Finish(State.ToSharedRef(), {MoveTemp(Response), bConnected, {}, {}}); });
	Http->OnProcessRequestComplete().ExecuteIfBound(Http, nullptr, false);
	TestTrue(TEXT("Inline completion retires callback and request exactly once"), Completed == 1 && !State->IsActive()
		&& !Http->OnProcessRequestComplete().IsBound() && Owner->Num() == 0);
	TestFalse(TEXT("ProcessRequest false after inline completion cannot deliver twice"), Owner->Finish(State.ToSharedRef(), {nullptr, false, TEXT("start refused"), {}}));
	const auto FailedStart = Owner->Begin([&](const FRequestResult& Result) { ++Completed; TestTrue(TEXT("Admission failure is preserved"), Result.Error == TEXT("start refused")); });
	Owner->Finish(FailedStart.ToSharedRef(), {nullptr, false, TEXT("start refused"), {}});
	TestEqual(TEXT("A start refusal completes without a UI timeout"), Completed, 2);

	TArray<TSharedPtr<FRequestOwner::FRequest>> Tickets;
	for (int32 I = 0; I < FRequestOwner::MaxOutstanding; ++I) Tickets.Add(Owner->Begin([](const FRequestResult&) {}));
	TestFalse(TEXT("Repeated reloads cannot accumulate unbounded bearer or HTTP requests"), Owner->Begin([](const FRequestResult&) {}).IsValid());
	Owner->Finish(Tickets[0].ToSharedRef(), {});
	TestTrue(TEXT("A retired request makes room for the next load"), Owner->Begin([](const FRequestResult&) {}).IsValid());
	Owner->Shutdown();
	TestEqual(TEXT("Shutdown retires all pending operations"), Owner->Num(), 0);
	TestFalse(TEXT("Stopped owner rejects admission"), Owner->Begin([](const FRequestResult&) {}).IsValid());

	const auto Waiting = MakeShared<FRequestOwner>();
	FCompletion Bearer;
	int32 Sends = 0, UserCallbacks = 0;
	TSharedPtr<int32> Marker = MakeShared<int32>(1); const TWeakPtr<int32> WeakMarker = Marker;
	const auto Pending = Waiting->Begin([Marker, &UserCallbacks](const FRequestResult&) { ++UserCallbacks; });
	Waiting->AwaitBearer(Pending.ToSharedRef(), [&](FCompletion Callback) { Bearer = MoveTemp(Callback); },
		[Marker, &Sends](bool, const FString&) { ++Sends; });
	Marker.Reset();
	TestTrue(TEXT("Admitted request owns delayed callbacks"), WeakMarker.IsValid());
	Waiting->Shutdown();
	TestFalse(TEXT("Shutdown releases both native completion and bearer continuation"), WeakMarker.IsValid());
	Bearer(true, TEXT("dummy-fixture-token"));
	TestTrue(TEXT("Shutdown before delayed bearer neither sends nor publishes"), Sends == 0 && UserCallbacks == 0);

	const auto Canceling = MakeShared<FRequestOwner>();
	const auto CancelState = Canceling->Begin([&](const FRequestResult&) { ++UserCallbacks; });
	const auto CancelHttp = FHttpModule::Get().CreateRequest();
	Canceling->Attach(CancelState.ToSharedRef(), CancelHttp);
	CancelHttp->OnProcessRequestComplete().BindLambda([&](FHttpRequestPtr, FHttpResponsePtr, bool) { ++UserCallbacks; });
	Canceling->Shutdown();
	TestTrue(TEXT("Shutdown unbinds the actual engine delegate before canceling"), !CancelHttp->OnProcessRequestComplete().IsBound() && !CancelState->IsActive());
	CancelHttp->OnProcessRequestComplete().ExecuteIfBound(CancelHttp, nullptr, false);
	TestEqual(TEXT("Canceled engine request cannot publish a late result"), UserCallbacks, 0);

	const auto Reentrant = MakeShared<FRequestOwner>();
	const auto Last = Reentrant->Begin([&](const FRequestResult&) { Reentrant->Shutdown(); });
	TestTrue(TEXT("Completion can synchronously shut down its owner"), Reentrant->Finish(Last.ToSharedRef(), {}));
	TestTrue(TEXT("Reentrant shutdown leaves no pending callbacks or new admission"), Reentrant->Num() == 0 && !Reentrant->Begin([](const FRequestResult&) {}));

	double Clock = 100;
	const auto Expiring = MakeShared<FRequestOwner>([&] { return Clock; });
	FCompletion LateBearer;
	int32 ExpiredCallbacks = 0, ExpiredSends = 0;
	TSharedPtr<int32> Held = MakeShared<int32>(1); const TWeakPtr<int32> WeakHeld = Held;
	const auto Overdue = Expiring->Begin([&, Held](const FRequestResult& Result)
	{
		++ExpiredCallbacks;
		TestTrue(TEXT("Overdue bearer retires its slot and reports auth timeout before notification"), Expiring->Num() == 0 && Result.Code == TEXT("AUTH_TIMEOUT"));
	});
	Expiring->AwaitBearer(Overdue.ToSharedRef(), [&](FCompletion Callback) { LateBearer = MoveTemp(Callback); },
		[&, Held](bool, const FString&) { ++ExpiredSends; });
	Held.Reset();
	TestTrue(TEXT("Outstanding bearer starts a demand-owned expiry ticker"), Expiring->HasExpiryTicker());
	Clock = 129; Expiring->ExpireDue();
	TestTrue(TEXT("Unexpired request retains its deadline and continuation"), Overdue->IsActive() && WeakHeld.IsValid() && ExpiredCallbacks == 0);
	Clock = 130; Expiring->ExpireDue();
	TestTrue(TEXT("Finite owner deadline releases both callback captures and the idle ticker"), !Overdue->IsActive() && !WeakHeld.IsValid()
		&& ExpiredCallbacks == 1 && !Expiring->HasExpiryTicker());
	LateBearer(true, TEXT("dummy-fixture-token"));
	TestEqual(TEXT("Expired bearer cannot dispatch when authentication eventually returns"), ExpiredSends, 0);
	Expiring->ExpireDue();
	TestEqual(TEXT("Expiry publishes only once"), ExpiredCallbacks, 1);
	TSharedPtr<FRequestOwner::FRequest> Replacement;
	Expiring->Begin([&](const FRequestResult&) { Replacement = Expiring->Begin([](const FRequestResult&) {}); });
	TestTrue(TEXT("New admission restarts expiry after idle"), Expiring->HasExpiryTicker());
	Clock = 160; Expiring->ExpireDue();
	TestTrue(TEXT("A callback can admit fresh work without expiring it in the old due batch"), Replacement && Replacement->IsActive()
		&& Expiring->Num() == 1 && Expiring->HasExpiryTicker());
	Expiring->Shutdown();
	TestFalse(TEXT("Shutdown removes a restarted expiry ticker"), Expiring->HasExpiryTicker());
	const auto BeforePump = MakeShared<FRequestOwner>([&] { return Clock; });
	FCompletion BeforePumpBearer;
	const auto BeforePumpState = BeforePump->Begin([&](const FRequestResult& Result) { TestEqual(TEXT("Delayed bearer enforces expiry before the next ticker"), Result.Code, FString(TEXT("AUTH_TIMEOUT"))); });
	BeforePump->AwaitBearer(BeforePumpState.ToSharedRef(), [&](FCompletion Callback) { BeforePumpBearer = MoveTemp(Callback); },
		[&](bool, const FString&) { ++ExpiredSends; });
	Clock += FRequestOwner::MaxLifetimeSeconds;
	BeforePumpBearer(true, TEXT("dummy-fixture-token"));
	TestTrue(TEXT("Overdue bearer cannot use the gap before the ticker to dispatch"), ExpiredSends == 0 && !BeforePumpState->IsActive()
		&& BeforePump->Num() == 0 && !BeforePump->HasExpiryTicker());
	BeforePump->Shutdown();

	const auto PostOwner = MakeShared<FRequestOwner>([&] { return Clock; });
	bool bUnknownOutcome = false;
	const auto PostState = PostOwner->Begin([&](const FRequestResult& Result)
	{
		bUnknownOutcome = Result.Code == TEXT("REQUEST_TIMEOUT") && Result.Error.Contains(TEXT("outcome is unknown"));
		PostOwner->Shutdown();
	});
	const auto PostHttp = FHttpModule::Get().CreateRequest(); // Still inert; no POST is sent.
	PostOwner->Attach(PostState.ToSharedRef(), PostHttp);
	PostHttp->OnProcessRequestComplete().BindLambda([&](FHttpRequestPtr, FHttpResponsePtr, bool) { ++ExpiredSends; });
	Clock += FRequestOwner::MaxLifetimeSeconds; PostOwner->ExpireDue();
	TestTrue(TEXT("Expiring an attached request unbinds/cancels before reentrant shutdown and preserves unknown outcome"), bUnknownOutcome
		&& !PostHttp->OnProcessRequestComplete().IsBound() && !PostState->IsActive() && PostOwner->Num() == 0 && !PostOwner->HasExpiryTicker());
	PostHttp->OnProcessRequestComplete().ExecuteIfBound(PostHttp, nullptr, false);
	TestEqual(TEXT("Timed-out attached request cannot report late success"), ExpiredSends, 0);
	return true;
}
}
#endif

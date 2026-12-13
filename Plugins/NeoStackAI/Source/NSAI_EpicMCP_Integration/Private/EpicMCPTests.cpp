// Copyright 2026 Betide Studio. All Rights Reserved.
//
// NeoStack.EpicMCP.* automation tests. Self-seeding; every test that needs Epic's
// ModelContextProtocol module warns "Not exercised" and passes when it is absent.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EpicMCPBridgeTool.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EpicMCPCommon.h"
#include "EpicMCPConsumer.h"
#include "EpicMCPPublisher.h"
#include "EpicMCPSkillResourceProvider.h"
#include "EpicMCPStatus.h"
#include "HttpModule.h"
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolTool.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "MCPServer.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolResources.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSession.h"
#include "ModelContextProtocolToolLibrary.h"
#include "NSAIEpicMCPSettings.h"
#include "Skills/NeoStackSkillRegistry.h"
#include "Tools/UEToolsetsBridgePolicy.h"
#include "UObject/StrongObjectPtr.h"

namespace NSAIEpicMCPTest
{
	struct FProbe
	{
		bool bDone = false;
		TSharedPtr<FJsonObject> Object;
		FModelContextProtocolToolResult EpicResult;
	};

	IModelContextProtocolModule* ModuleOrWarn(FAutomationTestBase& Test)
	{
		IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
		if (!Module)
		{
			Test.AddWarning(TEXT("Not exercised: ModelContextProtocol module not loaded (enable the experimental ModelContextProtocol plugin)."));
		}
		return Module;
	}

	/** Minimal Epic tool used to provoke AddTool's duplicate-name rejection. */
	struct FDuplicateNameTool : IModelContextProtocolTool
	{
		FString Name;
		explicit FDuplicateNameTool(const FString& InName) : Name(InName) {}
		virtual FString GetName() const override { return Name; }
		virtual FString GetDescription() const override { return TEXT("NeoStack test duplicate"); }
		virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>&) override
		{
			return UE::ModelContextProtocol::MakeTextResult(TEXT("duplicate"));
		}
	};

	/**
	 * Exact access-refusal sentences emitted by the entitlement client; substring
	 * matching would collide with genuine failures.
	 */
	bool LooksLikeEntitlementRefusal(const FString& Text)
	{
		static const TCHAR* Markers[] = {
			TEXT("NeoStack is still verifying access for this editor session"),
			TEXT("NeoStack could not be reached to verify access"),
			TEXT("NeoStack access is unavailable"),
			TEXT("NeoStack has not finished resolving access for this editor session"),
		};
		for (const TCHAR* Marker : Markers)
		{
			if (Text.Contains(Marker))
			{
				return true;
			}
		}
		return false;
	}
}

DEFINE_LATENT_AUTOMATION_COMMAND_THREE_PARAMETER(
	FNSAIEpicMCPWaitProbe,
	TSharedPtr<NSAIEpicMCPTest::FProbe>, Probe,
	double, Deadline,
	TFunction<void()>, OnDone);

bool FNSAIEpicMCPWaitProbe::Update()
{
	if (!Probe->bDone && FPlatformTime::Seconds() < Deadline)
	{
		return false;
	}
	OnDone();
	return true;
}

// ---------------------------------------------------------------------------
// PublishIsOptIn
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPPublishIsOptInTest,
	"NeoStack.EpicMCP.PublishIsOptIn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPPublishIsOptInTest::RunTest(const FString&)
{
	IModelContextProtocolModule* Module = NSAIEpicMCPTest::ModuleOrWarn(*this);
	if (!Module)
	{
		return true;
	}
	FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
	if (Publisher.IsPublishEnabled())
	{
		AddWarning(TEXT("Not exercised: publishing is enabled in this session (setting or session override), so the opt-in default cannot be observed."));
		return true;
	}

	const int32 Before = Module->GetTools().Num();
	Publisher.Initialize(); // idempotent when already initialized
	TestEqual(TEXT("Initialize with publishing off adds no Epic tools"), Module->GetTools().Num(), Before);
	TestEqual(TEXT("No NeoStack tool is published"), Publisher.GetPublishedCount(), 0);
	for (const FString& Key : FEpicMCPPublisher::GetKnownSourceKeys())
	{
		TestFalse(*FString::Printf(TEXT("%s is not served by Epic"), *FEpicMCPPublisher::PublishedNameForKey(Key)),
			Module->FindTool(FEpicMCPPublisher::PublishedNameForKey(Key)).IsValid());
	}
	const UNSAIEpicMCPSettings* Settings = UNSAIEpicMCPSettings::Get();
	TestTrue(TEXT("Settings object exists"), Settings != nullptr);
	return true;
}

// ---------------------------------------------------------------------------
// PublishRoundTrip
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPPublishRoundTripTest,
	"NeoStack.EpicMCP.PublishRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPPublishRoundTripTest::RunTest(const FString&)
{
	IModelContextProtocolModule* Module = NSAIEpicMCPTest::ModuleOrWarn(*this);
	if (!Module)
	{
		return true;
	}
	FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
	Publisher.Unpublish();

	TArray<FEpicMCPPublishRejection> Rejected;
	const TArray<FString> Added = Publisher.Publish({ TEXT("execute_script") }, Rejected);
	TestTrue(TEXT("neostack_execute_script published"), Added.Contains(TEXT("neostack_execute_script")));
	for (const FEpicMCPPublishRejection& Rejection : Rejected)
	{
		AddError(FString::Printf(TEXT("Unexpected rejection %s: %s"), *Rejection.Name, *Rejection.Reason));
	}

	const TSharedPtr<IModelContextProtocolTool> Tool = Module->FindTool(TEXT("neostack_execute_script"));
	if (!TestTrue(TEXT("FindTool resolves the published adapter"), Tool.IsValid()))
	{
		Publisher.Unpublish();
		return true;
	}
	TestEqual(TEXT("Published adapter is classified neostack"), NSAIEpicMCPConsumer::ClassifySource(TEXT("neostack_execute_script")), FString(TEXT("neostack")));
	const TSharedPtr<FJsonObject> Schema = Tool->GetInputJsonSchema();
	TestTrue(TEXT("Adapter carries the execute_script schema"), Schema.IsValid() && Schema->HasField(TEXT("properties")) && Schema->GetObjectField(TEXT("properties"))->HasField(TEXT("script")));

	TSharedPtr<NSAIEpicMCPTest::FProbe> Probe = MakeShared<NSAIEpicMCPTest::FProbe>();
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("script"), TEXT("return 1+1"));
	const FModelContextProtocolToolRequestId RequestId(MakeShared<FJsonValueString>(TEXT("nsai-roundtrip-1")));
	Tool->RunAsync(RequestId, Params, [Probe](const FModelContextProtocolToolResult& Result)
	{
		Probe->EpicResult = Result;
		Probe->bDone = true;
	});

	ADD_LATENT_AUTOMATION_COMMAND(FNSAIEpicMCPWaitProbe(Probe, FPlatformTime::Seconds() + 60.0, [this, Probe, Module]()
	{
		if (!Probe->bDone)
		{
			AddError(TEXT("neostack_execute_script did not complete within 60 seconds."));
		}
		else
		{
			TSharedRef<FJsonObject> Normalized = MakeShared<FJsonObject>();
			NSAIEpicMCP::NormalizeEpicResult(Probe->EpicResult, Normalized);
			bool bIsError = false;
			Normalized->TryGetBoolField(TEXT("is_error"), bIsError);
			const FString Text = Normalized->GetStringField(TEXT("text"));
			if (bIsError && NSAIEpicMCPTest::LooksLikeEntitlementRefusal(Text))
			{
				AddWarning(FString::Printf(TEXT("Not exercised: execute_script refused by entitlement gate: %s"), *Text));
			}
			else
			{
				TestFalse(TEXT("Round trip is not an error"), bIsError);
				TestTrue(TEXT("Result carries [return] 2"), Text.Contains(TEXT("[return] 2")));
			}
		}
		FEpicMCPPublisher::Get().Unpublish();
		TestFalse(TEXT("Unpublish removes the adapter"), Module->FindTool(TEXT("neostack_execute_script")).IsValid());
	}));
	return true;
}

// ---------------------------------------------------------------------------
// PublishSurvivesRefreshTools
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPPublishSurvivesRefreshTest,
	"NeoStack.EpicMCP.PublishSurvivesRefreshTools",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPPublishSurvivesRefreshTest::RunTest(const FString&)
{
	IModelContextProtocolModule* Module = NSAIEpicMCPTest::ModuleOrWarn(*this);
	if (!Module)
	{
		return true;
	}
	FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
	Publisher.Initialize();
	Publisher.Unpublish();

	TArray<FEpicMCPPublishRejection> Rejected;
	const TArray<FString> Added = Publisher.Publish({ TEXT("help"), TEXT("status") }, Rejected);
	TestEqual(TEXT("Two tools published"), Added.Num(), 2);

	// Console command path: Tools.Reset() then OnRefreshTools broadcast.
	Module->RefreshTools();
	TestTrue(TEXT("neostack_help re-added after RefreshTools"), Module->FindTool(TEXT("neostack_help")).IsValid());
	TestTrue(TEXT("neostack_status re-added after RefreshTools"), Module->FindTool(TEXT("neostack_status")).IsValid());
	TestEqual(TEXT("Publisher still tracks both"), Publisher.GetPublishedCount(), 2);

	const int32 Removed = Publisher.Unpublish();
	TestEqual(TEXT("Both removed"), Removed, 2);
	TestFalse(TEXT("neostack_help gone"), Module->FindTool(TEXT("neostack_help")).IsValid());
	return true;
}

// ---------------------------------------------------------------------------
// PublishedNamesAreValidAndUnique
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPPublishedNamesTest,
	"NeoStack.EpicMCP.PublishedNamesAreValidAndUnique",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPPublishedNamesTest::RunTest(const FString&)
{
	for (const FString& Key : FEpicMCPPublisher::GetKnownSourceKeys())
	{
		const FString Name = FEpicMCPPublisher::PublishedNameForKey(Key);
		TestTrue(*FString::Printf(TEXT("%s passes ValidateToolName"), *Name),
			UE::ModelContextProtocol::ValidateToolName(Name) == UE::ModelContextProtocol::EToolNameValidation::Valid);
		TestTrue(*FString::Printf(TEXT("%s carries the neostack_ prefix"), *Name), Name.StartsWith(TEXT("neostack_")));
	}

	IModelContextProtocolModule* Module = NSAIEpicMCPTest::ModuleOrWarn(*this);
	if (!Module)
	{
		return true;
	}
	FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
	Publisher.Unpublish();

	TArray<FEpicMCPPublishRejection> Rejected;
	const TArray<FString> Added = Publisher.Publish(FEpicMCPPublisher::GetKnownSourceKeys(), Rejected);
	TestEqual(TEXT("Every known key publishes"), Added.Num(), FEpicMCPPublisher::GetKnownSourceKeys().Num());
	TestEqual(TEXT("No rejections on a clean publish"), Rejected.Num(), 0);

	// Second publish of the same keys: NeoStack rejects before reaching Epic.
	Rejected.Reset();
	const TArray<FString> AddedAgain = Publisher.Publish({ TEXT("help") }, Rejected);
	TestEqual(TEXT("Re-publish adds nothing"), AddedAgain.Num(), 0);
	TestTrue(TEXT("Re-publish is reported as rejected"), Rejected.Num() == 1 && Rejected[0].Reason.Contains(TEXT("already published")));

	// Unknown key is rejected with the known-key list in the reason.
	Rejected.Reset();
	Publisher.Publish({ TEXT("not_a_key") }, Rejected);
	TestTrue(TEXT("Unknown key rejected"), Rejected.Num() == 1 && Rejected[0].Reason.Contains(TEXT("unknown source key")));

	// Epic-side duplicate: AddTool refuses a second tool with an existing name (case-insensitive).
	AddExpectedMessage(TEXT("is already registered"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, /*IsRegex*/ false);
	const TSharedRef<NSAIEpicMCPTest::FDuplicateNameTool> Duplicate = MakeShared<NSAIEpicMCPTest::FDuplicateNameTool>(TEXT("NEOSTACK_HELP"));
	TestFalse(TEXT("Epic refuses a case-insensitive duplicate"), Module->AddTool(Duplicate));

	Publisher.Unpublish();
	for (const FString& Key : FEpicMCPPublisher::GetKnownSourceKeys())
	{
		TestFalse(*FString::Printf(TEXT("%s removed"), *Key), Module->FindTool(FEpicMCPPublisher::PublishedNameForKey(Key)).IsValid());
	}
	return true;
}

// ---------------------------------------------------------------------------
// ConsumerPolicyFailClosed
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPConsumerPolicyTest,
	"NeoStack.EpicMCP.ConsumerPolicyFailClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPConsumerPolicyTest::RunTest(const FString&)
{
	const UNSAIEpicMCPSettings* Settings = UNSAIEpicMCPSettings::Get();
	if (!TestTrue(TEXT("Settings CDO exists"), Settings != nullptr))
	{
		return true;
	}
	// Defaults as constructed (a user may have edited the config; assert the shipped defaults directly).
	const TArray<FString> Allowed = { TEXT("list_toolsets"), TEXT("describe_toolset") };
	const TArray<FString> Blocked = { TEXT("call_tool"), TEXT("*neostack*"), TEXT("*execute_script*"), TEXT("*ue_toolsets*") };
	FString Reason;

	TestFalse(TEXT("call_tool denied"), NSAIEpicMCPConsumer::IsCallAllowedWith(TEXT("call_tool"), Allowed, Blocked, Reason));
	TestTrue(TEXT("call_tool denial names ue_toolsets"), Reason.Contains(TEXT("ue_toolsets")));
	TestFalse(TEXT("Call_Tool (mixed case) denied"), NSAIEpicMCPConsumer::IsCallAllowedWith(TEXT("Call_Tool"), Allowed, Blocked, Reason));
	TestFalse(TEXT("neostack_execute_script denied (block wins)"), NSAIEpicMCPConsumer::IsCallAllowedWith(TEXT("neostack_execute_script"), { TEXT("*") }, Blocked, Reason));
	TestTrue(TEXT("list_toolsets allowed"), NSAIEpicMCPConsumer::IsCallAllowedWith(TEXT("list_toolsets"), Allowed, Blocked, Reason));
	TestTrue(TEXT("describe_toolset allowed"), NSAIEpicMCPConsumer::IsCallAllowedWith(TEXT("describe_toolset"), Allowed, Blocked, Reason));
	TestFalse(TEXT("Tool-library function denied by default"), NSAIEpicMCPConsumer::IsCallAllowedWith(TEXT("NsaiEcho"), Allowed, Blocked, Reason));
	TestFalse(TEXT("Empty allow list denies"), NSAIEpicMCPConsumer::IsCallAllowedWith(TEXT("list_toolsets"), {}, {}, Reason));

	TestTrue(TEXT("Shipped defaults allow list_toolsets"), Settings->AllowedEpicToolCalls.Contains(TEXT("list_toolsets")));
	TestTrue(TEXT("Shipped defaults block call_tool"), Settings->BlockedEpicToolCalls.Contains(TEXT("call_tool")));
	TestFalse(TEXT("Publishing defaults off"), Settings->bPublishNeoStackTools);

	// Single-flight: while the shared guard is held, the consumer refuses before touching Epic.
	if (NSAIEpicMCPTest::ModuleOrWarn(*this))
	{
		const bool bAcquired = UE::NeoStack::ToolsetsBridge::TryAcquireExecutionGuard();
		TestTrue(TEXT("Guard acquired for the test"), bAcquired);
		TSharedPtr<NSAIEpicMCPTest::FProbe> Probe = MakeShared<NSAIEpicMCPTest::FProbe>();
		NSAIEpicMCPConsumer::Call(TEXT("list_toolsets"), nullptr, 5.0f, [Probe](const TSharedRef<FJsonObject>& Result)
		{
			Probe->Object = Result;
			Probe->bDone = true;
		});
		if (bAcquired)
		{
			UE::NeoStack::ToolsetsBridge::ReleaseExecutionGuard();
		}
		TestTrue(TEXT("Guarded call completes inline"), Probe->bDone);
		if (Probe->bDone && Probe->Object.IsValid())
		{
			bool bOk = true;
			Probe->Object->TryGetBoolField(TEXT("ok"), bOk);
			TestFalse(TEXT("Guarded call is refused"), bOk);
			TestTrue(TEXT("Refusal names the recursion guard"), Probe->Object->GetStringField(TEXT("error")).Contains(TEXT("recursive")));
		}
	}

	// Empty tool name.
	{
		TSharedPtr<NSAIEpicMCPTest::FProbe> Probe = MakeShared<NSAIEpicMCPTest::FProbe>();
		NSAIEpicMCPConsumer::Call(FString(), nullptr, 5.0f, [Probe](const TSharedRef<FJsonObject>& Result)
		{
			Probe->Object = Result;
			Probe->bDone = true;
		});
		TestTrue(TEXT("Empty tool name completes inline"), Probe->bDone);
		if (Probe->Object.IsValid())
		{
			bool bOk = true;
			Probe->Object->TryGetBoolField(TEXT("ok"), bOk);
			TestFalse(TEXT("Empty tool name is refused"), bOk);
		}
	}
	return true;
}

// ---------------------------------------------------------------------------
// ConsumerCallListToolsets
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPConsumerCallListToolsetsTest,
	"NeoStack.EpicMCP.ConsumerCallListToolsets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPConsumerCallListToolsetsTest::RunTest(const FString&)
{
	IModelContextProtocolModule* Module = NSAIEpicMCPTest::ModuleOrWarn(*this);
	if (!Module)
	{
		return true;
	}
	if (!Module->FindTool(NSAIEpicMCP::ListToolsetsName).IsValid())
	{
		AddWarning(TEXT("Not exercised: Epic's list_toolsets meta tool is not registered (tool search disabled or ToolsetRegistry adapters not set up)."));
		return true;
	}
	const TSharedRef<FJsonObject> Listed = NSAIEpicMCPConsumer::List(false);
	TestTrue(TEXT("list reports ok"), Listed->GetBoolField(TEXT("ok")));
	const TSharedRef<FJsonObject> Described = NSAIEpicMCPConsumer::Describe(NSAIEpicMCP::ListToolsetsName);
	TestTrue(TEXT("describe reports ok"), Described->GetBoolField(TEXT("ok")));
	TestEqual(TEXT("list_toolsets is epic_meta"), Described->GetStringField(TEXT("source")), FString(TEXT("epic_meta")));
	TestTrue(TEXT("describe carries an object input schema"),
		Described->HasField(TEXT("input_schema")) && Described->GetObjectField(TEXT("input_schema"))->GetStringField(TEXT("type")) == TEXT("object"));

	TSharedPtr<NSAIEpicMCPTest::FProbe> Probe = MakeShared<NSAIEpicMCPTest::FProbe>();
	NSAIEpicMCPConsumer::Call(NSAIEpicMCP::ListToolsetsName, nullptr, 20.0f, [Probe](const TSharedRef<FJsonObject>& Result)
	{
		Probe->Object = Result;
		Probe->bDone = true;
	});
	ADD_LATENT_AUTOMATION_COMMAND(FNSAIEpicMCPWaitProbe(Probe, FPlatformTime::Seconds() + 30.0, [this, Probe]()
	{
		if (!Probe->bDone || !Probe->Object.IsValid())
		{
			AddError(TEXT("list_toolsets call did not complete."));
			return;
		}
		bool bOk = false;
		Probe->Object->TryGetBoolField(TEXT("ok"), bOk);
		TestTrue(*FString::Printf(TEXT("list_toolsets call ok (%s)"), *Probe->Object->GetStringField(TEXT("error"))), bOk);
		TestTrue(TEXT("text field is present"), Probe->Object->HasTypedField<EJson::String>(TEXT("text")));
		TestEqual(TEXT("tool_name echoed"), Probe->Object->GetStringField(TEXT("tool_name")), FString(NSAIEpicMCP::ListToolsetsName));
		TestFalse(TEXT("Guard released after the call"), UE::NeoStack::ToolsetsBridge::IsExecutionGuardActive());
	}));
	return true;
}

// ---------------------------------------------------------------------------
// SkillResourceProvider
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPSkillResourceProviderTest,
	"NeoStack.EpicMCP.SkillResourceProvider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPSkillResourceProviderTest::RunTest(const FString&)
{
	FString Parsed;
	TestTrue(TEXT("Parses a plain skill uri"), FEpicMCPSkillResourceProvider::ParseSkillUri(TEXT("neostack://skills/neostack-hello"), Parsed) && Parsed == TEXT("neostack-hello"));
	TestFalse(TEXT("Rejects parent traversal"), FEpicMCPSkillResourceProvider::ParseSkillUri(TEXT("neostack://skills/../../NeoStackAI.uplugin"), Parsed));
	TestFalse(TEXT("Rejects nested paths"), FEpicMCPSkillResourceProvider::ParseSkillUri(TEXT("neostack://skills/a/b"), Parsed));
	TestFalse(TEXT("Rejects other schemes"), FEpicMCPSkillResourceProvider::ParseSkillUri(TEXT("file:///C:/x"), Parsed));
	TestFalse(TEXT("Rejects empty names"), FEpicMCPSkillResourceProvider::ParseSkillUri(TEXT("neostack://skills/"), Parsed));

	const TSharedRef<FEpicMCPSkillResourceProvider> Provider = MakeShared<FEpicMCPSkillResourceProvider>();
	FModelContextProtocolResourceDescriptorList List;
	Provider->ListResources(List);

	FNeoStackSkill Hello;
	const bool bHasHello = FNeoStackSkillRegistry::Get().FindByName(TEXT("neostack-hello"), Hello);
	if (!bHasHello)
	{
		AddWarning(TEXT("Not exercised: neostack-hello skill is not in the registry."));
	}
	else
	{
		TestTrue(TEXT("neostack-hello is listed"), List.FindResourceProvider(TEXT("neostack://skills/neostack-hello")).IsValid());
		TValueOrError<FModelContextProtocolResource, FString> Read = Provider->ReadResource(TEXT("neostack://skills/neostack-hello"));
		if (TestTrue(TEXT("neostack-hello reads"), Read.HasValue()))
		{
			const TSharedRef<FJsonObject> Body = Read.GetValue().GetJsonObject();
			const FString Text = Body->GetStringField(TEXT("text"));
			TestTrue(TEXT("SKILL.md starts with frontmatter"), Text.StartsWith(TEXT("---")));
			TestTrue(TEXT("SKILL.md names the skill"), Text.Contains(TEXT("name: neostack-hello")));
			TestEqual(TEXT("mimeType is markdown"), Body->GetStringField(TEXT("mimeType")), FString(TEXT("text/markdown")));
		}
	}
	TestTrue(TEXT("Traversal uri is refused"), Provider->ReadResource(TEXT("neostack://skills/../../NeoStackAI.uplugin")).HasError());
	TestTrue(TEXT("Unknown skill is refused"), Provider->ReadResource(TEXT("neostack://skills/definitely-not-a-skill-9f3a")).HasError());

	// No Epic-origin skill is ever listed.
	// GetJsonArray() returns a fresh TSharedRef (ModelContextProtocolResources.h:54); keep it alive
	// across the loop instead of iterating a reference into a destroyed temporary.
	const TSharedRef<FJsonValueArray> ListArray = List.GetJsonArray();
	for (const TSharedPtr<FJsonValue>& Value : ListArray->AsArray())
	{
		const TSharedPtr<FJsonObject>* Descriptor = nullptr;
		if (Value.IsValid() && Value->TryGetObject(Descriptor) && Descriptor && Descriptor->IsValid())
		{
			FString Uri;
			(*Descriptor)->TryGetStringField(TEXT("uri"), Uri);
			FString Name;
			FEpicMCPSkillResourceProvider::ParseSkillUri(Uri, Name);
			FNeoStackSkill Skill;
			if (FNeoStackSkillRegistry::Get().FindByName(Name, Skill))
			{
				TestFalse(*FString::Printf(TEXT("%s is not Epic-origin"), *Name), Skill.SourceId.Equals(NSAIEpicMCP::EpicSkillSourceId, ESearchCase::IgnoreCase));
			}
		}
	}

	// Through Epic's module when available.
	if (IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule())
	{
		FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
		const bool bWasRegistered = Publisher.IsSkillResourceProviderRegistered();
		Publisher.RegisterSkillResourceProvider();
		TestTrue(TEXT("Provider registered with Epic"), Publisher.IsSkillResourceProviderRegistered());
		const TSharedRef<FJsonObject> Resources = NSAIEpicMCPConsumer::Resources();
		TestTrue(TEXT("resources action ok"), Resources->GetBoolField(TEXT("ok")));
		if (bHasHello)
		{
			bool bFound = false;
			for (const TSharedPtr<FJsonValue>& Entry : Resources->GetArrayField(TEXT("resources")))
			{
				if (Entry->AsObject()->GetStringField(TEXT("uri")) == TEXT("neostack://skills/neostack-hello"))
				{
					bFound = true;
					TestEqual(TEXT("provider label"), Entry->AsObject()->GetStringField(TEXT("provider")), FString(TEXT("neostack")));
				}
			}
			TestTrue(TEXT("neostack-hello listed through Epic's module"), bFound);
			const TSharedRef<FJsonObject> ReadBack = NSAIEpicMCPConsumer::ReadResource(TEXT("neostack://skills/neostack-hello"), 64);
			TestTrue(TEXT("read_resource ok"), ReadBack->GetBoolField(TEXT("ok")));
			TestTrue(TEXT("read_resource honours max_bytes"), ReadBack->GetBoolField(TEXT("truncated")) && ReadBack->GetStringField(TEXT("text")).Len() <= 64);
		}
		if (!bWasRegistered)
		{
			TestTrue(TEXT("Provider removed"), Publisher.UnregisterSkillResourceProvider());
			TestFalse(TEXT("Provider no longer registered"), Publisher.IsSkillResourceProviderRegistered());
		}
		(void)Module;
	}
	else
	{
		AddWarning(TEXT("Not exercised through Epic's module: ModelContextProtocol module not loaded."));
	}
	return true;
}

// ---------------------------------------------------------------------------
// StatusReportsPortConflict
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPStatusPortConflictTest,
	"NeoStack.EpicMCP.StatusReportsPortConflict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPStatusPortConflictTest::RunTest(const FString&)
{
	const TSharedRef<FJsonObject> Conflict = NSAIEpicMCPStatus::BuildWithPorts(9316, 9316);
	TestTrue(TEXT("Equal ports flag a conflict"), Conflict->GetBoolField(TEXT("port_conflict")));
	const TSharedRef<FJsonObject> NoConflict = NSAIEpicMCPStatus::BuildWithPorts(8000, 9315);
	TestFalse(TEXT("Different ports do not"), NoConflict->GetBoolField(TEXT("port_conflict")));
	TestFalse(TEXT("Port 0 never conflicts"), NSAIEpicMCPStatus::BuildWithPorts(0, 0)->GetBoolField(TEXT("port_conflict")));

	const TSharedRef<FJsonObject> Live = NSAIEpicMCPStatus::Build();
	for (const FString& Key : NSAIEpicMCPStatus::DocumentedKeys())
	{
		TestTrue(*FString::Printf(TEXT("status has key '%s'"), *Key), Live->HasField(Key));
	}
	TestTrue(TEXT("engine_version is populated"), !Live->GetStringField(TEXT("engine_version")).IsEmpty());
	if (!Live->GetBoolField(TEXT("available")))
	{
		TestTrue(TEXT("Unavailable status explains why"), !Live->GetStringField(TEXT("reason")).IsEmpty());
	}
	// An automation launch may pass -ModelContextProtocolPort=<n>, which both servers parse.
	if (Live->GetBoolField(TEXT("port_conflict")))
	{
		AddWarning(FString::Printf(TEXT("Port collision is latent in this session: Epic resolved port %d equals NeoStack's %d."),
			static_cast<int32>(Live->GetNumberField(TEXT("configured_port"))), static_cast<int32>(Live->GetNumberField(TEXT("neostack_port")))));
	}
	return true;
}

// ---------------------------------------------------------------------------
// ServerHttpRoundTrip (latent)
// ---------------------------------------------------------------------------

namespace NSAIEpicMCPTest
{
	struct FHttpRoundTrip
	{
		int32 Port = 0;
		FString Url;
		FString SessionId;
		FString Stage = TEXT("initialize");
		bool bStartedServer = false;
		bool bDone = false;
		bool bFailed = false;
		/** A connection failure during 'initialize' means the port was never reachable (bind lost to another process). */
		bool bNotReachable = false;
		FString Error;
		bool bListedNeoStackTool = false;
		FString CallText;
		double Deadline = 0.0;
		FAutomationTestBase* Test = nullptr;
	};

	using FRpcResponse = TFunction<void(const TSharedPtr<FJsonObject>& Body, const FHttpResponsePtr& Response)>;

	void SendJsonRpc(const TSharedPtr<FHttpRoundTrip>& State, const FString& Body, FRpcResponse OnResponse)
	{
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(State->Url);
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Accept"), TEXT("application/json, text/event-stream"));
		if (!State->SessionId.IsEmpty())
		{
			Request->SetHeader(TEXT("Mcp-Session-Id"), State->SessionId);
		}
		Request->SetContentAsString(Body);
		Request->SetTimeout(15.0f);
		Request->OnProcessRequestComplete().BindLambda([State, OnResponse](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			if (State->bDone)
			{
				return;
			}
			if (!bConnected || !Response.IsValid())
			{
				// IsServerRunning() only reports HttpRouter.IsValid() (ModelContextProtocolServer.cpp:499-502)
				// and StartAllListeners does not surface a per-port bind failure, so a random port
				// already owned by another process shows up here as the very first connection failing.
				State->bNotReachable = State->Stage == TEXT("initialize");
				State->bFailed = true;
				State->Error = FString::Printf(TEXT("HTTP request failed during '%s'."), *State->Stage);
				State->bDone = true;
				return;
			}
			TSharedPtr<FJsonObject> Parsed;
			const FString Content = Response->GetContentAsString();
			if (!Content.IsEmpty())
			{
				const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
				FJsonSerializer::Deserialize(Reader, Parsed);
			}
			OnResponse(Parsed, Response);
		});
		Request->ProcessRequest();
	}

	void Fail(const TSharedPtr<FHttpRoundTrip>& State, const FString& Error)
	{
		State->bFailed = true;
		State->Error = Error;
		State->bDone = true;
	}

	void RunToolsCall(const TSharedPtr<FHttpRoundTrip>& State)
	{
		State->Stage = TEXT("tools/call");
		SendJsonRpc(State,
			TEXT("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"neostack_execute_script\",\"arguments\":{\"script\":\"return 'pong'\"}}}"),
			[State](const TSharedPtr<FJsonObject>& Body, const FHttpResponsePtr& Response)
			{
				if (!Body.IsValid() || !Body->HasField(TEXT("result")))
				{
					Fail(State, FString::Printf(TEXT("tools/call returned no result (HTTP %d): %s"), Response->GetResponseCode(), *Response->GetContentAsString().Left(400)));
					return;
				}
				const TSharedPtr<FJsonObject> Result = Body->GetObjectField(TEXT("result"));
				const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
				if (Result->TryGetArrayField(TEXT("content"), Content) && Content)
				{
					for (const TSharedPtr<FJsonValue>& Block : *Content)
					{
						const TSharedPtr<FJsonObject>* Object = nullptr;
						if (Block->TryGetObject(Object) && Object && Object->IsValid())
						{
							FString Text;
							if ((*Object)->TryGetStringField(TEXT("text"), Text))
							{
								State->CallText += Text;
							}
						}
					}
				}
				State->bDone = true;
			});
	}

	void RunToolsList(const TSharedPtr<FHttpRoundTrip>& State)
	{
		State->Stage = TEXT("tools/list");
		SendJsonRpc(State,
			TEXT("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}"),
			[State](const TSharedPtr<FJsonObject>& Body, const FHttpResponsePtr& Response)
			{
				if (!Body.IsValid() || !Body->HasField(TEXT("result")))
				{
					Fail(State, FString::Printf(TEXT("tools/list returned no result (HTTP %d)."), Response->GetResponseCode()));
					return;
				}
				const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
				if (Body->GetObjectField(TEXT("result"))->TryGetArrayField(TEXT("tools"), Tools) && Tools)
				{
					for (const TSharedPtr<FJsonValue>& Tool : *Tools)
					{
						FString Name;
						if (Tool->AsObject()->TryGetStringField(TEXT("name"), Name) && Name.Equals(TEXT("neostack_execute_script"), ESearchCase::IgnoreCase))
						{
							State->bListedNeoStackTool = true;
						}
					}
				}
				RunToolsCall(State);
			});
	}

	void RunInitialized(const TSharedPtr<FHttpRoundTrip>& State)
	{
		State->Stage = TEXT("notifications/initialized");
		SendJsonRpc(State,
			TEXT("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}"),
			[State](const TSharedPtr<FJsonObject>&, const FHttpResponsePtr& Response)
			{
				const int32 Code = Response->GetResponseCode();
				if (Code < 200 || Code >= 300)
				{
					Fail(State, FString::Printf(TEXT("notifications/initialized rejected with HTTP %d."), Code));
					return;
				}
				RunToolsList(State);
			});
	}

	void RunInitialize(const TSharedPtr<FHttpRoundTrip>& State)
	{
		State->Stage = TEXT("initialize");
		SendJsonRpc(State,
			TEXT("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"neostack-epicmcp-test\",\"version\":\"1.0\"}}}"),
			[State](const TSharedPtr<FJsonObject>& Body, const FHttpResponsePtr& Response)
			{
				State->SessionId = Response->GetHeader(TEXT("Mcp-Session-Id"));
				if (State->SessionId.IsEmpty() || !Body.IsValid() || !Body->HasField(TEXT("result")))
				{
					Fail(State, FString::Printf(TEXT("initialize did not return a session (HTTP %d): %s"), Response->GetResponseCode(), *Response->GetContentAsString().Left(400)));
					return;
				}
				RunInitialized(State);
			});
	}
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FNSAIEpicMCPWaitHttpRoundTrip, TSharedPtr<NSAIEpicMCPTest::FHttpRoundTrip>, State);

bool FNSAIEpicMCPWaitHttpRoundTrip::Update()
{
	if (!State->bDone && FPlatformTime::Seconds() < State->Deadline)
	{
		return false;
	}
	FAutomationTestBase* Test = State->Test;
	if (!State->bDone)
	{
		Test->AddError(FString::Printf(TEXT("HTTP round trip timed out during '%s'."), *State->Stage));
	}
	else if (State->bFailed && State->bNotReachable && State->bStartedServer)
	{
		Test->AddWarning(FString::Printf(TEXT("Not exercised: port %d not bindable or not reachable (Epic's StartServer reports no per-port bind failure). %s"), State->Port, *State->Error));
	}
	else if (State->bFailed)
	{
		Test->AddError(State->Error);
	}
	else
	{
		Test->TestTrue(TEXT("tools/list contains neostack_execute_script"), State->bListedNeoStackTool);
		if (NSAIEpicMCPTest::LooksLikeEntitlementRefusal(State->CallText) && !State->CallText.Contains(TEXT("pong")))
		{
			Test->AddWarning(FString::Printf(TEXT("Not exercised: execute_script refused by entitlement gate: %s"), *State->CallText));
		}
		else
		{
			Test->TestTrue(*FString::Printf(TEXT("tools/call text contains pong (%s)"), *State->CallText.Left(200)), State->CallText.Contains(TEXT("pong")));
		}
	}
	FEpicMCPPublisher::Get().Unpublish();
	if (State->bStartedServer)
	{
		if (IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule())
		{
			Module->StopServer();
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPServerHttpRoundTripTest,
	"NeoStack.EpicMCP.ServerHttpRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPServerHttpRoundTripTest::RunTest(const FString&)
{
	IModelContextProtocolModule* Module = NSAIEpicMCPTest::ModuleOrWarn(*this);
	if (!Module)
	{
		return true;
	}
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("HTTP")) && !FModuleManager::Get().LoadModule(TEXT("HTTP")))
	{
		AddWarning(TEXT("Not exercised: HTTP client module unavailable."));
		return true;
	}

	TSharedPtr<NSAIEpicMCPTest::FHttpRoundTrip> State = MakeShared<NSAIEpicMCPTest::FHttpRoundTrip>();
	State->Test = this;

	FEpicMCPPublisher& Publisher = FEpicMCPPublisher::Get();
	Publisher.Initialize();
	Publisher.Unpublish();
	TArray<FEpicMCPPublishRejection> Rejected;
	const TArray<FString> Added = Publisher.Publish({ TEXT("execute_script") }, Rejected);
	if (!TestTrue(TEXT("neostack_execute_script published"), Added.Contains(TEXT("neostack_execute_script"))))
	{
		return true;
	}

	FModelContextProtocolServer* Server = Module->GetServer();
	if (Server && Server->IsServerRunning())
	{
		// Never stop a pre-existing Epic server; reuse it.
		State->Port = static_cast<int32>(Server->GetServerPort());
	}
	else
	{
		const int32 NeoStackPort = NSAIEpicMCPStatus::ResolveNeoStackPort();
		int32 Port = 18200 + FMath::RandRange(0, 499);
		if (Port == NeoStackPort)
		{
			++Port;
		}
		Module->StartServer(static_cast<uint32>(Port), FString(UE::ModelContextProtocol::DefaultServerUrlPath));
		Server = Module->GetServer();
		if (!Server || !Server->IsServerRunning())
		{
			AddWarning(FString::Printf(TEXT("Not exercised: Epic MCP server did not bind port %d."), Port));
			Publisher.Unpublish();
			if (Server)
			{
				Module->StopServer();
			}
			return true;
		}
		State->bStartedServer = true;
		State->Port = Port;
	}
	State->Url = FString::Printf(TEXT("http://127.0.0.1:%d%s"), State->Port, UE::ModelContextProtocol::DefaultServerUrlPath);
	State->Deadline = FPlatformTime::Seconds() + 90.0;

	NSAIEpicMCPTest::RunInitialize(State);
	ADD_LATENT_AUTOMATION_COMMAND(FNSAIEpicMCPWaitHttpRoundTrip(State));
	return true;
}

// ---------------------------------------------------------------------------
// ToolLibraryFixture
// ---------------------------------------------------------------------------

namespace NSAIEpicMCPTest
{
	struct FToolLibraryFixture
	{
		TStrongObjectPtr<UBlueprint> Blueprint;
		/** Captured before Cleanup is defined; bSavedAllowed guards against restoring an unsaved list. */
		TArray<FString> SavedAllowed;
		bool bSavedAllowed = false;
		TSharedPtr<FProbe> Probe;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPToolLibraryFixtureTest,
	"NeoStack.EpicMCP.ToolLibraryFixture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPToolLibraryFixtureTest::RunTest(const FString&)
{
	IModelContextProtocolModule* Module = NSAIEpicMCPTest::ModuleOrWarn(*this);
	if (!Module)
	{
		return true;
	}
	const FString FunctionName = TEXT("NsaiEcho");
	if (Module->FindTool(FunctionName).IsValid())
	{
		AddWarning(TEXT("Not exercised: a tool named NsaiEcho is already registered (stale fixture from an earlier run)."));
		return true;
	}

	const FString AssetName = FString::Printf(TEXT("NsaiEpicMcpToolLib_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
		UModelContextProtocolToolLibrary::StaticClass(),
		GetTransientPackage(),
		FName(*AssetName),
		BPTYPE_FunctionLibrary,
		UModelContextProtocolToolLibraryBlueprint::StaticClass(),
		UBlueprintGeneratedClass::StaticClass());
	if (!TestNotNull(TEXT("MCP Tool Library blueprint created"), Blueprint))
	{
		return true;
	}
	TSharedPtr<NSAIEpicMCPTest::FToolLibraryFixture> Fixture = MakeShared<NSAIEpicMCPTest::FToolLibraryFixture>();
	Fixture->Blueprint.Reset(Blueprint);

	UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, FName(*FunctionName), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
	FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Graph, /*bIsUserCreated*/ true, nullptr);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	TestTrue(TEXT("Blueprint compiled"), Blueprint->Status != BS_Error);

	const TSharedPtr<IModelContextProtocolTool> Tool = Module->FindTool(FunctionName);
	TestTrue(TEXT("Public UFUNCTION auto-registered as an Epic MCP tool"), Tool.IsValid());
	TestEqual(TEXT("Classified as tool_library"), NSAIEpicMCPConsumer::ClassifySource(FunctionName), FString(TEXT("tool_library")));

	FString Reason;
	TestFalse(TEXT("Denied by the default allow list"), NSAIEpicMCPConsumer::IsCallAllowed(FunctionName, Reason));
	TestTrue(TEXT("Allowed once listed explicitly"), NSAIEpicMCPConsumer::IsCallAllowedWith(FunctionName, { FunctionName }, { TEXT("call_tool") }, Reason));

	// Capture the CDO allow-list BEFORE Cleanup exists: the early-exit path below calls Cleanup
	// too, and restoring an uncaptured (empty) list would deny every epic_mcp('call') for the rest
	// of the editor session.
	if (UNSAIEpicMCPSettings* SettingsToSave = GetMutableDefault<UNSAIEpicMCPSettings>())
	{
		Fixture->SavedAllowed = SettingsToSave->AllowedEpicToolCalls;
		Fixture->bSavedAllowed = true;
	}

	auto Cleanup = [Fixture, Module, FunctionName, this]()
	{
		if (Fixture->bSavedAllowed)
		{
			if (UNSAIEpicMCPSettings* Settings = GetMutableDefault<UNSAIEpicMCPSettings>())
			{
				Settings->AllowedEpicToolCalls = Fixture->SavedAllowed;
			}
		}
		if (UBlueprint* BP = Fixture->Blueprint.Get())
		{
			if (BP->GeneratedClass)
			{
				if (UModelContextProtocolToolLibrary* CDO = Cast<UModelContextProtocolToolLibrary>(BP->GeneratedClass->GetDefaultObject()))
				{
					CDO->DeregisterTools();
				}
			}
			TestFalse(TEXT("Tool disappears after DeregisterTools"), Module->FindTool(FunctionName).IsValid());
			BP->MarkAsGarbage();
		}
		Fixture->Blueprint.Reset();
	};

	if (!Tool.IsValid())
	{
		Cleanup();
		return true;
	}

	// Scoped settings override: allow the fixture function for one call; Cleanup restores SavedAllowed.
	UNSAIEpicMCPSettings* MutableSettings = GetMutableDefault<UNSAIEpicMCPSettings>();
	if (!MutableSettings || !Fixture->bSavedAllowed)
	{
		AddWarning(TEXT("Not exercised: NeoStack Epic MCP settings CDO unavailable; skipping the scoped allow-list call."));
		Cleanup();
		return true;
	}
	MutableSettings->AllowedEpicToolCalls.Add(FunctionName);
	Fixture->Probe = MakeShared<NSAIEpicMCPTest::FProbe>();
	NSAIEpicMCPConsumer::Call(FunctionName, MakeShared<FJsonObject>(), 20.0f, [Probe = Fixture->Probe](const TSharedRef<FJsonObject>& Result)
	{
		Probe->Object = Result;
		Probe->bDone = true;
	});

	ADD_LATENT_AUTOMATION_COMMAND(FNSAIEpicMCPWaitProbe(Fixture->Probe, FPlatformTime::Seconds() + 30.0, [this, Fixture, Cleanup]()
	{
		if (!Fixture->Probe->bDone || !Fixture->Probe->Object.IsValid())
		{
			AddError(TEXT("Tool-library call did not complete."));
		}
		else
		{
			bool bOk = false;
			Fixture->Probe->Object->TryGetBoolField(TEXT("ok"), bOk);
			TestTrue(*FString::Printf(TEXT("NsaiEcho call ok (%s)"), *Fixture->Probe->Object->GetStringField(TEXT("error"))), bOk);
			TestTrue(TEXT("Void function yields empty text"), Fixture->Probe->Object->GetStringField(TEXT("text")).IsEmpty());
		}
		Cleanup();
	}));
	return true;
}

#else // !WITH_NSAI_EPICMCP_INTEGRATION

// ---------------------------------------------------------------------------
// UnavailableStub: proves the stub compiles and answers structurally on 5.5-5.7 / plugin absent.
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEpicMCPUnavailableStubTest,
	"NeoStack.EpicMCP.UnavailableStub",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEpicMCPUnavailableStubTest::RunTest(const FString&)
{
	TSharedRef<FEpicMCPBridgeTool> Tool = MakeShared<FEpicMCPBridgeTool>();
	TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("action"), TEXT("status"));
	bool bFired = false;
	FToolResult Captured;
	Tool->Execute(Args, [&bFired, &Captured](const FToolResult& Result)
	{
		bFired = true;
		Captured = Result;
	});
	TestTrue(TEXT("Stub completes inline"), bFired);
	TestFalse(TEXT("Stub reports failure"), Captured.bSuccess);
	TSharedPtr<FJsonObject> Parsed;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Captured.Output);
	if (TestTrue(TEXT("Stub output is JSON"), FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid()))
	{
		TestFalse(TEXT("available=false"), Parsed->GetBoolField(TEXT("available")));
		TestTrue(TEXT("error is set"), !Parsed->GetStringField(TEXT("error")).IsEmpty());
		TestTrue(TEXT("reason is set"), !Parsed->GetStringField(TEXT("reason")).IsEmpty());
	}
	return true;
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION

#endif // WITH_DEV_AUTOMATION_TESTS

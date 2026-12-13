// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatOptions.h"
#include "ACPSessionManager.h"
#include "ACPTypes.h"
#include "Chat/ChatTypes.h"
#include "Misc/AutomationTest.h"

// The history rail names the agent and, once recorded, the model each chat
// ran on. Naming prefers the live adapter's label, then the registry, then
// the raw id, and never guesses a model from a bare id.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSessionSourceLabelTest, "NeoStack.NativeChat.History.SessionSourceLabel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNativeSessionSourceLabelTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	TArray<FACPModelInfo> Live;
	{ FACPModelInfo M; M.ModelId = TEXT("gpt-6-astra"); M.Name = TEXT("GPT-6 Astra"); Live.Add(M); }
	{ FACPModelInfo M; M.ModelId = TEXT("unnamed"); Live.Add(M); }
	TArray<FChatModelInfo> Registry;
	{ FChatModelInfo M; M.ProviderId = TEXT("neostack"); M.ModelId = TEXT("auto"); M.DisplayName = TEXT("Auto"); Registry.Add(M); }
	{ FChatModelInfo M; M.ProviderId = TEXT("ollama"); M.ModelId = TEXT("fable"); M.DisplayName = TEXT("Local Fable"); Registry.Add(M); }
	TestEqual(TEXT("Live adapter name wins"), ModelLabel(TEXT("gpt-6-astra"), Live, Registry), FString(TEXT("GPT-6 Astra")));
	TestEqual(TEXT("A live entry without a name falls through to the id"), ModelLabel(TEXT("unnamed"), Live, Registry), FString(TEXT("unnamed")));
	TestEqual(TEXT("Registry display name by prefixed id"), ModelLabel(TEXT("neostack:auto"), Live, Registry), FString(TEXT("Auto")));
	TestEqual(TEXT("A bare id never borrows another provider's name"), ModelLabel(TEXT("fable"), Live, Registry), FString(TEXT("fable")));
	TestTrue(TEXT("No model stays empty"), ModelLabel(FString(), Live, Registry).IsEmpty());

	TestEqual(TEXT("Agent and model"), SessionSourceLabel(TEXT("Codex"), TEXT("GPT-6 Astra")).ToString(), FString(TEXT("Codex · GPT-6 Astra")));
	TestEqual(TEXT("Agent alone"), SessionSourceLabel(TEXT("Codex"), FString()).ToString(), FString(TEXT("Codex")));
	TestEqual(TEXT("Model alone"), SessionSourceLabel(FString(), TEXT("fable")).ToString(), FString(TEXT("fable")));
	TestTrue(TEXT("Nothing known stays empty"), SessionSourceLabel(FString(), FString()).IsEmpty());

	// The recorded model lives on the chat metadata and never reorders history.
	// Seeded, not created: CreateSession defers its broadcast to a later frame,
	// after this fixture manager is gone.
	const auto Fixture = FACPSessionManager::CreateWithoutStorageForTest();
	FACPSessionManager& Manager = Fixture.Get();
	const FString Id = TEXT("owned-source-fixture");
	FACPChatMessage Seed; Seed.MessageId = FGuid::NewGuid();
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = TEXT("owned"); Seed.ContentBlocks.Add(Part);
	if (!TestTrue(TEXT("Fixture session seeded"), Manager.SeedSessionForTest(Id, {Seed}))) return false;
	const FACPActiveSession* Session = Manager.GetActiveSession(Id);
	if (!TestNotNull(TEXT("Fixture session exists"), Session)) return false;
	const FDateTime Modified = Session->Metadata.LastModifiedAt;
	Manager.UpdateSessionModel(Id, TEXT("gpt-6-astra"));
	TestEqual(TEXT("Model recorded"), Manager.GetActiveSession(Id)->Metadata.ModelId, FString(TEXT("gpt-6-astra")));
	Manager.UpdateSessionModel(Id, FString());
	TestEqual(TEXT("An empty report keeps the recorded model"), Manager.GetActiveSession(Id)->Metadata.ModelId, FString(TEXT("gpt-6-astra")));
	Manager.UpdateSessionModel(Id, TEXT("gpt-5.5"));
	TestEqual(TEXT("A model change is recorded"), Manager.GetActiveSession(Id)->Metadata.ModelId, FString(TEXT("gpt-5.5")));
	TestEqual(TEXT("Recording a model does not touch the modified time"), Manager.GetActiveSession(Id)->Metadata.LastModifiedAt, Modified);
	Manager.UpdateSessionModel(TEXT("owned-missing-session"), TEXT("gpt-5.5"));
	return true;
}
#endif

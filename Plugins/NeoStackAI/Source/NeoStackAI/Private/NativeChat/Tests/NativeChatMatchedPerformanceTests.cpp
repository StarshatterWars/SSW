// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMatchedPerformanceData.h"
#include "NativeChat/NativeChatMatchedWheel.h"
#include "ACPSessionManager.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedWheelDispatchGuardTest, "NeoStack.NativeChat.MatchedPerformance.Wheel.DispatchBoundary", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedWheelDispatchGuardTest::RunTest(const FString&)
{
	bool Missed = false; double Clock = 0.60;
	TestTrue(TEXT("A wheel was due before stream work"), IsMatchedWheelDue(Clock, 0, false, Missed));
	Clock += 0.03; // Synthetic elapsed work, no real sleep or platform timer.
	TestFalse(TEXT("Rechecking after slow stream work prevents an expired-slot dispatch"), IsMatchedWheelDue(Clock, 0, false, Missed));
	TestTrue(TEXT("Actual late dispatch is classified as missed"), Missed);
	Clock = 0.61;
	TestTrue(TEXT("A wheel was due before hit testing"), IsMatchedWheelDue(Clock, 0, false, Missed));
	Clock += 0.02;
	TestFalse(TEXT("Actual route-boundary recheck catches hit-test delay too"), IsMatchedWheelDue(Clock, 0, false, Missed));
	Clock = 0.54;
	TestTrue(TEXT("Bounded normal processing remains admitted"), IsMatchedWheelDue(Clock, 0, false, Missed));
	TestFalse(TEXT("Normal dispatch is not mislabeled as missed"), Missed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedCorpusTest, "NeoStack.NativeChat.MatchedPerformance.SharedCorpus", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedCorpusTest::RunTest(const FString&)
{
	const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (!TestTrue(TEXT("Plugin exposes actual shared corpus"), Plugin.IsValid())) return false;
	TArray<uint8> Bytes; FString Json, Error; FMatchedPerformanceCorpus Corpus;
	const FString Path = Plugin->GetBaseDir() / TEXT("Resources/Diagnostics/Fixtures/native-web-chat-v1.json");
	if (!TestTrue(TEXT("Read real reviewed corpus using bounded reader"), ReadMatchedPerformanceFile(Path, 1024 * 1024, Bytes, Error))) return false;
	TestEqual(TEXT("Both surfaces use the exact reviewed file"), MatchedPerformanceSha256(Bytes), FString(TEXT("2282fbab65a2abade6e8e668c7083197978b74000ce0f0f2b1080679ca9f6701")));
	FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
	if (!TestTrue(TEXT("Real corpus parsed"), ParseMatchedPerformanceCorpus(Json, Corpus, Error))) return false;
	TestEqual(TEXT("100 ordered messages"), Corpus.Messages.Num(), 100);
	TestEqual(TEXT("80 ordered chunks"), Corpus.Chunks.Num(), 80);
	TestEqual(TEXT("Final UTF16 length from independent checked corpus"), Corpus.FinalTextCharacters, 1508);
	TestEqual(TEXT("Final UTF8 digest"), Corpus.FinalTextSha256, FString(TEXT("4affb070fb1c95fd3409b2826269247c9c0da8c766e491900dfdb5656179ece3")));
	int32 Calls = 0, Results = 0;
	for (const auto& Message : Corpus.Messages)
		for (const auto& Part : Message.ContentBlocks)
		{
			Calls += Part.Type == EACPContentBlockType::ToolCall;
			Results += Part.Type == EACPContentBlockType::ToolResult;
		}
	TestEqual(TEXT("Ten actual paired tool calls retained"), Calls, 10);
	TestEqual(TEXT("Ten actual paired tool results retained"), Results, 10);
	TestFalse(TEXT("One-handle reader rejects before oversized input allocation"), ReadMatchedPerformanceFile(Path, 1024, Bytes, Error));
	TestTrue(TEXT("Rejected read leaves no payload"), Bytes.IsEmpty());

	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) return false;
	const auto Envelope = Root->GetObjectField(TEXT("corpus"));
	Envelope->SetNumberField(TEXT("version"), 1.5);
	FString Mutated; FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Mutated));
	TestFalse(TEXT("Fractional protocol version rejected"), ParseMatchedPerformanceCorpus(Mutated, Corpus, Error));
	TestTrue(TEXT("Rejected parse resets prior messages"), Corpus.Messages.IsEmpty());
	Envelope->SetNumberField(TEXT("version"), 1);
	const auto First = Envelope->GetArrayField(TEXT("messages"))[0]->AsObject();
	First->SetStringField(TEXT("isStreaming"), TEXT("false")); Mutated.Reset();
	FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Mutated));
	TestFalse(TEXT("String cannot masquerade as streaming bool"), ParseMatchedPerformanceCorpus(Mutated, Corpus, Error));
	First->SetBoolField(TEXT("isStreaming"), false);
	Root->GetObjectField(TEXT("expected"))->SetStringField(TEXT("finalTextUtf8Sha256"), FString::ChrN(64, TEXT('0'))); Mutated.Reset();
	FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Mutated));
	TestFalse(TEXT("A changed final text oracle is refused"), ParseMatchedPerformanceCorpus(Mutated, Corpus, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedManagerTest, "NeoStack.NativeChat.MatchedPerformance.StorageFreeSource", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedManagerTest::RunTest(const FString&)
{
	const auto Manager = FACPSessionManager::CreateWithoutStorageForTest();
	TestTrue(TEXT("Manager advertises its no-storage construction"), Manager->IsWithoutStorageForTest());
	int32 Created = 0, Changed = 0;
	Manager->OnSessionCreated.AddLambda([&Created](const FString&, const FACPSessionMetadata&) { ++Created; });
	Manager->OnSessionMessageChanged.AddLambda([&Changed](const FString&, int32, uint64) { ++Changed; });
	const FString SessionId = TEXT("owned-matched-manager");
	FACPChatMessage Message; Message.MessageId = FGuid(1, 2, 3, 4); Message.Role = EACPMessageRole::Assistant;
	Message.Timestamp = FDateTime(2026, 9, 7); Message.bIsStreaming = false;
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = TEXT("Before e\u0301 \U0001F642"); Part.Timestamp = Message.Timestamp; Part.bIsStreaming = false;
	Message.ContentBlocks.Add(Part);
	TArray<FACPChatMessage> Invalid = {Message, Message};
	TestFalse(TEXT("Duplicate IDs are refused without partially installing"), Manager->SeedSessionForTest(SessionId, MoveTemp(Invalid)));
	TestEqual(TEXT("No partial session survived rejection"), Manager->GetActiveSessionCount(), 0);
	TArray<FACPChatMessage> Messages = {Message};
	TestTrue(TEXT("Valid owned source admitted"), Manager->SeedSessionForTest(SessionId, MoveTemp(Messages)));
	Manager->FlushMessageChangesForTest();
	TestEqual(TEXT("Seeding does not notify live session observers"), Created, 0);
	TestEqual(TEXT("Owned coalesced source notification occurs"), Changed, 1);
	TestTrue(TEXT("No global/current session selected"), Manager->GetCurrentSessionId().IsEmpty());
	const uint64 InitialRevision = Manager->GetSessionMessageRevision(SessionId, 0);
	TestTrue(TEXT("Begin sets final text streaming without replacing timestamp"), Manager->BeginMessageWithoutStorageForTest(SessionId, 0));
	const FString Chunk = TEXT(" + tail \U0001F642 e\u0301");
	Manager->AppendStreamingText(SessionId, 0, EACPContentBlockType::Text, Chunk);
	FACPChatMessage Actual;
	if (!TestTrue(TEXT("Read owned canonical result"), Manager->TryGetSessionMessage(SessionId, 0, Actual))) return false;
	TestEqual(TEXT("Begin prevents append creating another text part"), Actual.ContentBlocks.Num(), 1);
	if (Actual.ContentBlocks.Num() != 1) return false;
	TestEqual(TEXT("Exact Unicode source retained"), Actual.ContentBlocks[0].Text, Part.Text + Chunk);
	TestEqual(TEXT("Original timestamp retained"), Actual.Timestamp, Message.Timestamp);
	TestEqual(TEXT("Original part timestamp retained"), Actual.ContentBlocks[0].Timestamp, Part.Timestamp);
	TestTrue(TEXT("Streaming metadata true before finish"), Actual.bIsStreaming && Actual.ContentBlocks[0].bIsStreaming);
	TestTrue(TEXT("Real append advances revision lineage"), Manager->GetSessionMessageRevision(SessionId, 0) > InitialRevision);
	TestTrue(TEXT("Finish publishes metadata without persistence"), Manager->FinishMessageWithoutStorageForTest(SessionId, 0));
	Manager->FlushMessageChangesForTest(); Manager->TryGetSessionMessage(SessionId, 0, Actual);
	TestFalse(TEXT("Message streaming completed"), Actual.bIsStreaming);
	TestFalse(TEXT("Part streaming completed"), Actual.ContentBlocks[0].bIsStreaming);
	TestEqual(TEXT("No second notification creates a global session"), Created, 0);
	Manager->OnSessionCreated.Clear(); Manager->OnSessionMessageChanged.Clear();
	return true;
}
}
#endif

// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "HAL/PlatformProcess.h"
#include "MCPServer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeExplicitAccountIntentTest,
    "NeoStack.NativeChat.AgentAuth.ExplicitAccountIntent",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeExplicitAccountIntentTest::RunTest(const FString&)
{
    FRuntimeHostSessionBridge Bridge;
    Bridge.Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
    auto Client = Bridge.Client;
    void* ReadPipe = nullptr;
    if (!TestTrue(TEXT("Create isolated real writer"), FRuntimeHostWriter::CreateInputPipe(ReadPipe, Client->StdinWritePipe) && Client->StartWriter())) return false;
    Client->State = FRuntimeHostClient::EState::AwaitingHello;
    // No editor server is started by this transport-only fixture.
    if (!FMCPServer::Get().IsRunning()) AddExpectedError(TEXT("starts without Unreal editor tools"), EAutomationExpectedErrorFlags::Contains, 2);
    for (const bool Explicit : {true, false})
    {
        FString Error;
        TestTrue(TEXT("Start admitted before hello without losing account intent"), Bridge.CreateSession(
            Explicit ? TEXT("owned-subscription-fixture") : TEXT("owned-ordinary-fixture"),
            TEXT("codex"), TEXT("C:/owned-fixture"), &Error, Explicit ? TEXT("chat-gpt") : FString()));
        TSharedPtr<FJsonObject> Frame;
        const FString Wire = NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
        if (TestTrue(TEXT("Actual outgoing frame decodes"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Wire), Frame)))
        {
            TestEqual(TEXT("Distinct method fails closed on legacy hosts"), Frame->GetStringField(TEXT("method")),
                FString(Explicit ? TEXT("session.start_authenticated") : TEXT("session.start")));
            const auto Params = Frame->GetObjectField(TEXT("params"));
            TestEqual(TEXT("Ordinary chat does not inherit prior subscription intent"), Params->HasField(TEXT("requestedAuthMethod")), Explicit);
            if (Explicit) TestEqual(TEXT("Exact account method sent"), Params->GetStringField(TEXT("requestedAuthMethod")), FString(TEXT("chat-gpt")));
            TestFalse(TEXT("Account choice never fabricates a resume"), Params->HasField(TEXT("resumeSessionId")));
        }
    }
    // These requests intentionally have no host. Retire callbacks before shutdown
    // so the isolated fixture does not publish failures into the global bridge.
    Client->PendingRequests.Reset();
    Bridge.Shutdown();
    FPlatformProcess::ClosePipe(ReadPipe, nullptr);
    return true;
}
#endif

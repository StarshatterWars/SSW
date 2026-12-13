// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMatchedDigest.h"
#include "NativeChat/NativeChatMatchedPerformanceData.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Containers/StringConv.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedProseProfilesTest, "NeoStack.NativeChat.MatchedPerformance.NeutralProse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedProseProfilesTest::RunTest(const FString&)
{
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
    if (!TestTrue(TEXT("Plugin located"), Plugin.IsValid())) return false;
    struct FCase { const TCHAR* Profile; const TCHAR* Original; const TCHAR* Initial; const TCHAR* Final; int64 Bytes; int64 Characters; };
    const FCase Cases[] = {
        {TEXT("mixed100-prose-v2"), TEXT("mixed100-v1"), TEXT("41af738d2707ff0b57a22340d5e051b6af32e57ab1ed10406f0f57087a16287b"), TEXT("c8cc3b1950bd9b97e947d0e0be0d8cea02e3e32e00d450f961606f6fb68cf766"), 31573, 18601},
        {TEXT("long1000-prose-v2"), TEXT("long1000-v1"), TEXT("d2cb81471eb5d8bb321fcd938a646e106a98360120a9b470c285b4a3bea3df2e"), TEXT("c3b11c07c070d46be05eecbc02e4ea723786e0de4eaf1683b4473b79bff45d30"), 316998, 187610},
        {TEXT("long10000-prose-v2"), TEXT("long10000-v1"), TEXT("7797adff7f8565a9a0077a316072ea2abdc8ba4e5baa7e934e673738c79fe413"), TEXT("9f925f96ca728db8ee1bcbd26bf9cb9c64c733d1f4dbbb69622e7ea0c6431792"), 3171439, 1877900},
        {TEXT("answer4mib-prose-v2"), TEXT("answer4mib-v1"), TEXT("b9d9438abbc9299db935d1b6b30ac6235074673d7fef61d12fa267c9e2de6268"), TEXT("3bd8f6ac5a294b6611d8c67e212f65ee662032d3647b45b1ca1cbfe2c229820f"), 4225974, 4212997},
    };
    auto Read = [&](const TCHAR* Name, FMatchedPerformanceCorpus& Corpus)
    {
        const auto* Profile = FindMatchedPerformanceProfile(Name);
        if (!TestNotNull(TEXT("Explicit profile exists"), Profile)) return false;
        TArray<uint8> Bytes; FString Json, Error;
        if (!TestTrue(TEXT("Bounded profile file read"), ReadMatchedPerformanceFile(
            Plugin->GetBaseDir() / TEXT("Resources/Diagnostics") / Profile->FileName, Profile->MaxFileBytes, Bytes, Error))) return false;
        if (!TestTrue(TEXT("Exact immutable file SHA"), MatchedPerformanceSha256(Bytes).Equals(Profile->Sha256, ESearchCase::CaseSensitive))) return false;
        FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
        if (!TestTrue(TEXT("Actual profile parser"), ParseMatchedPerformanceCorpus(Json, Corpus, Error, Name))) return false;
        return true;
    };
    for (const auto& Vector : Cases)
    {
        FMatchedPerformanceCorpus Original, Prose;
        if (!Read(Vector.Original, Original) || !Read(Vector.Profile, Prose)) return false;
        const auto Initial = BuildMatchedTranscriptDigest(Prose.Messages, true);
        const auto Final = BuildMatchedTranscriptDigest(Prose.Messages, true, &Prose.Chunks);
        const auto Before = BuildMatchedTranscriptDigest(Original.Messages, true);
        const auto BeforeFinal = BuildMatchedTranscriptDigest(Original.Messages, true, &Original.Chunks);
        TestTrue(TEXT("Both complete source digests valid"), Initial.bValid && Final.bValid && Before.bValid && BeforeFinal.bValid);
        TestTrue(TEXT("Exact independent initial vector"), Initial.Sha256.Equals(Vector.Initial, ESearchCase::CaseSensitive));
        TestTrue(TEXT("Exact independent final vector"), Final.Sha256.Equals(Vector.Final, ESearchCase::CaseSensitive));
        TestEqual(TEXT("Pinned initial framed UTF8 bytes"), Initial.EncodedBytes, Vector.Bytes);
        TestEqual(TEXT("Pinned initial UTF16 source units"), Initial.SourceUtf16Characters, Vector.Characters);
        TestEqual(TEXT("Initial framed byte count unchanged"), Initial.EncodedBytes, Before.EncodedBytes);
        TestEqual(TEXT("Final framed byte count unchanged"), Final.EncodedBytes, BeforeFinal.EncodedBytes);
        TestEqual(TEXT("Final UTF16 source count unchanged"), Final.SourceUtf16Characters, BeforeFinal.SourceUtf16Characters);
        if (!TestEqual(TEXT("Message count unchanged"), Prose.Messages.Num(), Original.Messages.Num())) return false;
        for (int32 MessageIndex = 0; MessageIndex < Prose.Messages.Num(); ++MessageIndex)
        {
            const auto& A = Original.Messages[MessageIndex]; const auto& B = Prose.Messages[MessageIndex];
            TestTrue(TEXT("Exact message identity/state retained"), A.MessageId == B.MessageId && A.Role == B.Role
                && A.Timestamp == B.Timestamp && A.bIsStreaming == B.bIsStreaming);
            if (!TestEqual(TEXT("Block count unchanged"), A.ContentBlocks.Num(), B.ContentBlocks.Num())) return false;
            for (int32 BlockIndex = 0; BlockIndex < A.ContentBlocks.Num(); ++BlockIndex)
            {
                const auto& X = A.ContentBlocks[BlockIndex]; const auto& Y = B.ContentBlocks[BlockIndex];
                const bool bTail = MessageIndex == Prose.Messages.Num() - 1 && BlockIndex == A.ContentBlocks.Num() - 1;
                const FString Expected = bTail ? X.Text.Replace(TEXT("\n"), TEXT(" ")) : X.Text;
                TestTrue(TEXT("Only tail LF becomes space"), Y.Text.Equals(Expected, ESearchCase::CaseSensitive));
                TestTrue(TEXT("Exact block/tool identity/state retained"), X.Type == Y.Type && X.bIsStreaming == Y.bIsStreaming
                    && X.ToolCallId.Equals(Y.ToolCallId, ESearchCase::CaseSensitive) && X.ToolName.Equals(Y.ToolName, ESearchCase::CaseSensitive)
                    && X.ToolArguments.Equals(Y.ToolArguments, ESearchCase::CaseSensitive)
                    && X.ToolResultContent.Equals(Y.ToolResultContent, ESearchCase::CaseSensitive) && X.bToolSuccess == Y.bToolSuccess);
            }
        }
        if (!TestEqual(TEXT("Exactly 80 ordered updates"), Prose.Chunks.Num(), 80) || Original.Chunks.Num() != 80) return false;
        for (int32 Index = 0; Index < 80; ++Index)
        {
            const FString Expected = Original.Chunks[Index].Replace(TEXT("["), TEXT("(")).Replace(TEXT("]"), TEXT(")")).Replace(TEXT("\n"), TEXT(" "));
            TestTrue(TEXT("Exact neutral chunk substitution"), Prose.Chunks[Index].Equals(Expected, ESearchCase::CaseSensitive));
            TestEqual(TEXT("Per-chunk UTF16 unchanged"), Prose.Chunks[Index].Len(), Original.Chunks[Index].Len());
            const FTCHARToUTF8 OldUtf8(*Original.Chunks[Index]), NewUtf8(*Prose.Chunks[Index]);
            TestEqual(TEXT("Per-chunk UTF8 unchanged"), NewUtf8.Length(), OldUtf8.Length());
        }
        FString FinalText = Prose.Messages.Last().ContentBlocks.Last().Text;
        for (const auto& Chunk : Prose.Chunks) FinalText += Chunk;
        TestEqual(TEXT("Final length oracle retained"), FinalText.Len(), Original.FinalTextCharacters);
        TestTrue(TEXT("Actual final text SHA oracle"), MatchedPerformanceTextSha256(FinalText).Equals(Prose.FinalTextSha256, ESearchCase::CaseSensitive));
    }
    TestNull(TEXT("Unknown revision cannot fall back"), FindMatchedPerformanceProfile(TEXT("mixed100-prose-v3")));
    TestNull(TEXT("Profile identity is case sensitive"), FindMatchedPerformanceProfile(TEXT("MIXED100-PROSE-V2")));
    return true;
}
}
#endif

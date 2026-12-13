// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMatchedDigest.h"
#include "NativeChat/NativeChatMatchedPerformanceData.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedLongProfilesTest, "NeoStack.NativeChat.MatchedPerformance.LongProfiles",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMatchedLongProfilesTest::RunTest(const FString&)
{
 const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
 if (!TestTrue(TEXT("Plugin source located"), Plugin.IsValid())) return false;
 struct FVectorCase { const TCHAR* Profile; const TCHAR* Initial; const TCHAR* Final; int64 Bytes; int64 Characters; int32 Blocks; };
 const FVectorCase Cases[] = {
  {TEXT("mixed100-v1"), TEXT("9117c097a1a5c55fe93fc1e58d7ae6140677a5387fecb5609fae6cd5421fb387"), TEXT("ecb4b5dfc2e2d9612795789f28d055c4d88577e50ada17f19f557cc0431fcb9b"), 31573, 18601, 130},
  {TEXT("long1000-v1"), TEXT("a37e5d7613cd3f15d9002537714d30c6e1b309b1e6fa10d3f8518344fc44da18"), TEXT("72def2f76165b0637b801ab858c0242ca52f58538f5878c014f5de9ea2b54a0a"), 316998, 187610, 1300},
  {TEXT("long10000-v1"), TEXT("69910bd2751fc6455f958644ee9a29f41e055203620e8d112911c8375a0fb6b0"), TEXT("a1653ff0a6c594b905006645fbbc09db09ab7cb1a9c006d8d8dc6139f37574d0"), 3171439, 1877900, 13000},
  {TEXT("answer4mib-v1"), TEXT("7ad635dfc847faa385e57d84f6e8f1383aa296af94b5c8df10b2a5d52fb0258b"), TEXT("e0fc71a53ffdbd949d2d92cd1f406f74c7037b9dd37a5ca0208767dc602b8b18"), 4225974, 4212997, 130}
 };
 for (const auto& Vector : Cases)
 {
  const auto* Profile = FindMatchedPerformanceProfile(Vector.Profile);
  if (!TestNotNull(TEXT("Exact profile admitted"), Profile)) return false;
  TArray<uint8> Bytes; FString Error, Json;
  if (!TestTrue(TEXT("Pinned fixture read within profile byte limit"), ReadMatchedPerformanceFile(
   Plugin->GetBaseDir() / TEXT("Resources/Diagnostics") / Profile->FileName, Profile->MaxFileBytes, Bytes, Error))) return false;
  TestEqual(TEXT("Exact file pin"), MatchedPerformanceSha256(Bytes), FString(Profile->Sha256));
  FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
  FMatchedPerformanceCorpus Corpus;
  if (!TestTrue(TEXT("Explicit profile parses"), ParseMatchedPerformanceCorpus(Json, Corpus, Error, Profile->Name))) return false;
  TestEqual(TEXT("Full source message count"), Corpus.Messages.Num(), Profile->MessageCount);
  const auto Initial = BuildMatchedTranscriptDigest(Corpus.Messages, true);
  const auto Final = BuildMatchedTranscriptDigest(Corpus.Messages, true, &Corpus.Chunks);
  TestTrue(TEXT("Bounded complete digest"), Initial.bValid && Final.bValid);
  TestEqual(TEXT("Independent UTF-8 framing initial vector"), Initial.Sha256, FString(Vector.Initial));
  TestEqual(TEXT("Independent UTF-8 framing final vector"), Final.Sha256, FString(Vector.Final));
  TestEqual(TEXT("Exact encoded bytes"), Initial.EncodedBytes, Vector.Bytes);
  TestEqual(TEXT("Exact UTF-16 source character count"), Initial.SourceUtf16Characters, Vector.Characters);
  TestEqual(TEXT("All blocks included"), Initial.BlockCount, Vector.Blocks);
  const int32 Middle = Corpus.Messages.Num() / 2;
  const FString Before = Corpus.Messages[Middle].ContentBlocks[0].Text;
  Corpus.Messages[Middle].ContentBlocks[0].Text = FString::Chr(TCHAR(0xD800));
  TestFalse(TEXT("Invalid UTF-16 cannot be silently replacement-hashed"), BuildMatchedTranscriptDigest(Corpus.Messages, true).bValid);
  Corpus.Messages[Middle].ContentBlocks[0].Text = Before;
  Corpus.Messages[Middle].ContentBlocks[0].Text += TEXT("changed outside the visible tail");
  TestFalse(TEXT("Invisible middle-source mutation cannot pass a tail-only proof"), EqualMatchedTranscriptDigest(Initial, BuildMatchedTranscriptDigest(Corpus.Messages, true)));
  Corpus.Messages[Middle].MessageId = Corpus.Messages[0].MessageId;
  TestFalse(TEXT("Duplicate source identity rejected"), BuildMatchedTranscriptDigest(Corpus.Messages, true).bValid);
  if (FString(Profile->Name) != TEXT("mixed100-v1"))
  {
   FMatchedPerformanceCorpus Wrong;
   TestFalse(TEXT("Large input never falls through original mixed100 admission"), ParseMatchedPerformanceCorpus(Json, Wrong, Error));
  }
 }
 TestNull(TEXT("Unsupported profile has no fallback"), FindMatchedPerformanceProfile(TEXT("long10001-v1")));
 TestNull(TEXT("Profile names are case sensitive"), FindMatchedPerformanceProfile(TEXT("LONG1000-v1")));
 return true;
}
}
#endif

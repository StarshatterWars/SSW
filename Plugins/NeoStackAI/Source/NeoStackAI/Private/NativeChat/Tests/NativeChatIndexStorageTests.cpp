// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "ProjectIndex/ProjectIndexStorage.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include <limits>

namespace IndexStorageTestsPrivate
{
struct FIndexFixture
{
 FString Parent = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/NativeIndexStorage"));
 FString Root = Parent / FGuid::NewGuid().ToString(EGuidFormats::Digits);
 FIndexFixture() { IFileManager::Get().MakeDirectory(*Root, true); }
 ~FIndexFixture()
 {
  using namespace NeoStackProjectIndex;
  SetIndexStorageFailureForTest(EIndexStorageFailure::None);
  // The sole recursively removed directory is this fixture's generated child.
  if (FPaths::IsUnderDirectory(Root, Parent)) IFileManager::Get().DeleteDirectory(*Root, false, true);
 }
};
NeoStackProjectIndex::FIndexData SampleIndex(const FString& Text = TEXT("owned source"))
{
 using namespace NeoStackProjectIndex;
 FIndexData Data; Data.Model = TEXT("fixture-model"); Data.Dimensions = 2; Data.BuiltAt = TEXT("2000-01-01T00:00:00Z");
 Data.EmbeddingIdentity = TEXT("owned-fixture-embedding-identity");
 FChunk Chunk; Chunk.Id = TEXT("chunk-1"); Chunk.SourcePath = TEXT("Source/Fixture.cpp"); Chunk.SourceType = TEXT("cpp"); Chunk.Text = Text;
 Data.Chunks.Add(MoveTemp(Chunk)); Data.Embeddings = {0.25f, -0.75f};
 FFileRecord File; File.Hash = TEXT("fixture-hash"); File.DiskPath = TEXT("C:/owned/Fixture.cpp"); File.SourceType = TEXT("cpp"); File.Mtime = 42; File.ChunkIds.Add(TEXT("chunk-1"));
 Data.Files.Add(TEXT("Source/Fixture.cpp"), MoveTemp(File)); return Data;
}
auto NeverCancel = [] { return false; };
auto AcceptCommit = [] { return true; };
FString Embeddings(const TArray<int32>& Indices, const TArray<TArray<double>>& Vectors)
{
 auto Root = MakeShared<FJsonObject>(); TArray<TSharedPtr<FJsonValue>> Entries;
 for (int32 I = 0; I < Indices.Num(); ++I)
 {
  auto Entry = MakeShared<FJsonObject>(); Entry->SetNumberField(TEXT("index"), Indices[I]); TArray<TSharedPtr<FJsonValue>> Values;
  for (const double Number : Vectors[I]) Values.Add(MakeShared<FJsonValueNumber>(Number));
  Entry->SetArrayField(TEXT("embedding"), Values); Entries.Add(MakeShared<FJsonValueObject>(Entry));
 }
 Root->SetArrayField(TEXT("data"), Entries); FString Json; auto Writer = TJsonWriterFactory<>::Create(&Json); FJsonSerializer::Serialize(Root, Writer); return Json;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatIndexStorageTest, "NeoStack.NativeChat.Indexing.GenerationStorage",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatIndexStorageTest::RunTest(const FString&)
{
 using namespace IndexStorageTestsPrivate; using namespace NeoStackProjectIndex; FIndexFixture Fixture;
 const auto Missing = ReadIndex(Fixture.Root, NeverCancel);
 TestTrue(TEXT("An absent index is a valid empty state"), Missing.bSuccess && !Missing.bFound && Missing.Revision.IsEmpty());
 auto First = PublishIndex(Fixture.Root, SampleIndex(), Missing.Revision, NeverCancel, AcceptCommit);
 if (!TestTrue(TEXT("First checked generation commits"), First.bSuccess && First.bCommitted && !First.Revision.IsEmpty())) return false;
 const auto Read = ReadIndex(Fixture.Root, NeverCancel);
 if (!TestTrue(TEXT("Committed generation is readable"), Read.bSuccess && Read.bFound && Read.Data.Chunks.Num() == 1)) return false;
 TestEqual(TEXT("Canonical text roundtrips"), Read.Data.Chunks[0].Text, TEXT("owned source"));
 TestEqual(TEXT("Negative float components roundtrip"), Read.Data.Embeddings[1], -0.75f);
 TestEqual(TEXT("Read and write agree on storage revision"), Read.Revision, First.Revision);
 TestTrue(TEXT("Stored byte count is reported"), Read.SizeBytes > 0);
 for (const auto Stage : {EIndexStorageFailure::Metadata, EIndexStorageFailure::Vectors, EIndexStorageFailure::Manifest})
 {
  SetIndexStorageFailureForTest(Stage);
  const auto Failed = PublishIndex(Fixture.Root, SampleIndex(TEXT("must not publish")), First.Revision, NeverCancel, AcceptCommit);
  SetIndexStorageFailureForTest(EIndexStorageFailure::None);
  TestFalse(TEXT("Injected precommit I/O failure does not claim success"), Failed.bSuccess);
  TestFalse(TEXT("Injected precommit failure does not commit"), Failed.bCommitted);
  const auto Preserved = ReadIndex(Fixture.Root, NeverCancel);
  TestTrue(TEXT("Old generation stays readable at each failed publication boundary"), Preserved.bSuccess && Preserved.bFound);
  TestEqual(TEXT("Failed publication preserves exact revision"), Preserved.Revision, First.Revision);
 }
 bool Claimed = false;
 const auto Cancelled = PublishIndex(Fixture.Root, SampleIndex(), First.Revision, [] { return true; }, [&] { Claimed = true; return true; });
 TestFalse(TEXT("Cancelled work never enters publication"), Cancelled.bSuccess || Claimed);
 const auto Rejected = PublishIndex(Fixture.Root, SampleIndex(), First.Revision, NeverCancel, [] { return false; });
 TestFalse(TEXT("Cancellation winning the commit race preserves old generation"), Rejected.bSuccess || Rejected.bCommitted);
 const auto Conflict = PublishIndex(Fixture.Root, SampleIndex(), TEXT("stale-revision"), NeverCancel, AcceptCommit);
 TestTrue(TEXT("Stale writers receive a conflict"), Conflict.bConflict && !Conflict.bCommitted);
 FIndexData Bad = SampleIndex(); Bad.Embeddings[0] = std::numeric_limits<float>::infinity();
 TestFalse(TEXT("Nonfinite vectors cannot publish"), PublishIndex(Fixture.Root, Bad, First.Revision, NeverCancel, AcceptCommit).bSuccess);
 Bad = SampleIndex(); Bad.Files.Reset();
 TestFalse(TEXT("Unreferenced chunk cannot publish"), PublishIndex(Fixture.Root, Bad, First.Revision, NeverCancel, AcceptCommit).bSuccess);
 Bad = SampleIndex(); Bad.Dimensions = MAX_int32;
 TestFalse(TEXT("Allocation arithmetic is bounded before serialization"), PublishIndex(Fixture.Root, Bad, First.Revision, NeverCancel, AcceptCommit).bSuccess);
 Bad = SampleIndex(); FFileRecord EmptyFile; EmptyFile.SourceType = TEXT("cpp");
 Bad.Files.Add(TEXT("Source/Empty.cpp"), EmptyFile);
 const auto WithEmptyFile = PublishIndex(Fixture.Root, Bad, First.Revision, NeverCancel, AcceptCommit);
 TestTrue(TEXT("A classified file with no chunks roundtrips"), WithEmptyFile.bSuccess && ReadIndex(Fixture.Root, NeverCancel).bSuccess);
 First = WithEmptyFile;
 Bad.Files[TEXT("Source/Empty.cpp")].SourceType.Reset();
 TestFalse(TEXT("Empty file source types cannot publish unreadable generations"), PublishIndex(Fixture.Root, Bad, First.Revision, NeverCancel, AcceptCommit).bSuccess);
 // Empty generation is meaningful for delete-only/scope-narrowed rebuilds.
 auto Empty = SampleIndex(); Empty.Chunks.Reset(); Empty.Embeddings.Reset(); Empty.Files.Reset();
 const auto DeletedOnly = PublishIndex(Fixture.Root, Empty, First.Revision, NeverCancel, AcceptCommit);
 const auto EmptyRead = ReadIndex(Fixture.Root, NeverCancel);
 TestTrue(TEXT("Delete-only rebuild can commit an empty valid index"), DeletedOnly.bSuccess && EmptyRead.bSuccess && EmptyRead.bFound && EmptyRead.Data.Chunks.IsEmpty());
 TestFalse(TEXT("An invalid root fails without file work"), PublishIndex(TEXT("relative"), Empty, TEXT(""), NeverCancel, AcceptCommit).bSuccess);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatIndexClearTest, "NeoStack.NativeChat.Indexing.ClearAndRecovery",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatIndexClearTest::RunTest(const FString&)
{
 using namespace IndexStorageTestsPrivate; using namespace NeoStackProjectIndex; FIndexFixture Fixture;
 FFileHelper::SaveStringToFile(TEXT("settings-secret-marker"), *(Fixture.Root / TEXT("settings.json")));
 FFileHelper::SaveStringToFile(TEXT("source-marker"), *(Fixture.Root / TEXT("user-source.txt")));
 FFileHelper::SaveStringToFile(TEXT("unknown-marker"), *(Fixture.Root / TEXT("generation-not-owned.json")));
 const auto First = PublishIndex(Fixture.Root, SampleIndex(), TEXT(""), NeverCancel, AcceptCommit);
 const auto Read = ReadIndex(Fixture.Root, NeverCancel);
 if (!TestTrue(TEXT("Clear fixture has a valid initial generation"), First.bSuccess && Read.bSuccess && Read.bFound)) return false;
 const FString OldMetadata = Fixture.Root / (TEXT("generation-") + Read.Data.Generation + TEXT(".json"));
 SetIndexStorageFailureForTest(EIndexStorageFailure::ClearFiles);
 const auto Partial = ClearIndex(Fixture.Root, First.Revision, AcceptCommit);
 SetIndexStorageFailureForTest(EIndexStorageFailure::None);
 TestTrue(TEXT("Cleanup failure admits committed inactive state but not complete deletion"), Partial.bCommitted && !Partial.bSuccess && !Partial.Error.IsEmpty());
 const auto Inactive = ReadIndex(Fixture.Root, NeverCancel);
 TestTrue(TEXT("Tombstone prevents stale data from becoming active"), Inactive.bSuccess && !Inactive.bFound && Inactive.Revision == Partial.Revision);
 TestTrue(TEXT("Failed cleanup retains generation for retry"), IFileManager::Get().FileExists(*OldMetadata));
 const auto Retry = ClearIndex(Fixture.Root, Partial.Revision, AcceptCommit);
 TestTrue(TEXT("Explicit retry removes orphaned owned generation"), Retry.bSuccess && !IFileManager::Get().FileExists(*OldMetadata));
 TestTrue(TEXT("Clear retains settings"), IFileManager::Get().FileExists(*(Fixture.Root / TEXT("settings.json"))));
 TestTrue(TEXT("Clear retains source files"), IFileManager::Get().FileExists(*(Fixture.Root / TEXT("user-source.txt"))));
 TestTrue(TEXT("Clear ignores lookalike filenames"), IFileManager::Get().FileExists(*(Fixture.Root / TEXT("generation-not-owned.json"))));
 const auto Late = PublishIndex(Fixture.Root, SampleIndex(), First.Revision, NeverCancel, AcceptCommit);
 TestTrue(TEXT("A pre-clear writer cannot resurrect an index"), Late.bConflict && !Late.bCommitted);
 FFileHelper::SaveStringToFile(TEXT("{ broken manifest"), *(Fixture.Root / TEXT("manifest-v2.json")));
 const auto Corrupt = ReadIndex(Fixture.Root, NeverCancel);
 TestFalse(TEXT("Malformed current format is not silently treated as empty"), Corrupt.bSuccess);
 TestFalse(TEXT("Build cannot overwrite malformed current manifest"), PublishIndex(Fixture.Root, SampleIndex(), Corrupt.Revision, NeverCancel, AcceptCommit).bSuccess);
 const auto Recovered = ClearIndex(Fixture.Root, Corrupt.Revision, AcceptCommit);
 TestTrue(TEXT("Explicit checked clear recovers a malformed readable manifest"), Recovered.bSuccess);
 FIndexFixture Legacy; FFileHelper::SaveStringToFile(TEXT("legacy-data"), *(Legacy.Root / TEXT("index.json")));
 const auto LegacyRead = ReadIndex(Legacy.Root, NeverCancel);
 TestTrue(TEXT("Legacy state explicitly requires rebuild"), LegacyRead.bSuccess && LegacyRead.bRequiresRebuild && !LegacyRead.bFound && !LegacyRead.Revision.IsEmpty());
 const auto Migration = PublishIndex(Legacy.Root, SampleIndex(), LegacyRead.Revision, NeverCancel, AcceptCommit);
 TestTrue(TEXT("Explicit rebuild publishes a checked generation"), Migration.bSuccess);
 TestTrue(TEXT("Legacy source index remains preserved after migration"), IFileManager::Get().FileExists(*(Legacy.Root / TEXT("index.json"))));
 TestTrue(TEXT("Explicit clear also removes legacy index files"), ClearIndex(Legacy.Root, Migration.Revision, AcceptCommit).bSuccess && !IFileManager::Get().FileExists(*(Legacy.Root / TEXT("index.json"))));
 const auto Last = PublishIndex(Fixture.Root, SampleIndex(), Recovered.Revision, NeverCancel, AcceptCommit);
 const auto BeforeCorruption = ReadIndex(Fixture.Root, NeverCancel);
 if (TestTrue(TEXT("Corruption fixture is initially valid"), Last.bSuccess && BeforeCorruption.bSuccess && BeforeCorruption.bFound))
 {
  const FString Vectors = Fixture.Root / (TEXT("generation-") + BeforeCorruption.Data.Generation + TEXT(".f32"));
  TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *Vectors);
  if (!Bytes.IsEmpty()) { Bytes[0] ^= 0x40; FFileHelper::SaveArrayToFile(Bytes, *Vectors); }
  const auto Corrupted = ReadIndex(Fixture.Root, NeverCancel);
  TestFalse(TEXT("Changed vector bytes fail checksum before becoming an active index"), Corrupted.bSuccess || Corrupted.bFound);
 }
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatIndexLargeMetadataTest, "NeoStack.NativeChat.Indexing.LargeMetadataRoundTrip",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatIndexLargeMetadataTest::RunTest(const FString&)
{
 using namespace IndexStorageTestsPrivate; using namespace NeoStackProjectIndex; FIndexFixture Fixture; auto Data = SampleIndex();
 Data.Chunks.Reset(); Data.Files.Reset(); Data.Embeddings.Reset(); Data.Dimensions = 1;
 for (int32 I = 0; I < MaxIndexSources; ++I)
 {
  FChunk Chunk; Chunk.Id = FString::Printf(TEXT("c%d"), I); Chunk.SourcePath = FString::Printf(TEXT("Source/f%d.cpp"), I);
  Chunk.SourceType = TEXT("cpp"); Chunk.Text = TEXT("x");
  FFileRecord File; File.SourceType = TEXT("cpp"); File.ChunkIds.Add(Chunk.Id);
  Data.Files.Add(Chunk.SourcePath, MoveTemp(File)); Data.Chunks.Add(MoveTemp(Chunk)); Data.Embeddings.Add(0.5f);
 }
 const auto Published = PublishIndex(Fixture.Root, Data, TEXT(""), NeverCancel, AcceptCommit);
 TestTrue(TEXT("Maximum supported source-count metadata publishes"), Published.bSuccess);
 const auto Read = ReadIndex(Fixture.Root, NeverCancel);
 TestTrue(TEXT("Node preflight admits valid wide schema that the writer produced"), Read.bSuccess && Read.bFound);
 TestEqual(TEXT("All valid source records survive roundtrip"), Read.Data.Files.Num(), MaxIndexSources);
 TestEqual(TEXT("All chunk/vector records survive roundtrip"), Read.Data.Embeddings.Num(), MaxIndexSources);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatEmbeddingValidationTest, "NeoStack.NativeChat.Indexing.EmbeddingValidation",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatEmbeddingValidationTest::RunTest(const FString&)
{
 using namespace IndexStorageTestsPrivate; using namespace NeoStackProjectIndex;
 auto Valid = ValidateEmbeddingResponse(Embeddings({1, 0}, {{0.5, -0.5}, {0.25, -0.25}}), 2, 2);
 TestTrue(TEXT("Out-of-order complete responses are reordered by explicit index"), Valid.bSuccess && Valid.Values.Num() == 4);
 if (Valid.Values.Num() == 4) { TestEqual(TEXT("First vector maps to index0"), Valid.Values[0], 0.25f); TestEqual(TEXT("Second vector maps to index1"), Valid.Values[2], 0.5f); }
 FString Wide = TEXT("{\"data\":["); for (int32 I = 0; I < 10000; ++I) Wide += TEXT("0,"); Wide += TEXT("0]}");
 const TArray<FString> Invalid = {
  TEXT("{\"data\":[{\"embedding\":[1,2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  Embeddings({0, 0}, {{1, 2}, {3, 4}}), Embeddings({0, 2}, {{1, 2}, {3, 4}}),
  Embeddings({-1, 1}, {{1, 2}, {3, 4}}), Embeddings({0, 1}, {{1, 2}, {3}}),
  TEXT("{\"data\":[{\"index\":0.5,\"embedding\":[1,2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  TEXT("{\"data\":[{\"index\":0,\"embedding\":[\"bad\",2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  TEXT("{\"data\":[{\"index\":0,\"embedding\":[1e100,2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  TEXT("{\"data\":[{\"index\":false,\"embedding\":[1,2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  TEXT("{\"data\":[{\"index\":0,\"embedding\":[true,2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  TEXT("{\"data\":[{\"index\":\"0\",\"embedding\":[1,2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  TEXT("{\"data\":[{\"index\":0,\"embedding\":[\"1\",2]},{\"index\":1,\"embedding\":[3,4]}]}"),
  TEXT("{\"data\":[]}"), TEXT("null"), FString::ChrN(10000, TEXT('[')) + FString::ChrN(10000, TEXT(']')),
  Wide
 };
 for (const auto& Json : Invalid)
 {
  const auto Result = ValidateEmbeddingResponse(Json, 2, 2);
  TestFalse(TEXT("Malformed/incomplete/oversized response is rejected"), Result.bSuccess);
  TestTrue(TEXT("Rejected response exposes no partial uninitialized vectors"), Result.Values.IsEmpty());
 }
 TestFalse(TEXT("Zero dimensions are rejected before allocation"), ValidateEmbeddingResponse(TEXT("{}"), 2, 0).bSuccess);
 TestFalse(TEXT("Huge dimensions are rejected before allocation"), ValidateEmbeddingResponse(TEXT("{}"), 2, MAX_int32).bSuccess);
 TestFalse(TEXT("Batch cap is enforced"), ValidateEmbeddingResponse(TEXT("{}"), MAX_int32, 2).bSuccess);
 return true;
}
#endif

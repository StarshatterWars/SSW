// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Extensions/NeoStackExtensionUIMetadata.h"
#include "Extensions/NeoStackIntegrationCatalog.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <atomic>

namespace
{
// Observe only this loader's warnings. Do not suppress global warning capture or
// convert unrelated concurrent telemetry into a metadata test failure.
class FMetadataWarningCapture final : public FOutputDevice
{
public:
 FMetadataWarningCapture() { if(GLog) GLog->AddOutputDevice(this); Count.store(0); }
 ~FMetadataWarningCapture() { if(GLog) GLog->RemoveOutputDevice(this); }
 void Serialize(const TCHAR* Message,ELogVerbosity::Type Verbosity,const FName&) override
 {
  if(Verbosity==ELogVerbosity::Warning && FCString::Strstr(Message,TEXT("Extension UI metadata"))) ++Count;
 }
 int32 Warnings() const { return Count.load(); }
 bool IsMemoryOnly() const override { return true; }
 bool CanBeUsedOnAnyThread() const override { return true; }
 bool CanBeUsedOnMultipleThreads() const override { return true; }
private:
 std::atomic<int32> Count{0};
};

const TCHAR* ValidJson=TEXT(R"JSON({
 "schemaVersion":1,"domain":"world","domainLabel":"World and procedural",
 "sortOrder":42,"agentSummary":"Inspect terrain without changing the project.",
 "enablesAgentTo":["Inspect terrain","Author procedural worlds"],
 "whenToEnable":"When this project uses procedural terrain.","isRecommended":false
})JSON");

TSharedRef<FJsonObject> ValidObject()
{
 TSharedPtr<FJsonObject> Value;
 FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ValidJson),Value);
 return Value.ToSharedRef();
}
FString Serialize(const TSharedRef<FJsonObject>& Value)
{
 FString Text; FJsonSerializer::Serialize(Value,TJsonWriterFactory<>::Create(&Text)); return Text;
}
TMap<FString,FString> ExpectedDomains()
{
 // An independent product expectation: never derive expected domains from the
 // same JSON the loader is being tested against. Keep new folds explicit.
 TMap<FString,FString> Result;
 auto Add=[&](const TCHAR* Domain,const TCHAR* Names)
 {
  TArray<FString> Items; FString(Names).ParseIntoArray(Items,TEXT(","),true);
  for(const auto& Name:Items) Result.Add(Name,Domain);
 };
 Add(TEXT("recommended"),TEXT("Python"));
 Add(TEXT("animation"),TEXT("ChaosOutfit,Chooser,ControlRig,IKRig,MetaHuman,Mutable,PoseSearch,UAFLayering"));
 Add(TEXT("ai"),TEXT("DataRegistry,EQS,GameplayAbilities,GameplayBehaviors,GameplayBehaviorSmartObjects,GameplayInteractions,MassAI,SmartObjects,StateTree"));
 Add(TEXT("vfx"),TEXT("ActorModifier,Avalanche,AvalancheDataLink,AvalancheSceneState,AvalancheSequence,AvalancheTransition,ClonerEffector,DynamicMaterial,DynamicMaterialMediaStreamBridge,MovieRenderPipeline,NDisplay,Niagara,PropertyAnimator,SVGImporter,Composure,MediaCapture"));
 Add(TEXT("world"),TEXT("ChaosFracture,Dataflow,DynamicWind,GameplayCameras,GeometryScripting,MeshTerrain,MeshTerrainWater,Mover,NaniteAssembly,PCG,Text3D,Vegetation,Water"));
 Add(TEXT("input"),TEXT("EnhancedInput,Paper2D"));
 Add(TEXT("pipeline"),TEXT("DMXEngine,DMXProtocol,Interchange,LiveLink,PixelStreaming2,RemoteControl,RemoteControlComponents,RemoteControlProtocolDMX,RemoteControlProtocolMIDI,RemoteControlProtocolOSC,EpicMCP,EpicToolsets"));
 Add(TEXT("audio"),TEXT("AudioCapture,AudioGameplayVolume,AudioModulation,AudioMotorSim,AudioSynesthesia,AudioWidgets,MetaSound,SoundCueTemplates,Soundscape,SoundUtilities,Synthesis,WaveTable"));
 Add(TEXT("dmx"),TEXT("DMXControlConsole,DMXFixtures"));
 Add(TEXT("motion-design"),TEXT("SceneStateDataLink"));
 return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIntegrationMetadataCatalogTest,
 "NeoStack.NativeChat.Settings.IntegrationMetadata.FoldedCatalog",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeIntegrationMetadataCatalogTest::RunTest(const FString&)
{
 FMetadataWarningCapture Warnings;
 FNeoStackIntegrationCatalog Catalog; FString Error;
 const bool bLoadedCatalog=Catalog.Load(Error);
 if(!TestTrue(TEXT("Load actual folded manifest through C++ catalog"),bLoadedCatalog))
 { AddError(Error); return false; }
 auto Expected=ExpectedDomains();
 TestEqual(TEXT("Independent expected integration count"),Expected.Num(),76);
 TestEqual(TEXT("Actual folded catalog has all 76 resources"),Catalog.GetIntegrations().Num(),76);
 TMap<FString,FString> Labels;
 int32 Loaded=0;
 for(const auto& Descriptor:Catalog.GetIntegrations())
 {
  const FString Name=FPaths::GetCleanFilename(FPaths::GetPath(Descriptor.MetadataPath));
  const FString* Domain=Expected.Find(Name);
  if(!TestNotNull(TEXT("Every shipped fold has an explicit domain expectation: ")+Name,Domain)) continue;
  const FString Path=FPaths::Combine(FPaths::GetPath(Catalog.GetManifestPath()),Descriptor.MetadataPath);
  FNeoStackExtensionUIMetadata Metadata;
  if(!TestTrue(TEXT("Actual file loader accepts ")+Name,FNeoStackExtensionUIMetadataLoader::LoadFromFile(Descriptor.LegacyPluginName,Path,Metadata))) continue;
  ++Loaded;
  TestTrue(Name+TEXT(" publishes usable metadata"),Metadata.bHasMetadata);
  TestEqual(Name+TEXT(" has exact v1 metadata"),Metadata.SchemaVersion,1);
  TestEqual(Name+TEXT(" retains its intended grouping key"),Metadata.Domain,*Domain);
  TestFalse(Name+TEXT(" has a readable group label"),Metadata.DomainLabel.TrimStartAndEnd().IsEmpty());
  TestFalse(Name+TEXT(" has agent guidance"),Metadata.AgentSummary.TrimStartAndEnd().IsEmpty());
  TestFalse(Name+TEXT(" has enablement guidance"),Metadata.WhenToEnable.TrimStartAndEnd().IsEmpty());
  TestTrue(Name+TEXT(" preserves at least one capability"),!Metadata.EnablesAgentTo.IsEmpty());
  for(const auto& Capability:Metadata.EnablesAgentTo) TestFalse(Name+TEXT(" has no blank capabilities"),Capability.TrimStartAndEnd().IsEmpty());
  if(*Domain==TEXT("audio")) TestEqual(Name+TEXT(" shares stable Audio label"),Metadata.DomainLabel,FString(TEXT("Audio")));
  if(*Domain==TEXT("dmx")) TestEqual(Name+TEXT(" keeps DMX label"),Metadata.DomainLabel,FString(TEXT("DMX")));
  if(*Domain==TEXT("motion-design")) TestEqual(Name+TEXT(" keeps Motion Design label"),Metadata.DomainLabel,FString(TEXT("Motion Design")));
  Labels.Add(Name,Metadata.DomainLabel); Expected.Remove(Name);
 }
 TestEqual(TEXT("All 76 actual resources loaded, not an empty successful loop"),Loaded,76);
 TestTrue(TEXT("No expected fold was missed or loaded twice"),Expected.IsEmpty());
 TestEqual(TEXT("Established recommended grouping label is stable"),Labels.FindRef(TEXT("Python")),FString(TEXT("Recommended")));
 TestEqual(TEXT("Established world grouping label is stable"),Labels.FindRef(TEXT("PCG")),FString(TEXT("World and procedural")));
 TestEqual(TEXT("Established animation grouping label is stable"),Labels.FindRef(TEXT("ControlRig")),FString(TEXT("Animation and characters")));
 TestEqual(TEXT("Valid folded catalog emits no metadata warnings"),Warnings.Warnings(),0);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIntegrationMetadataSchemaTest,
 "NeoStack.NativeChat.Settings.IntegrationMetadata.SchemaContract",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeIntegrationMetadataSchemaTest::RunTest(const FString&)
{
 FMetadataWarningCapture Warnings;
 FNeoStackExtensionUIMetadata Parsed; FString Error=TEXT("previous error");
 if(!TestTrue(TEXT("Valid v1 fixture parses"),FNeoStackExtensionUIMetadataLoader::ParseJson(ValidJson,Parsed,Error))) return false;
 TestTrue(TEXT("Success clears prior diagnostic"),Error.IsEmpty());
 TestTrue(TEXT("Capability order is preserved"),Parsed.EnablesAgentTo==TArray<FString>({TEXT("Inspect terrain"),TEXT("Author procedural worlds")}));
 TestEqual(TEXT("Sort order remains exact"),Parsed.SortOrder,42);
 TestEqual(TEXT("Display label remains verbatim"),Parsed.DomainLabel,FString(TEXT("World and procedural")));
 auto Invalid=[&](const TCHAR* Description,const TCHAR* Field,TSharedPtr<FJsonValue> Value)
 {
  auto Object=ValidObject(); if(Value) Object->SetField(Field,Value); else Object->RemoveField(Field);
  FNeoStackExtensionUIMetadata Output=Parsed; FString Diagnostic;
  TestFalse(Description,FNeoStackExtensionUIMetadataLoader::ParseJson(Serialize(Object),Output,Diagnostic));
  TestTrue(FString(Description)+TEXT(" identifies the bad field"),Diagnostic.Contains(Field));
  TestTrue(FString(Description)+TEXT(" clears previous usable metadata"),!Output.bHasMetadata && Output.Domain.IsEmpty() && Output.DomainLabel.IsEmpty() && Output.AgentSummary.IsEmpty() && Output.WhenToEnable.IsEmpty() && Output.EnablesAgentTo.IsEmpty());
 };
 for(const TCHAR* Required:{TEXT("schemaVersion"),TEXT("domain"),TEXT("domainLabel"),TEXT("sortOrder"),TEXT("agentSummary"),TEXT("enablesAgentTo"),TEXT("whenToEnable"),TEXT("isRecommended")})
  Invalid(*FString::Printf(TEXT("Missing required %s rejects"),Required),Required,nullptr);
 Invalid(TEXT("Fractional version must not be truncated to1"),TEXT("schemaVersion"),MakeShared<FJsonValueNumber>(1.5));
 Invalid(TEXT("Future schema rejects"),TEXT("schemaVersion"),MakeShared<FJsonValueNumber>(2));
 Invalid(TEXT("Huge schema rejects without integer overflow"),TEXT("schemaVersion"),MakeShared<FJsonValueNumber>(1e20));
 Invalid(TEXT("String schema is not coerced"),TEXT("schemaVersion"),MakeShared<FJsonValueString>(TEXT("1")));
 Invalid(TEXT("Boolean schema is not coerced"),TEXT("schemaVersion"),MakeShared<FJsonValueBoolean>(true));
 Invalid(TEXT("Null schema rejects"),TEXT("schemaVersion"),MakeShared<FJsonValueNull>());
 Invalid(TEXT("Unknown grouping key rejects"),TEXT("domain"),MakeShared<FJsonValueString>(TEXT("unrecognized-domain")));
 Invalid(TEXT("Numeric grouping key rejects"),TEXT("domain"),MakeShared<FJsonValueNumber>(1));
 for(const TCHAR* Field:{TEXT("domainLabel"),TEXT("agentSummary"),TEXT("whenToEnable")})
 {
  Invalid(*FString::Printf(TEXT("Blank %s rejects"),Field),Field,MakeShared<FJsonValueString>(TEXT(" \t\n")));
  Invalid(*FString::Printf(TEXT("Numeric %s rejects"),Field),Field,MakeShared<FJsonValueNumber>(1));
 }
 Invalid(TEXT("Fractional sort order rejects"),TEXT("sortOrder"),MakeShared<FJsonValueNumber>(0.5));
 Invalid(TEXT("Negative sort order rejects"),TEXT("sortOrder"),MakeShared<FJsonValueNumber>(-1));
 Invalid(TEXT("Out-of-range sort order rejects"),TEXT("sortOrder"),MakeShared<FJsonValueNumber>(2147483648.0));
 Invalid(TEXT("String sort order is not coerced"),TEXT("sortOrder"),MakeShared<FJsonValueString>(TEXT("42")));
 Invalid(TEXT("String boolean is not coerced"),TEXT("isRecommended"),MakeShared<FJsonValueString>(TEXT("false")));
 Invalid(TEXT("Numeric boolean is not coerced"),TEXT("isRecommended"),MakeShared<FJsonValueNumber>(0));
 Invalid(TEXT("Unknown property violates closed v1 schema"),TEXT("unrecognizedProperty"),MakeShared<FJsonValueBoolean>(true));
 Invalid(TEXT("Scalar capability list rejects"),TEXT("enablesAgentTo"),MakeShared<FJsonValueString>(TEXT("Inspect terrain")));
 Invalid(TEXT("Empty capability list rejects"),TEXT("enablesAgentTo"),MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>()));
 TArray<TSharedPtr<FJsonValue>> Mixed{MakeShared<FJsonValueString>(TEXT("Valid capability")),MakeShared<FJsonValueNumber>(5)};
 Invalid(TEXT("Mixed list rejects instead of silently discarding numeric capability"),TEXT("enablesAgentTo"),MakeShared<FJsonValueArray>(Mixed));
 Mixed.Last()=MakeShared<FJsonValueString>(TEXT(" "));
 Invalid(TEXT("Mixed list rejects instead of silently discarding blank capability"),TEXT("enablesAgentTo"),MakeShared<FJsonValueArray>(Mixed));
 for(const TCHAR* Field:{TEXT("$schema"),TEXT("name")})
 {
  Invalid(*FString::Printf(TEXT("Wrong typed optional %s rejects"),Field),Field,MakeShared<FJsonValueBoolean>(true));
  Invalid(*FString::Printf(TEXT("Blank optional %s rejects"),Field),Field,MakeShared<FJsonValueString>(TEXT(" ")));
 }
 for(const TCHAR* Field:{TEXT("isBetaVersion"),TEXT("isExperimentalVersion")})
  Invalid(*FString::Printf(TEXT("Wrong typed optional %s rejects"),Field),Field,MakeShared<FJsonValueString>(TEXT("false")));
 for(const TCHAR* Raw:{TEXT("{"),TEXT("[]"),TEXT("null"),TEXT("\"text\"")})
 {
  FNeoStackExtensionUIMetadata Output=Parsed;
  TestFalse(TEXT("Malformed or non-object JSON rejects"),FNeoStackExtensionUIMetadataLoader::ParseJson(Raw,Output,Error));
  TestTrue(TEXT("Invalid root clears old metadata and supplies diagnostic"),!Output.bHasMetadata && Output.Domain.IsEmpty() && !Error.IsEmpty());
 }
 for(const TCHAR* Domain:{TEXT("recommended"),TEXT("animation"),TEXT("ai"),TEXT("vfx"),TEXT("world"),TEXT("input"),TEXT("pipeline"),TEXT("audio"),TEXT("dmx"),TEXT("motion-design")})
 {
  auto Object=ValidObject(); Object->SetStringField(TEXT("domain"),Domain);
  Object->SetStringField(TEXT("$schema"),TEXT("../../../Source/NeoStackAI/Resources/ExtensionUI.schema.json"));
  Object->SetStringField(TEXT("name"),TEXT("Fixture")); Object->SetBoolField(TEXT("isBetaVersion"),true); Object->SetBoolField(TEXT("isExperimentalVersion"),false);
  Object->SetNumberField(TEXT("sortOrder"),0); Object->SetBoolField(TEXT("isRecommended"),true);
  Error=TEXT("stale failure");
  TestTrue(FString(Domain)+TEXT(" supported domain and optional fields parse"),FNeoStackExtensionUIMetadataLoader::ParseJson(Serialize(Object),Parsed,Error));
  TestTrue(TEXT("Valid parse after failures is usable with a cleared error"),Parsed.bHasMetadata && Parsed.bIsRecommended && Error.IsEmpty());
  TestEqual(TEXT("Zero sort order is valid"),Parsed.SortOrder,0);
 }
 TestEqual(TEXT("Intentional parse failures do not log warnings"),Warnings.Warnings(),0);
 return true;
}
#endif

// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RegistryAgentSetup.h"
#include "ACPRegistryClient.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FManagedRegistryAgentFallbackTest, "NeoStack.NativeChat.Settings.ManagedRegistryFallback",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FManagedRegistryAgentFallbackTest::RunTest(const FString&)
{
 const FString Project = TEXT("C:/fixture/project/");
 const TArray<FString> Selected{TEXT("claude-acp"), TEXT("codex-acp"), TEXT("not-in-catalog")};
 TMap<FString, FACPRegistryAgent> Catalog;
 int32 Lookups = 0;
 auto Lookup = [&](const FString& Id) -> const FACPRegistryAgent* { ++Lookups; return Catalog.Find(Id); };
 const auto Missing = NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs(Selected, Lookup, Project, {});
 TestEqual(TEXT("Both saved managed choices survive an unavailable catalog"), Missing.Num(), 2);
 TestEqual(TEXT("Only explicitly saved IDs are looked up"), Lookups, Selected.Num());
 for (const TCHAR* Id : {TEXT("claude-acp"), TEXT("codex-acp")})
 {
  const auto* Config = Missing.FindByPredicate([Id](const FACPAgentConfig& Row) { return Row.RegistryId == Id; });
  if (!TestNotNull(TEXT("Exact managed registry identity retained"), Config)) continue;
  TestEqual(TEXT("Unknown catalog uses the saved ID as its display label"), Config->AgentName, FString(Id));
  TestTrue(TEXT("Managed launch admission remains independent of catalog availability"), Config->Status == EACPAgentStatus::Available);
  TestTrue(TEXT("Saved selection does not certify runtime or authentication"), Config->StatusMessage.Contains(TEXT("catalog details are unavailable"))
   && Config->StatusMessage.Contains(TEXT("Settings > Agents")) && Config->StatusMessage.Contains(TEXT("have not been checked")));
  TestTrue(TEXT("Fallback invents no launch, catalog, or gateway metadata"), Config->ExecutablePath.IsEmpty()
   && Config->Arguments.IsEmpty() && Config->EnvironmentVariables.IsEmpty() && Config->ApiKey.IsEmpty()
   && Config->ModelId.IsEmpty() && Config->IconUrl.IsEmpty() && Config->GatewayProviderId.IsEmpty() && !Config->bIsBuiltIn);
  TestEqual(TEXT("Project context is preserved without probing it"), Config->WorkingDirectory, Project);
 }
 TestEqual(TEXT("Missing nonmanaged IDs gain no invented adapter"), Missing.FilterByPredicate(
  [](const FACPAgentConfig& Row) { return Row.RegistryId == TEXT("not-in-catalog"); }).Num(), 0);
 Lookups = 0;
 TestTrue(TEXT("No saved selections means no automatic managed agents"), NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs({}, Lookup, Project, {}).IsEmpty());
 TestEqual(TEXT("No selection performs no catalog lookup"), Lookups, 0);
 const auto Disabled = NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs({TEXT("codex-acp")}, Lookup, Project, {});
 TestTrue(TEXT("Removing a saved Claude selection removes only its fallback"), Disabled.Num() == 1 && Disabled[0].RegistryId == TEXT("codex-acp"));
 const auto Duplicate = NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs({TEXT("codex-acp"), TEXT("codex-acp")}, Lookup, Project, {});
 TestEqual(TEXT("Duplicate saved IDs cannot duplicate the managed identity"), Duplicate.Num(), 1);

 TSet<FString> Reserved{TEXT("codex-acp"), TEXT("codex-acp (saved selection)"), TEXT("claude-acp")};
 const auto Collision = NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs(Selected, Lookup, Project, Reserved);
 for (const auto& Config : Collision)
  TestFalse(TEXT("Fallback cannot steal a built-in/custom session name"), Reserved.Contains(Config.AgentName));
 const auto* CodexCollision = Collision.FindByPredicate([](const FACPAgentConfig& Row) { return Row.RegistryId == TEXT("codex-acp"); });
 TestTrue(TEXT("Name disambiguation retains exact managed routing identity"), CodexCollision && CodexCollision->AgentName == TEXT("codex-acp (saved selection 2)"));

 FACPRegistryAgent Claude; Claude.Id = TEXT("claude-acp"); Claude.Name = TEXT("Publisher Claude name"); Claude.IconUrl = TEXT("https://example.test/claude.svg");
 FACPRegistryAgent Codex; Codex.Id = TEXT("codex-acp"); Codex.Name = TEXT("Publisher Codex name"); Codex.IconUrl = TEXT("https://example.test/codex.svg");
 Catalog.Add(Claude.Id, Claude); Catalog.Add(Codex.Id, Codex);
 const auto Restored = NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs(Selected, Lookup, Project, Reserved);
 TestEqual(TEXT("Catalog restoration replaces fallback entries instead of retaining duplicates"), Restored.Num(), 2);
 for (const auto& Config : Restored)
 {
  const auto* Agent = Catalog.Find(Config.RegistryId);
  TestTrue(TEXT("Restored metadata follows the original catalog configuration path"), Agent && Config.AgentName == Agent->Name
   && Config.IconUrl == Agent->IconUrl && Config.Status == EACPAgentStatus::Available && Config.StatusMessage.IsEmpty());
 }
 // Another selected catalog agent can legitimately use the raw managed ID as
 // its display name. Keep its established routing key regardless of list order.
 FACPRegistryAgent Other; Other.Id = TEXT("other-agent"); Other.Name = TEXT("codex-acp"); Catalog.Add(Other.Id, Other); Catalog.Remove(Codex.Id);
 const auto CatalogCollision = NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs({TEXT("codex-acp"), Other.Id}, Lookup, Project, {});
 const auto* OtherConfig = CatalogCollision.FindByPredicate([&](const FACPAgentConfig& Row) { return Row.RegistryId == Other.Id; });
 const auto* SavedCodex = CatalogCollision.FindByPredicate([](const FACPAgentConfig& Row) { return Row.RegistryId == TEXT("codex-acp"); });
 TestTrue(TEXT("Known catalog name remains associated with its original identity"), OtherConfig && OtherConfig->AgentName == Other.Name);
 TestTrue(TEXT("Missing managed choice cannot alias another catalog agent"), SavedCodex && SavedCodex->AgentName != Other.Name);
 Catalog.Add(TEXT("claude-acp"), Other);
 TestTrue(TEXT("Mismatched catalog identity is refused without fabricating a fallback"), NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs({TEXT("claude-acp")}, Lookup, Project, {}).IsEmpty());
 return true;
}
#endif

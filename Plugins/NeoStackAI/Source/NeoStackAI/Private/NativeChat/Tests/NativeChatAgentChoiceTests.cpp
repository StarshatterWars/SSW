// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatAgentChoice.h"
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SExpandableArea.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentChoiceTest,"NeoStack.NativeChat.FirstUse.AgentChoice",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeAgentChoiceTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 FACPRegistryAgent Package; Package.Id=TEXT("fixture-package"); Package.Name=TEXT("Package agent"); Package.Distribution.NpxPackage=TEXT("fixture-acp@1.0");
 auto Uvx=Package; Uvx.Id=TEXT("uvx-only"); Uvx.Distribution.NpxPackage.Reset(); Uvx.Distribution.UvxPackage=TEXT("unsupported");
 auto Binary=Uvx; Binary.Id=TEXT("binary"); Binary.Distribution.UvxPackage.Reset(); Binary.Distribution.BinaryTargets.Add(TEXT("windows-x86_64"),{});
 auto Other=Binary; Other.Id=TEXT("other-platform"); Other.Distribution.BinaryTargets.Reset(); Other.Distribution.BinaryTargets.Add(TEXT("darwin-aarch64"),{});
 const auto Choices=NativeAgentChoices({}, {Package,Uvx,Binary,Other,Package},TEXT("windows-x86_64"));
 TestEqual(TEXT("Fresh chooser includes supported package/binary and two offline managed identities"),Choices.Num(),4);
 TestFalse(TEXT("Unsupported uvx and other platform never offered"),Choices.ContainsByPredicate([](const auto& C) { return C.RegistryId==TEXT("uvx-only") || C.RegistryId==TEXT("other-platform"); }));
 bool Current=true, Accept=false; int32 Calls=0; FString Selected;
 const auto W=BuildNativeAgentChoice(Choices,[&](const FNativeAgentChoice& C,FString& Error) { ++Calls; Selected=C.RegistryId; Error=TEXT("Fixture failure"); return Accept; },TAttribute<bool>::CreateLambda([&] { return Current; }),280.f);
 auto Start=OnboardingTests::Button(W,TEXT("NativeChat.AgentChoice.Start"));
 if (!TestTrue(TEXT("One primary action exists"),Start.IsValid())) return false;
 TestFalse(TEXT("No implicit selection or preparation"),Start->IsEnabled()); TestEqual(TEXT("Construction has no side effects"),Calls,0);
 TestTrue(TEXT("Closed picker has a selected identity icon"),OnboardingTests::Find(W,TEXT("NativeChat.AgentChoice.SelectedIcon")).IsValid());
 TestTrue(TEXT("Select exact uninstalled registry choice"),SelectNativeAgentChoiceForTest(W,TEXT("fixture-package")));
 // Selection changes a cached Slate enabled attribute; evaluate it as the next frame would.
 W->SlatePrepass();
 TestTrue(TEXT("Selection enables the rendered primary action"),Start->IsEnabled());
 Start->SimulateClick(); W->SlatePrepass();
 TestEqual(TEXT("First explicit action exercises failed preparation"),Calls,1);
 TestTrue(TEXT("Failed preparation keeps an inline recovery"),OnboardingTests::Find(W,TEXT("NativeChat.AgentChoice.Error")).IsValid() && Start->IsEnabled());
 const auto Details=StaticCastSharedPtr<SExpandableArea>(OnboardingTests::Find(W,TEXT("NativeChat.AgentChoice.Details")));
 if (!TestTrue(TEXT("Failure has one accessible diagnostics disclosure"),Details.IsValid())) return false;
 Details->SetExpanded(true); W->SlatePrepass();
 TestTrue(TEXT("Expanded failure is readable without a tooltip"),OnboardingTests::Find(W,TEXT("NativeChat.AgentChoice.FailureDetail")).IsValid());
 Accept=true; Start->SimulateClick();
 TestEqual(TEXT("Retry retains exact identity"),Selected,FString(TEXT("fixture-package")));
 TestEqual(TEXT("Retry attempted twice"),Calls,2); Start->SimulateClick(); TestEqual(TEXT("Successful handoff cannot repeat"),Calls,2);
 Current=false; Start->SimulateClick(); TestEqual(TEXT("Hidden page rejects retained action"),Calls,2);
 return true;
}
#endif

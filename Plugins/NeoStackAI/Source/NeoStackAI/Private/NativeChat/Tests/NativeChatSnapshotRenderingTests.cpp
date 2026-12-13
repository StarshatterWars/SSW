// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "ACPSessionManager.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatPresentation.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"

// Isolated canonical service, not the editor's provider/session/store. Aliasing
// shared ownership keeps this manager alive through worker cancellation too.
class FNativeChatSnapshotRenderingFixture
{
public:
 FACPSessionManager Manager;
 FString Id = TEXT("native-snapshot-rendering-fixture");
 FACPChatMessage Earlier, Tail;
 FNativeChatSnapshotRenderingFixture()
 {
  Earlier.Role = EACPMessageRole::User;
  FACPContentBlock Prompt; Prompt.Text = TEXT("Earlier snapshot message stays selected."); Earlier.ContentBlocks.Add(Prompt);
  Tail.Role = EACPMessageRole::Assistant; Tail.bIsStreaming = true;
  FACPContentBlock Answer; Answer.Text = TEXT("Snapshot tail before replacement."); Answer.bIsStreaming = true; Tail.ContentBlocks.Add(Answer);
  FACPActiveSession Session; Session.Metadata.SessionId = Id; Session.bIsLoadingHistory = true;
  Session.Messages = {Earlier, Tail}; Manager.ActiveSessions.Add(Id, MoveTemp(Session));
  Manager.InitializeSnapshotSession(Id); Manager.QueueMessageChange(Id,0); Manager.QueueMessageChange(Id,1); Manager.FlushMessageChanges();
 }
 void Replace()
 {
  Tail.ContentBlocks[0].Text = TEXT("Snapshot replacement ") + FString::ChrN(3500,TEXT('x'));
  Manager.UpdateMessage(Id,1,Tail); Manager.FlushMessageChanges();
 }
 void Append()
 {
  Manager.AppendStreamingText(Id,1,EACPContentBlockType::Text,TEXT(" after capture"));
  Tail.ContentBlocks[0].Text += TEXT(" after capture"); Manager.FlushMessageChanges();
 }
};
namespace
{
TSharedPtr<SMultiLineEditableText> FindSnapshotText(const TSharedRef<SWidget>& Widget,const FString& Prefix,bool bComposer=false)
{
 if (Widget->GetTypeAsString() == (bComposer ? TEXT("SNativeComposerText") : TEXT("SNativeMessageText")))
 {
  auto Text=StaticCastSharedRef<SMultiLineEditableText>(Widget);
  if (bComposer || Text->GetText().ToString().StartsWith(Prefix)) return Text;
 }
 auto* Children=Widget->GetChildren();
 for(int32 Index=0;Index<Children->Num();++Index) if(auto Text=FindSnapshotText(Children->GetChildAt(Index),Prefix,bComposer)) return Text;
 return nullptr;
}
class FNativeSnapshotSelectionCheck : public IAutomationLatentCommand
{
public:
 FNativeSnapshotSelectionCheck(FAutomationTestBase* InTest,TSharedRef<FNativeChatSnapshotRenderingFixture,ESPMode::ThreadSafe> InFixture,
  TSharedRef<SWindow> InWindow,TSharedRef<SWidget> InWidget)
  :Test(InTest),Fixture(InFixture),Window(InWindow),Widget(InWidget) {}
 bool Update() override
 {
  using namespace NeoStackNativeChat;
  const double Now=FPlatformTime::Seconds();
  if(Now-Started>30) { Test->AddError(TEXT("Live snapshot selection test timed out")); return Finish(); }
  if(Now-Changed<0.2) return false;
  if(Step==0)
  {
   if(LiveSnapshotTextForTest(Widget,Fixture->Earlier.MessageId)!=Fixture->Earlier.ContentBlocks[0].Text) return false;
   Earlier=FindSnapshotText(Widget,TEXT("Earlier snapshot message")); Composer=FindSnapshotText(Widget,TEXT(""),true);
   if(!Earlier || !Composer) return false;
   FSlateApplication::Get().SetKeyboardFocus(Earlier); Earlier->SelectAllText();
   Original=Earlier->GetText().ToString(); Position=Earlier->GetCachedGeometry().GetAbsolutePosition();
   Fixture->Replace(); FlushLiveSnapshotForTest(Widget);
   Test->TestTrue(TEXT("Composer remains enabled during acquisition"),Composer->IsEnabled());
   Composer->SetText(FText::FromString(TEXT("Draft retained during snapshot work")));
   ++Step; Changed=Now; return false;
  }
  if(Step==1)
  {
   if(!IsLiveSnapshotReadyForTest(Widget)) return false;
   Test->TestTrue(TEXT("Ready snapshot preserves selected earlier widget"),FindSnapshotText(Widget,TEXT("Earlier snapshot message"))==Earlier && Earlier->AnyTextSelected() && Earlier->HasKeyboardFocus());
   Test->TestEqual(TEXT("Selection text remains exact while publication waits"),Earlier->GetText().ToString(),Original);
   Test->TestTrue(TEXT("Selection anchor stays in place"),Earlier->GetCachedGeometry().GetAbsolutePosition().Equals(Position,0.5));
   Test->TestEqual(TEXT("Draft survives asynchronous snapshot work"),Composer->GetText().ToString(),FString(TEXT("Draft retained during snapshot work")));
   Fixture->Append(); FlushLiveSnapshotForTest(Widget);
   ++Step; Changed=Now; return false;
  }
  if(Step==2)
  {
   Test->TestTrue(TEXT("New dirty text does not replace selected content"),Earlier->AnyTextSelected());
   const FModifierKeysState Modifiers;
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right,Modifiers,0,false,0,0));
   FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right,Modifiers,0,false,0,0));
   ++Step; Changed=Now; return false;
  }
  if(LiveSnapshotTextForTest(Widget,Fixture->Tail.MessageId)!=Fixture->Tail.ContentBlocks[0].Text) return false;
  Test->TestFalse(TEXT("Deselecting publishes and drains ready state"),IsLiveSnapshotReadyForTest(Widget));
  Test->TestTrue(TEXT("Dirty suffix catches up through incremental projection"),PresentationStatsForTest(Widget).AcceptedAppends>=1);
  Test->TestFalse(TEXT("Snapshot publication preserves explicit reading mode"),IsFollowingLatestForTest(Widget));
  Test->TestEqual(TEXT("Draft remains intact after publication"),Composer->GetText().ToString(),FString(TEXT("Draft retained during snapshot work")));
  return Finish();
 }
private:
 bool Finish()
 {
  Earlier.Reset(); Composer.Reset(); NeoStackNativeChat::ShutdownForTest(Widget);
  Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); return true;
 }
 FAutomationTestBase* Test;
 TSharedRef<FNativeChatSnapshotRenderingFixture,ESPMode::ThreadSafe> Fixture;
 TSharedRef<SWindow> Window; TSharedRef<SWidget> Widget;
 TSharedPtr<SMultiLineEditableText> Earlier,Composer;
 FString Original; FVector2D Position;
 int32 Step=0; double Started=FPlatformTime::Seconds(),Changed=Started;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSnapshotRenderingTest,"NeoStack.NativeChat.LiveSnapshotSelectionRendering",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSnapshotRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 if(!TestTrue(TEXT("Slate initialized for live snapshot rendering"),FSlateApplication::IsInitialized())) return false;
 auto Fixture=MakeShared<FNativeChatSnapshotRenderingFixture,ESPMode::ThreadSafe>();
 TSharedRef<FACPSessionManager,ESPMode::ThreadSafe> Manager(Fixture,&Fixture->Manager);
 auto Widget=NeoStackNativeChat::CreateLiveSnapshotForTest(Manager,Fixture->Id);
 auto Window=SNew(SWindow).Title(FText::FromString(TEXT("Live snapshot selection test"))).ClientSize(FVector2D(920,780))[Widget];
 FSlateApplication::Get().AddWindow(Window);
 ADD_LATENT_AUTOMATION_COMMAND(FNativeSnapshotSelectionCheck(this,Fixture,Window,Widget));
 return true;
}
#endif

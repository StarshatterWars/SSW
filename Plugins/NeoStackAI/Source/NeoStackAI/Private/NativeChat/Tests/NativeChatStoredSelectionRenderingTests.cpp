// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "Chat/ChatStore.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"

namespace StoredSelectionRenderingTestsPrivate
{
const FString FixtureId=TEXT("native-stored-selection-fixture");
const FGuid EarlierId(0x53544f52,0x45444849,0,11), TailId(0x53544f52,0x45444849,0,12), OlderId(0x53544f52,0x45444849,0,10);
const FString EarlierText=TEXT("Earlier saved message stays selected.");
const FString TailText=TEXT("Saved answer before loading older history.");
FNeoStackStoredMessage StoredMessage(int32 Index,const FGuid& Id,const FString& Text,EACPMessageRole Role)
{
 FNeoStackStoredMessage Result; Result.MessageIndex=Index; Result.Message.MessageId=Id; Result.Message.Role=Role;
 FACPContentBlock Part; Part.Text=Text; Result.Message.ContentBlocks.Add(MoveTemp(Part)); return Result;
}
FNeoStackStoredMessagePage SavedPage(const FString& Answer)
{
 FNeoStackStoredMessagePage Page;
 Page.Messages.Add(StoredMessage(10,EarlierId,EarlierText,EACPMessageRole::User));
 Page.Messages.Add(StoredMessage(11,TailId,Answer,EACPMessageRole::Assistant));
 Page.NextBeforeIndex=10; Page.NextAfterIndex=11; Page.bHasOlder=true; return Page;
}
FGuid IndexedId(int32 Index) { return FGuid(0x57494e44,0x4f575445,0,Index+1); }
FNeoStackStoredMessagePage IndexedPage(int32 First)
{
 FNeoStackStoredMessagePage Page;
 for(int32 Index=First;Index<First+100;++Index)
  Page.Messages.Add(StoredMessage(Index,IndexedId(Index),FString::Printf(TEXT("Saved window message %d."),Index),EACPMessageRole::User));
 Page.NextBeforeIndex=First; Page.NextAfterIndex=First+99;
 Page.bHasOlder=First>0; Page.bHasNewer=First<200; return Page;
}
TSharedPtr<SMultiLineEditableText> FindStoredText(const TSharedRef<SWidget>& Widget,const FString& Prefix,bool bComposer=false)
{
 if(Widget->GetTypeAsString()==(bComposer ? TEXT("SNativeComposerText") : TEXT("SNativeMessageText")))
 {
  auto Text=StaticCastSharedRef<SMultiLineEditableText>(Widget);
  if(bComposer || Text->GetText().ToString().StartsWith(Prefix)) return Text;
 }
 auto* Children=Widget->GetChildren();
 for(int32 Index=0;Index<Children->Num();++Index)
  if(auto Text=FindStoredText(Children->GetChildAt(Index),Prefix,bComposer)) return Text;
 return nullptr;
}
class FStoredSelectionCheck final : public IAutomationLatentCommand
{
public:
 FStoredSelectionCheck(FAutomationTestBase* InTest,TSharedRef<SWindow> InWindow,TSharedRef<SWidget> InWidget)
  :Test(InTest),Window(InWindow),Widget(InWidget) {}
 bool Update() override
 {
  using namespace NeoStackNativeChat;
  const double Now=FPlatformTime::Seconds();
  if(Now-Started>30) { Test->AddError(FString::Printf(TEXT("Stored history selection test timed out at step %d"),Step)); return Finish(); }
  if(Now-Changed<0.2) return false;
  if(Step==0)
  {
   if(!IsStoredHistorySettledForTest(Widget) || LiveSnapshotTextForTest(Widget,TailId)!=TailText) return false;
   Earlier=FindStoredText(Widget,EarlierText); Composer=FindStoredText(Widget,TEXT(""),true);
   if(!Earlier || !Composer) return false;
   FSlateApplication::Get().SetKeyboardFocus(Earlier); Earlier->SelectAllText();
   Position=Earlier->GetCachedGeometry().GetAbsolutePosition();
   Composer->SetText(FText::FromString(TEXT("Saved-history draft remains editable")));
   FNeoStackStoredMessagePage Older;
   Older.Messages.Add(StoredMessage(9,OlderId,TEXT("Older saved context."),EACPMessageRole::Assistant));
   Older.NextBeforeIndex=Older.NextAfterIndex=9;
   QueueStoredHistoryForTest(Widget,MoveTemp(Older),true);
   Test->TestTrue(TEXT("Composer stays enabled while history source is prepared"),Composer->IsEnabled());
   ++Step; Changed=Now; return false;
  }
  if(Step==1)
  {
   if(!IsLiveSnapshotReadyForTest(Widget)) return false;
   Test->TestTrue(TEXT("Prepared older page retains selected widget and focus"),
    FindStoredText(Widget,EarlierText)==Earlier && Earlier->AnyTextSelected() && Earlier->HasKeyboardFocus());
   Test->TestTrue(TEXT("Selected saved-message geometry remains stable before publication"),Earlier->GetCachedGeometry().GetAbsolutePosition().Equals(Position,0.5));
   Test->TestEqual(TEXT("Selected text stays exact"),Earlier->GetSelectedText().ToString(),EarlierText);
   Test->TestTrue(TEXT("Unpublished older page is not visible"),LiveSnapshotTextForTest(Widget,OlderId).IsEmpty());
   const FModifierKeysState Modifiers;
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right,Modifiers,0,false,0,0));
   FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right,Modifiers,0,false,0,0));
   ++Step; Changed=Now; return false;
  }
  if(Step==2)
  {
   if(!IsStoredHistorySettledForTest(Widget) || LiveSnapshotTextForTest(Widget,OlderId).IsEmpty()) return false;
   Test->TestEqual(TEXT("Older page keeps original message indices"),WindowStartForTest(Widget),9);
   Test->TestEqual(TEXT("Older page prepends without dropping current messages"),RetainedMessagesForTest(Widget),3);
   Test->TestEqual(TEXT("Retained answer remains exact"),LiveSnapshotTextForTest(Widget,TailId),TailText);
   Earlier=FindStoredText(Widget,EarlierText); if(!Earlier) return false;
   FSlateApplication::Get().SetKeyboardFocus(Earlier); Earlier->SelectAllText();
   QueueStoredHistoryForTest(Widget,SavedPage(TEXT("Obsolete saved revision ")+FString::ChrN(3500,TEXT('x'))));
   ++Step; Changed=Now; return false;
  }
  if(Step==3)
  {
   if(!IsLiveSnapshotReadyForTest(Widget)) return false;
   Test->TestEqual(TEXT("Ready replacement waits behind earlier selection"),LiveSnapshotTextForTest(Widget,TailId),TailText);
   // Same ID, new view lifetime: old ready data must not pass a string-only gate.
   SwitchStoredHistoryForTest(Widget,FixtureId);
   Test->TestFalse(TEXT("Same-session generation change cancels ready stage"),IsLiveSnapshotReadyForTest(Widget));
   Test->TestTrue(TEXT("Old document is cleared on new view lifetime"),LiveSnapshotTextForTest(Widget,TailId).IsEmpty());
   FSlateApplication::Get().SetKeyboardFocus(Composer);
   Earlier.Reset();
   QueueStoredHistoryForTest(Widget,SavedPage(TEXT("Current saved revision after reopening.")));
   ++Step; Changed=Now; return false;
  }
  if(Step==4)
  {
   if(!IsStoredHistorySettledForTest(Widget) || LiveSnapshotTextForTest(Widget,TailId)!=TEXT("Current saved revision after reopening.")) return false;
   Test->TestFalse(TEXT("Stale preparation does not report a current-page failure"),HasStoredHistoryFailureForTest(Widget));
   Test->TestEqual(TEXT("Reopened page contains exact current two-message window"),RetainedMessagesForTest(Widget),2);
   QueueStoredHistoryForTest(Widget,IndexedPage(200)); ++Step; Changed=Now; return false;
  }
  if(Step==5 || Step==6)
  {
   if(!IsStoredHistorySettledForTest(Widget)) return false;
   Test->TestEqual(TEXT("Each page adds100 owned records"),RetainedMessagesForTest(Widget),Step==5 ? 100 : 200);
   QueueStoredHistoryForTest(Widget,IndexedPage(Step==5 ? 100 : 0),true); ++Step; Changed=Now; return false;
  }
  if(Step==7)
  {
   if(!IsStoredHistorySettledForTest(Widget)) return false;
   Test->TestEqual(TEXT("Three pages trim to200 retained records"),RetainedMessagesForTest(Widget),200);
   Test->TestEqual(TEXT("Trim keeps the older window original start"),WindowStartForTest(Widget),0);
   Test->TestEqual(TEXT("Trim keeps the expected last original index"),LiveSnapshotTextForTest(Widget,IndexedId(199)),FString(TEXT("Saved window message 199.")));
   Test->TestTrue(TEXT("Trim drops newer payloads from the document"),LiveSnapshotTextForTest(Widget,IndexedId(200)).IsEmpty());
   Test->TestTrue(TEXT("Trim keeps newer-history navigation available"),HasNewerStoredHistoryForTest(Widget));
   // Switch in the same GT turn, before TickHistory can consume the future.
   // The worker retains its scope and returns a real successful owned old page.
   QueueStoredHistoryForTest(Widget,SavedPage(TEXT("Old-session result must be rejected.")));
   SwitchStoredHistoryForTest(Widget,TEXT("native-stored-selection-other-fixture"));
   ++Step; Changed=Now; return false;
  }
  if(Step==8)
  {
   if(!IsStoredHistorySettledForTest(Widget)) return false;
   Test->TestEqual(TEXT("Successful old owned page is consumed and rejected"),RejectedOwnedHistoryPagesForTest(Widget),1);
   Test->TestTrue(TEXT("Old page cannot populate the other session"),LiveSnapshotTextForTest(Widget,TailId).IsEmpty());
   Test->TestFalse(TEXT("Old page cannot set the other session failure"),HasStoredHistoryFailureForTest(Widget));
   QueueStoredHistoryForTest(Widget,SavedPage(TEXT("Other session reused GUID is current.")));
   ++Step; Changed=Now; return false;
  }
  if(!IsStoredHistorySettledForTest(Widget) || LiveSnapshotTextForTest(Widget,TailId)!=TEXT("Other session reused GUID is current.")) return false;
  Test->TestEqual(TEXT("Fresh owned result publishes despite reused message GUID"),RetainedMessagesForTest(Widget),2);
  Test->TestFalse(TEXT("Stored publication retains explicit reading mode"),IsFollowingLatestForTest(Widget));
  Test->TestEqual(TEXT("Draft survives reads, selection and generation change"),Composer->GetText().ToString(),FString(TEXT("Saved-history draft remains editable")));
  return Finish();
 }
private:
 bool Finish()
 {
  using namespace NeoStackNativeChat;
  Earlier.Reset(); Composer.Reset(); ShutdownForTest(Widget);
  Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); return true;
 }
 FAutomationTestBase* Test; TSharedRef<SWindow> Window; TSharedRef<SWidget> Widget;
 TSharedPtr<SMultiLineEditableText> Earlier,Composer;
 FVector2D Position; int32 Step=0; double Started=FPlatformTime::Seconds(),Changed=Started;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStoredSelectionRenderingTest,"NeoStack.NativeChat.StoredHistorySelectionRendering",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeStoredSelectionRenderingTest::RunTest(const FString&)
{
 using namespace StoredSelectionRenderingTestsPrivate;
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 if(!TestTrue(TEXT("Slate initialized for stored history rendering"),FSlateApplication::IsInitialized())) return false;
 auto Widget=NeoStackNativeChat::CreateStoredHistoryForTest(FixtureId);
 auto Window=SNew(SWindow).Title(FText::FromString(TEXT("Stored history selection test"))).ClientSize(FVector2D(920,780))[Widget];
 FSlateApplication::Get().AddWindow(Window);
 NeoStackNativeChat::QueueStoredHistoryForTest(Widget,SavedPage(TailText));
 ADD_LATENT_AUTOMATION_COMMAND(FStoredSelectionCheck(this,Window,Widget)); return true;
}
#endif

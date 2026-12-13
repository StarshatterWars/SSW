// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatPresentation.h"
#include "Chat/ChatStore.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace
{
TSharedPtr<SWidget> FindChildControl(const TSharedRef<SWidget>& Root, FName Tag)
{
 if (!Root->GetVisibility().IsVisible()) return {};
 if (Root->GetTag()==Tag) return Root;
 auto* Children=Root->GetChildren();
 for(int32 Index=0;Index<Children->Num();++Index) if(auto Found=FindChildControl(Children->GetChildAt(Index),Tag)) return Found;
 return {};
}
TSharedPtr<SMultiLineEditableText> FindPreservedText(const TSharedRef<SWidget>& Root)
{
 if(Root->GetTypeAsString()==TEXT("SNativeMessageText"))
 {
  const auto Text=StaticCastSharedRef<SMultiLineEditableText>(Root);
  if(Text->GetText().ToString().Contains(TEXT("Preserved transcript selection"))) return Text;
 }
 auto* Children=Root->GetChildren();
 for(int32 Index=0;Index<Children->Num();++Index) if(auto Found=FindPreservedText(Children->GetChildAt(Index))) return Found;
 return {};
}
bool ContainsChildText(const TSharedRef<SWidget>& Root,const FString& Text)
{
 if(!Root->GetVisibility().IsVisible()) return false;
 if(Root->GetTypeAsString()==TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(Root)->GetText().ToString().Contains(Text)) return true;
 if(Root->GetTypeAsString()==TEXT("SNativeToolDetailText") && StaticCastSharedRef<SMultiLineEditableText>(Root)->GetText().ToString().Equals(Text,ESearchCase::CaseSensitive)) return true;
 auto* Children=Root->GetChildren();
 for(int32 Index=0;Index<Children->Num();++Index) if(ContainsChildText(Children->GetChildAt(Index),Text)) return true;
 return false;
}
FACPChatMessage ChildMessage()
{
 FACPChatMessage Message; Message.MessageId=FGuid::NewGuid(); Message.Role=EACPMessageRole::Assistant;
 FACPContentBlock Text; Text.Text=TEXT("Preserved transcript selection."); Message.ContentBlocks.Add(Text);
 auto Add=[&](const FString& Id,const FString& Parent)
 {
  FACPContentBlock Call; Call.Type=EACPContentBlockType::ToolCall; Call.ToolCallId=Id; Call.ParentToolCallId=Parent;
  Call.ToolName=Id; Call.ToolCallKind=TEXT("task"); Call.ToolArguments=TEXT("{\"recorded\":true}"); Message.ContentBlocks.Add(Call);
  FACPContentBlock Result; Result.Type=EACPContentBlockType::ToolResult; Result.ToolCallId=Id;
  Result.ToolCallStatus=TEXT("completed"); Result.ToolResultContent=TEXT("Recorded result for ")+Id; Message.ContentBlocks.Add(Result);
 };
 Add(TEXT("parent-inspection"),{});
 for(int32 Index=0;Index<7;++Index) Add(FString::Printf(TEXT("child-%d"),Index),TEXT("parent-inspection"));
 Add(TEXT("grandchild"),TEXT("child-6")); return Message;
}
class FNativeChildToolsRendering final : public IAutomationLatentCommand
{
public:
 explicit FNativeChildToolsRendering(FAutomationTestBase* InTest):Test(InTest)
 {
  using namespace NeoStackNativeChat;
  PreviousFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();
  Page=CreateStoredHistoryForTest(TEXT("child-tool-fixture-")+FGuid::NewGuid().ToString(EGuidFormats::Digits));
  Host=SNew(SWindow).Title(FText::FromString(TEXT("Recorded child tools fixture"))).ClientSize(FVector2D(760,760))[Page.ToSharedRef()];
  FSlateApplication::Get().AddWindow(Host.ToSharedRef());
  FNeoStackStoredMessagePage Stored; auto& Entry=Stored.Messages.AddDefaulted_GetRef(); Entry.MessageIndex=15; Entry.Message=ChildMessage();
  Stored.NextBeforeIndex=Stored.NextAfterIndex=15; QueueStoredHistoryForTest(Page.ToSharedRef(),MoveTemp(Stored));
 }
 ~FNativeChildToolsRendering(){Cleanup();}
 bool Update() override
 {
  using namespace NeoStackNativeChat;
  if(FPlatformTime::Seconds()-Started>35) return Fail(FString::Printf(TEXT("Child tools fixture timed out at stage %d."),Stage));
  if(Stage==0)
  {
   if(!IsStoredHistorySettledForTest(Page.ToSharedRef())) return false;
   auto Activity=FindChildControl(Page.ToSharedRef(),TEXT("NativeChat.Activity")); if(!Activity || !Allocated(Activity)) return false;
   Press(Activity); Stage=1; return false;
  }
  if(Stage==1)
  {
   auto Details=FindChildControl(Page.ToSharedRef(),TEXT("NativeChat.ToolDetail"));
   Selection=FindPreservedText(Page.ToSharedRef()); if(!Details || !Selection || !Allocated(Details)) return false;
   Selection->SelectAllText(); if(!Test->TestTrue(TEXT("Actual transcript text starts selected"),Selection->AnyTextSelected())) return Finish();
   Before=PresentationStatsForTest(Page.ToSharedRef()); ScrollBefore=ScrollOffsetForTest(Page.ToSharedRef());
   DetailsOrigin=Details;
   Press(Details);
   const auto Windows=GetNativeToolDetailWindowsForTest();
   if(!Test->TestEqual(TEXT("Actual Preview details callback opens one owned window"),Windows.Num(),1)) return Finish();
   DetailWindow=Windows[0]; Panel=DetailWindow->GetContent();
   Scaler=SNew(SDPIScaler).DPIScale(1.f)[Panel.ToSharedRef()]; DetailWindow->SetContent(Scaler.ToSharedRef());
   Stage=2; return false;
  }
  if(Stage==2)
  {
   if(!Ready(TEXT("parent-inspection"))) return false;
   Test->TestTrue(TEXT("Opening details keeps the original selected text"),Selection && Selection->AnyTextSelected());
   Test->TestTrue(TEXT("Opening details preserves the source window and keyboard focus"),FSlateApplication::Get().GetActiveTopLevelWindow()==Host && FSlateApplication::Get().GetKeyboardFocusedWidget()==DetailsOrigin.Pin());
   Test->TestEqual(TEXT("Opening details does not rebuild the transcript"),PresentationStatsForTest(Page.ToSharedRef()).Rebuilds,Before.Rebuilds);
   Test->TestEqual(TEXT("Opening details does not navigate the stored page"),WindowStartForTest(Page.ToSharedRef()),15);
   Test->TestTrue(TEXT("Opening details preserves transcript scroll"),FMath::IsNearlyEqual(ScrollOffsetForTest(Page.ToSharedRef()),ScrollBefore,0.1));
   Press(FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolDetail.Children"))); Resize(); Stage=3; return false;
  }
  if(Stage==3)
  {
   const FVector2D Target(WidthCase==1 ? 640.f : 320.f,640.f);
   const auto Actual=Panel->GetCachedGeometry().GetLocalSize();
   if(!Actual.Equals(Target,2))
   {
    if(!Adjusted){DetailWindow->Resize(DetailWindow->GetSizeInScreen()+(Target-Actual)*Dpi()*DetailWindow->GetDPIScaleFactor()*FSlateApplication::Get().GetApplicationScale());Adjusted=true;}
    return false;
   }
   for(int32 Slot=0;Slot<6;++Slot)
   {
    const auto Control=FindChildControl(Panel.ToSharedRef(),FName(*FString::Printf(TEXT("NativeChat.ToolChildren.Child%d"),Slot)));
    if(!Control || !Allocated(Control)) return false;
    if(!CheckInside(Control)) return Fail(TEXT("A child action escaped the actual narrow/DPI viewport."));
   }
   if(!Test->TestTrue(TEXT("First page describes the actual seven direct children"),ContainsChildText(Panel.ToSharedRef(),TEXT("1–6 of 7")))) return Finish();
   Capture(WidthCase==0 ? TEXT("children-320.png") : WidthCase==1 ? TEXT("children-640.png") : TEXT("children-320-dpi125.png"));
   if(WidthCase<2){++WidthCase;Resize();return false;}
   Press(FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolChildren.Next"))); Stage=4;return false;
  }
  if(Stage==4)
  {
   if(!ContainsChildText(Panel.ToSharedRef(),TEXT("7–7 of 7"))) return false;
   const auto Last=FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolChildren.Child0"));if(!Last || !Allocated(Last))return false;
   Test->TestTrue(TEXT("Paging reaches the exact last child's label"),ContainsChildText(Last.ToSharedRef(),TEXT("child-6")));
   Press(Last); Stage=5;return false;
  }
  if(Stage==5)
  {
   if(!Ready(TEXT("child-6")))return false;
   if(!ContainsChildText(Panel.ToSharedRef(),TEXT("Recorded result for child-6")))return false;
   Test->TestTrue(TEXT("The selected child's exact canonical output is rendered"),ContainsChildText(Panel.ToSharedRef(),TEXT("Recorded result for child-6")));
   Test->TestEqual(TEXT("Child inspection reuses the existing details window"),GetNativeToolDetailWindowsForTest().Num(),1);
   Capture(TEXT("child-detail-320-dpi125.png"));
   Press(FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolDetail.Children")));Stage=6;return false;
  }
  if(Stage==6)
  {
   const auto Grandchild=FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolChildren.Child0"));
   if(!Grandchild || !Allocated(Grandchild) || !ContainsChildText(Grandchild.ToSharedRef(),TEXT("grandchild")))return false;
   Press(Grandchild);Stage=7;return false;
  }
  if(Stage==7){if(!Ready(TEXT("grandchild")) || !ContainsChildText(Panel.ToSharedRef(),TEXT("Recorded result for grandchild")))return false;Press(FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolChildren.Back")));Stage=8;return false;}
  if(Stage==8){if(!Ready(TEXT("child-6")))return false;Press(FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolChildren.Back")));Stage=9;return false;}
  if(Stage==9)
  {
   if(!Ready(TEXT("parent-inspection")))return false;
   Test->TestTrue(TEXT("Nested inspection and Back preserve transcript selection"),Selection && Selection->AnyTextSelected());
   Test->TestEqual(TEXT("Child navigation performs no transcript rebuild"),PresentationStatsForTest(Page.ToSharedRef()).Rebuilds,Before.Rebuilds);
   Press(FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolDetail.Children")));Stage=10;return false;
  }
  if(Stage==10)
  {
   Retained=FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolChildren.Child0"));if(!Retained || !Allocated(Retained))return false;
   SwitchStoredHistoryForTest(Page.ToSharedRef(),TEXT("another-child-tools-fixture"));
   Retained->Invalidate(EInvalidateWidgetReason::Layout); Retained->SlatePrepass();
   StaticCastSharedPtr<SButton>(Retained)->SimulateClick();
   Test->TestTrue(TEXT("A retained child action is disabled after exact source navigation"),!Retained->IsEnabled());
   Test->TestTrue(TEXT("Stale action preserves the old parent snapshot"),ContainsChildText(Panel.ToSharedRef(),TEXT("parent-inspection")));
   Test->TestTrue(TEXT("Stale navigation has explicit recovery guidance"),ContainsChildText(Panel.ToSharedRef(),TEXT("chat or message changed")));
   Capture(TEXT("children-stale-320-dpi125.png"));
   ShutdownForTest(Page.ToSharedRef()); StaticCastSharedPtr<SButton>(Retained)->SimulateClick();
   Test->TestEqual(TEXT("Destroyed owner cannot open another details window"),GetNativeToolDetailWindowsForTest().Num(),1);
   ShutdownNativeToolDetails(); Panel.Reset(); Scaler.Reset(); DetailWindow.Reset();
   Retained->SlatePrepass(); StaticCastSharedPtr<SButton>(Retained)->SimulateClick();
   Test->TestFalse(TEXT("Retained card remains disabled after its panel is destroyed"),Retained->IsEnabled());
   Test->TestTrue(TEXT("Retained card has no stale title or tooltip owner"),!ContainsChildText(Retained.ToSharedRef(),TEXT("child-0")));
   return Finish();
  }
  return false;
 }
private:
 bool Allocated(const TSharedPtr<SWidget>& Widget)const{return Widget && Widget->GetCachedGeometry().GetLocalSize().X>0 && Widget->GetCachedGeometry().GetLocalSize().Y>0;}
 bool CheckInside(const TSharedPtr<SWidget>& Widget)
 {
  const auto Scroll=FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolChildren.Scroll"));
  if(!Scroll || !Allocated(Scroll))return false;
  const auto Bounds=Scroll->GetCachedGeometry().GetLayoutBoundingRect();const auto Rect=Widget->GetCachedGeometry().GetLayoutBoundingRect();
  return Test->TestTrue(TEXT("Every child has positive size inside its actual panel"),Allocated(Widget) && Rect.Left>=Bounds.Left-1 && Rect.Right<=Bounds.Right+1 && Rect.Top>=Bounds.Top-1 && Rect.Bottom<=Bounds.Bottom+1);
 }
 bool Ready(const TCHAR* Id)
 {
  const auto Summary=FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolDetailSummary"));
  const auto Output=FindChildControl(Panel.ToSharedRef(),TEXT("NativeChat.ToolDetail.Output"));
  return Summary && ContainsChildText(Summary.ToSharedRef(),Id) && Output && Output->IsEnabled();
 }
 void Press(const TSharedPtr<SWidget>& Widget)
 {
  if(!Test->TestTrue(TEXT("Actual keyboard action is visible, allocated and enabled"),Widget && Widget->GetVisibility().IsVisible() && Allocated(Widget) && Widget->IsEnabled()))return;
  FSlateApplication::Get().SetKeyboardFocus(Widget);const FKeyEvent Event(EKeys::SpaceBar,FModifierKeysState(),0,false,0,0);
  Test->TestTrue(TEXT("Native action consumes Space"),FSlateApplication::Get().ProcessKeyDownEvent(Event));FSlateApplication::Get().ProcessKeyUpEvent(Event);
 }
 float Dpi()const{return WidthCase==2 ? 1.25f : 1.f;}
 void Resize(){Adjusted=false;Scaler->SetDPIScale(Dpi());DetailWindow->Resize(FVector2D(WidthCase==1 ? 640.f : 320.f,640.f)*Dpi()*DetailWindow->GetDPIScaleFactor()*FSlateApplication::Get().GetApplicationScale());}
 void Capture(const TCHAR* Name)
 {
  TArray<FColor> Pixels;FIntVector Size;
  if(!Test->TestTrue(TEXT("Actual child-details screenshot contains pixels"),FSlateApplication::Get().TakeScreenshot(Panel.ToSharedRef(),Pixels,Size) && !Pixels.IsEmpty() && Size.X>0 && Size.Y>0))return;
  const FString Path=FPaths::ProjectSavedDir()/TEXT("Automation/NativeToolChildren")/Name;IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
  Test->TestTrue(TEXT("Save actual child-details capture"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
 }
 bool Fail(const FString& Error){Test->AddError(Error);if(Panel)Capture(TEXT("children-failure.png"));return Finish();}
 bool Finish(){Cleanup();return true;}
 void Cleanup()
 {
  using namespace NeoStackNativeChat;
  if(Closed)return;Closed=true;ShutdownNativeToolDetails();if(Page)ShutdownForTest(Page.ToSharedRef());
  if(Host){Host->SetContent(SNullWidget::NullWidget);Host->RequestDestroyWindow();}
  if(auto Focus=PreviousFocus.Pin())if(FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef()))FSlateApplication::Get().SetKeyboardFocus(Focus);
 }
 FAutomationTestBase* Test;TSharedPtr<SWidget> Page,Panel,Retained;TSharedPtr<SWindow> Host,DetailWindow;TSharedPtr<SDPIScaler> Scaler;
 TSharedPtr<SMultiLineEditableText> Selection;TWeakPtr<SWidget> PreviousFocus,DetailsOrigin;NeoStackNativeChat::FTranscriptPresentationStats Before;
 double Started=FPlatformTime::Seconds(),ScrollBefore=0;int32 Stage=0,WidthCase=0;bool Closed=false,Adjusted=false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolNavigationRenderingTest,"NeoStack.NativeChat.ToolDetails.ChildNavigationRendering",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeToolNavigationRenderingTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 if(!RequireNativeChatRendering(*this))return false;
 if(!TestTrue(TEXT("The fixture owns no unrelated details windows"),GetNativeToolDetailWindowsForTest().IsEmpty()))return false;
 ADD_LATENT_AUTOMATION_COMMAND(FNativeChildToolsRendering(this));return true;
}
#endif

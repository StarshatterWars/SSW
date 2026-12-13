// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAgentChoice.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatSetupIntent.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Brushes/SlateImageBrush.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatAgentChoice"

namespace NeoStackNativeChat
{
TArray<FNativeAgentChoice> NativeAgentChoices(const TArray<FACPAgentConfig>& Configs,
 const TArray<FACPRegistryAgent>& Catalog, const FString& Platform)
{
 TArray<FNativeAgentChoice> Result; TSet<FString> RegistryIds, Names;
 for (const auto& Row : Catalog)
 {
  if (Row.Id.IsEmpty() || Row.Name.IsEmpty() || RegistryIds.Contains(Row.Id)
   || !NeoStackAgentSetup::IsRegistryAgentLaunchable(Row.Id, &Row, Platform)) continue;
  RegistryIds.Add(Row.Id);
  Result.Add({Row.Name, Row.Id, FText::FromString(Row.Description.Left(512)), true});
 }
 // These exact managed identities have built-in runtime launch specifications;
 // an offline catalog must not hide them from a fresh user's chooser.
 for (const auto& Id : {FString(TEXT("claude-acp")), FString(TEXT("codex-acp"))})
  if (!RegistryIds.Contains(Id))
  {
   RegistryIds.Add(Id);
   Result.Add({Id == TEXT("codex-acp") ? TEXT("Codex") : TEXT("Claude Code"), Id,
    LOCTEXT("ManagedSetupDetails", "Managed setup in Unreal. Your provider guides account sign-in."), true});
  }
 for (const auto& Config : Configs)
 {
  if (!Config.RegistryId.IsEmpty() && !Config.bIsBuiltIn) continue; // Catalog identity owns registry choices.
  if (Config.AgentName.IsEmpty() || Names.Contains(Config.AgentName)
   || (Config.Status != EACPAgentStatus::Available && FNativeChatSetupIntent::SetupSection(Config).IsNone())) continue;
  Names.Add(Config.AgentName);
  Result.Add({Config.AgentName, Config.RegistryId, Config.Status == EACPAgentStatus::Available
   ? LOCTEXT("ConfiguredAgentDetails", "Start a conversation with your configured agent.") : LOCTEXT("ContinueSetupDetails", "Continue this agent's account or provider setup."), false});
 }
 Result.Sort([](const auto& A, const auto& B) { return A.AgentName < B.AgentName; });
 return Result;
}
namespace
{
FText ChoiceSummary(const FNativeAgentChoice* Choice)
{
 if (!Choice) return LOCTEXT("SelectAnAgentToContinue683973", "Select an agent to continue");
 if (Choice->bRegistry && Choice->RegistryId == TEXT("codex-acp")) return LOCTEXT("ChatgptOrAnApiKey75c405", "ChatGPT or an API key");
 if (Choice->bRegistry && Choice->RegistryId == TEXT("claude-acp")) return LOCTEXT("YourClaudeAccount200131", "Your Claude account");
 return (Choice->bRegistry ? LOCTEXT("AutomaticSetupInUnreal83415a", "Automatic setup in Unreal") : LOCTEXT("UsesYourAgentSettings8af830", "Uses your agent settings"));
}
const FSlateBrush* ChoiceIcon(const FNativeAgentChoice* Choice)
{
 // Only exact built-in adapter identities carry known brands. Other registry
 // entries use a neutral integration icon rather than guessing from a label.
 const int32 Index=Choice && Choice->bRegistry ? Choice->RegistryId==TEXT("claude-acp") ? 0 : Choice->RegistryId==TEXT("codex-acp") ? 1 : INDEX_NONE : INDEX_NONE;
 return Index!=INDEX_NONE ? NativeDesignBrandBrush(static_cast<ENativeDesignBrand>(Index)) : NativeDesignIconBrush(ENativeDesignIcon::Puzzle);
}
}
class SNativeAgentChoice : public SCompoundWidget
{
public:
 SLATE_BEGIN_ARGS(SNativeAgentChoice) {} SLATE_END_ARGS()
 void Construct(const FArguments&, TArray<FNativeAgentChoice> Choices, FNativeAgentChoiceAction InAction,
  TAttribute<bool> InCurrent, TAttribute<float> Width)
 {
  Action=MoveTemp(InAction); Current=MoveTemp(InCurrent);
  Options=MakeShared<TArray<TSharedPtr<FNativeAgentChoice>>>();
  for (auto& Choice : Choices) Options->Add(MakeShared<FNativeAgentChoice>(MoveTemp(Choice)));
  const auto& D=FNativeChatDesign::Get(); const auto Weak=TWeakPtr<SNativeAgentChoice>(SharedThis(this));
  FNativeDesignAction Start; Start.Label=LOCTEXT("PrepareAndStart39385f", "Prepare and start"); Start.Tag="NativeChat.AgentChoice.Start";
  Start.Emphasis=ENativeDesignEmphasis::Primary; Start.Icon=ENativeDesignIcon::ArrowRight;
  Start.IsEnabled=TAttribute<bool>::CreateSP(this,&SNativeAgentChoice::CanStart);
  Start.OnClicked=FOnClicked::CreateSP(this,&SNativeAgentChoice::Start);
  ChildSlot[SNew(SVerticalBox)
   + SVerticalBox::Slot().AutoHeight()[SAssignNew(Picker,SComboBox<TSharedPtr<FNativeAgentChoice>>).Tag("NativeChat.AgentChoice.Picker")
    .OptionsSource(Options.Get()).ButtonStyle(&D.SecondaryButton).ContentPadding(FMargin(12,8)).MaxListHeight(260)
    .IsEnabled_Lambda([Weak] { const auto Self=Weak.Pin(); return Self && Self->Current.Get(false) && !Self->Options->IsEmpty() && !Self->Accepted && !Self->Starting; })
    .OnGenerateWidget_Lambda([Options=Options,Width](TSharedPtr<FNativeAgentChoice> Row) -> TSharedRef<SWidget>
    { return SNew(SBox).ToolTipText(Row->Description).WidthOverride_Lambda([Width] { return FOptionalSize(FMath::Max(120.f,Width.Get(280.f)-40.f)); }).Padding(8,6)[MakeNativeDesignOptionCopy(FText::FromString(Row->AgentName),ChoiceSummary(Row.Get()),ChoiceIcon(Row.Get()))]; })
    .OnSelectionChanged_Lambda([Weak](TSharedPtr<FNativeAgentChoice> Row,ESelectInfo::Type)
    { const auto Self=Weak.Pin(); if (Self && Self->Current.Get(false) && !Self->Accepted && !Self->Starting) { Self->Selected=Row; Self->Error = FText(); ++Self->Generation; } })
    [SNew(SHorizontalBox)
     + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,8,0)[SNew(SImage).Tag("NativeChat.AgentChoice.SelectedIcon").DesiredSizeOverride(FVector2D(16))
      .Image_Lambda([Weak] { const auto Self=Weak.Pin(); return ChoiceIcon(Self ? Self->Selected.Get() : nullptr); })]
     + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(D.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
      .Text_Lambda([Weak] { const auto Self=Weak.Pin(); return (Self && Self->Selected ? FText::FromString(Self->Selected->AgentName) : LOCTEXT("ChooseAnAgentfaaaf2", "Choose an agent")); })]]]
   + SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap)[SNew(SBox).Tag("NativeChat.AgentChoice.Empty")
    .Visibility_Lambda([Weak] { const auto Self=Weak.Pin(); return Self && Self->Options->IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
    [MakeNativeDesignStatusChip(SNew(STextBlock).Font(D.HelperFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
      .Text(LOCTEXT("NoAgentsAvailable5bd351", "No agents available")).ToolTipText(LOCTEXT("GoBackToChooseAnotherSetup797f95", "Go back to choose another setup.")),ENativeDesignIcon::Info)]]
   + SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap)[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText)
    .Visibility_Lambda([Weak] { const auto Self=Weak.Pin(); return Self && !Self->Options->IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
    .OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText_Lambda([Weak] { const auto Self=Weak.Pin(); return Self && Self->Selected ? Self->Selected->Description : FText(); }).Text_Lambda([Weak] { const auto Self=Weak.Pin(); return ChoiceSummary(Self ? Self->Selected.Get() : nullptr); })]
   + SVerticalBox::Slot().AutoHeight()[MakeNativeDesignAction(MoveTemp(Start))]
   + SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap)[SNew(SBox).Tag("NativeChat.AgentChoice.Error")
    .Visibility_Lambda([Weak] { const auto Self=Weak.Pin(); return !Self || Self->Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
    [MakeNativeDesignStatusChip(SNew(STextBlock).Font(D.HelperFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
     .Text(LOCTEXT("SetupFailedTryAgainaf609d", "Setup failed. Try again.")).ToolTipText_Lambda([Weak] { const auto Self=Weak.Pin(); return Self ? Self->Error : FText(); }),ENativeDesignIcon::Warning)]]
   + SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap)[SNew(SBox)
    .Visibility_Lambda([Weak] { const auto Self=Weak.Pin(); return Self && !Self->Error.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
    [MakeNativeDesignDetails(SNew(STextBlock).Tag("NativeChat.AgentChoice.FailureDetail").Font(D.HelperFont).AutoWrapText(true).WrapTextAt(Width)
      .Text_Lambda([Weak] { const auto Self=Weak.Pin(); return Self ? Self->Error : FText(); }),"NativeChat.AgentChoice.Details")]]];
 }
#if WITH_DEV_AUTOMATION_TESTS
 bool SelectForTest(const FString& Id)
 { for (const auto& Row:*Options) if (Row->RegistryId==Id) { Picker->SetSelectedItem(Row); return true; } return false; }
#endif
private:
 bool CanStart() const { return Current.Get(false) && Selected && !Starting && !Accepted; }
 FReply Start()
 {
  if (!CanStart()) return FReply::Handled();
  const auto KeepAlive=SharedThis(this); const auto Choice=*Selected; const uint64 Visit=Generation;
  Starting=true; Error = FText(); FString Failure;
  const bool Ok=Action && Action(Choice,Failure);
  if (Current.Get(false) && Generation==Visit)
  { Starting=false; Accepted=Ok; if (!Ok) Error=Failure.IsEmpty() ? LOCTEXT("SetupDidNotStart", "Agent setup did not start.") : FText::FromString(Failure.Left(512)); }
  return FReply::Handled();
 }
 TSharedPtr<SComboBox<TSharedPtr<FNativeAgentChoice>>> Picker;
 TSharedPtr<TArray<TSharedPtr<FNativeAgentChoice>>> Options; TSharedPtr<FNativeAgentChoice> Selected;
 FNativeAgentChoiceAction Action; TAttribute<bool> Current; FText Error;
 uint64 Generation=0; bool Starting=false, Accepted=false;
};
TSharedRef<SWidget> BuildNativeAgentChoice(TArray<FNativeAgentChoice> Choices,FNativeAgentChoiceAction Action,TAttribute<bool> IsCurrent,TAttribute<float> ContentWidth)
{ return SNew(SNativeAgentChoice,MoveTemp(Choices),MoveTemp(Action),MoveTemp(IsCurrent),MoveTemp(ContentWidth)); }
#if WITH_DEV_AUTOMATION_TESTS
bool SelectNativeAgentChoiceForTest(const TSharedRef<SWidget>& Widget,const FString& RegistryId)
{ return StaticCastSharedRef<SNativeAgentChoice>(Widget)->SelectForTest(RegistryId); }
#endif

}

#undef LOCTEXT_NAMESPACE

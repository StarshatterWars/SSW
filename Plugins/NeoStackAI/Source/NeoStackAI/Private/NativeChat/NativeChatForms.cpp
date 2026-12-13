// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatForms.h"
#include "NativeChat/NativeChatStyle.h"
#include "Misc/DefaultValueHelper.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatForms"

namespace NeoStackNativeChat
{
static void ReadChoices(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, bool bTitled, TArray<FFormChoice>& Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object || !Object->TryGetArrayField(Key, Values)) return;
	for (const auto& Value : *Values)
	{
		FFormChoice Choice;
		if (bTitled && Value && Value->Type == EJson::Object)
		{
			if (!Value->AsObject()->TryGetStringField(TEXT("const"), Choice.Value)) continue;
			Value->AsObject()->TryGetStringField(TEXT("title"), Choice.Label);
			Value->AsObject()->TryGetStringField(TEXT("description"), Choice.Description);
		}
		else if (!Value || !Value->TryGetString(Choice.Value)) continue;
		if (Choice.Label.IsEmpty()) Choice.Label = Choice.Value;
		Out.Add(MoveTemp(Choice));
	}
}

FFormModel ParseElicitationForm(const TSharedRef<FJsonObject>& Request)
{
	FFormModel Model;
	Model.SchemaError=LOCTEXT("UnsupportedFormRequest", "This request does not contain a supported form schema. You can skip the request.");
	Request->TryGetStringField(TEXT("message"), Model.Description);
	const TSharedPtr<FJsonObject>* Schema = nullptr;
	if (!Request->TryGetObjectField(TEXT("requestedSchema"), Schema))
	{
		const TSharedPtr<FJsonObject>* Mode = nullptr;
		if (Request->TryGetObjectField(TEXT("mode"), Mode)) (*Mode)->TryGetObjectField(TEXT("requestedSchema"), Schema);
	}
	if (!Schema || !Schema->IsValid()) return Model;
	(*Schema)->TryGetStringField(TEXT("title"), Model.Title);
	TArray<FString> Required;
	if ((*Schema)->HasField(TEXT("required")) && !(*Schema)->TryGetStringArrayField(TEXT("required"), Required)) return Model;
	FString SchemaType;
	if ((*Schema)->HasField(TEXT("type")) && (!(*Schema)->TryGetStringField(TEXT("type"),SchemaType) || SchemaType!=TEXT("object"))) return Model;
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!(*Schema)->TryGetObjectField(TEXT("properties"), Properties))
	{
		if (!(*Schema)->HasField(TEXT("properties")) && (*Schema)->TryGetStringField(TEXT("type"),SchemaType) && SchemaType==TEXT("object") && Required.IsEmpty())
		{ Model.bSchemaValid=true; Model.SchemaError = FText(); }
		return Model;
	}
	for (const FString& RequiredId : Required) if (!(*Properties)->HasField(RequiredId)) return Model;
	Model.bSchemaValid=true; Model.SchemaError = FText();
	for (const auto& Pair : (*Properties)->Values)
	{
		FFormField Field; Field.Id = Pair.Key; Field.Label = Pair.Key; Field.bRequired = Required.Contains(Field.Id);
		if (!Pair.Value || Pair.Value->Type != EJson::Object) { Model.Fields.Add(MoveTemp(Field)); continue; }
		const auto Property = Pair.Value->AsObject(); FString Type;
		Property->TryGetStringField(TEXT("type"), Type);
		Property->TryGetStringField(TEXT("title"), Field.Label);
		Property->TryGetStringField(TEXT("description"), Field.Description);
		if (Type == TEXT("string"))
		{
			ReadChoices(Property, TEXT("oneOf"), true, Field.Choices);
			if (Field.Choices.IsEmpty()) ReadChoices(Property, TEXT("enum"), false, Field.Choices);
			Field.Control = Field.Choices.IsEmpty() ? EFormControl::Text : EFormControl::Select;
			Property->TryGetStringField(TEXT("default"), Field.Value);
		}
		else if (Type == TEXT("array"))
		{
			const TSharedPtr<FJsonObject>* Items = nullptr;
			if (Property->TryGetObjectField(TEXT("items"), Items))
			{
				ReadChoices(*Items, TEXT("anyOf"), true, Field.Choices);
				if (Field.Choices.IsEmpty()) ReadChoices(*Items, TEXT("enum"), false, Field.Choices);
			}
			if (!Field.Choices.IsEmpty()) { Field.Control = EFormControl::Select; Field.bMultiple = true; }
		}
		else if (Type == TEXT("boolean"))
		{
			Field.Control = EFormControl::Toggle; bool Default = false;
			Property->TryGetBoolField(TEXT("default"), Default); Field.Value = Default ? TEXT("true") : TEXT("false");
		}
		else if (Type == TEXT("number") || Type == TEXT("integer"))
		{
			Field.Control = EFormControl::Number; Field.bInteger = Type == TEXT("integer"); double Number;
			if (Property->TryGetNumberField(TEXT("default"), Number)) Field.Value = FString::SanitizeFloat(Number);
			if (Property->TryGetNumberField(TEXT("minimum"), Number)) Field.Minimum = Number;
			if (Property->TryGetNumberField(TEXT("maximum"), Number)) Field.Maximum = Number;
		}
		Model.Fields.Add(MoveTemp(Field));
	}
	return Model;
}

FFormModel MakeQuestionForm(const FACPPermissionRequest& Request)
{
	FFormModel Model; Model.bQuestions = true;
	Model.bSchemaValid=!Request.Questions.IsEmpty();
	if (!Model.bSchemaValid) Model.SchemaError=LOCTEXT("EmptyQuestionRequest", "This question request contains no questions. You can skip it.");
	for (int32 Index = 0; Index < Request.Questions.Num(); ++Index)
	{
		const auto& Question = Request.Questions[Index]; FFormField Field;
		Field.Id = FString::FromInt(Index); Field.Label = Question.Question; Field.Description = Question.Header;
		Field.Control = EFormControl::Select; Field.bRequired = true; Field.bMultiple = Question.bMultiSelect; Field.bAllowOther = true;
		for (const auto& Option : Question.Options) Field.Choices.Add({Option.Label, Option.Label, Option.Description});
		Model.Fields.Add(MoveTemp(Field));
	}
	return Model;
}

bool BuildFormContent(const FFormModel& Model, TSharedRef<FJsonObject> OutContent, FText& Error)
{
	OutContent->Values.Reset(); Error = FText();
	if (!Model.bSchemaValid) { Error=Model.SchemaError.IsEmpty() ? LOCTEXT("UnsupportedFormSchema", "This form schema is not supported.") : Model.SchemaError; return false; }
	for (const FFormField& Field : Model.Fields)
	{
		const FString Key = Model.bQuestions ? Field.Label : Field.Id;
		if (Field.Control == EFormControl::Unsupported)
		{
			if (Field.bRequired) { Error = FText::Format(LOCTEXT("UnsupportedRequiredField", "This form contains an unsupported required field: {Field}"), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Label)}}); return false; }
			continue;
		}
		if (Field.bAllowOther && !Field.Other.TrimStartAndEnd().IsEmpty()) { OutContent->SetStringField(Key, Field.Other); continue; }
		if (Field.Control == EFormControl::Toggle) { OutContent->SetBoolField(Key, Field.Value == TEXT("true")); continue; }
		if (Field.Control == EFormControl::Select && Field.bMultiple)
		{
			TArray<TSharedPtr<FJsonValue>> Values; TArray<FString> Labels;
			for (const auto& Choice : Field.Choices) if (Field.Selected.Contains(Choice.Value)) { Values.Add(MakeShared<FJsonValueString>(Choice.Value)); Labels.Add(Choice.Value); }
			if (Field.bRequired && Values.IsEmpty()) { Error = FText::Format(LOCTEXT("ChooseAnswerFor", "Choose an answer for {Field}"), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Label)}}); return false; }
			if (Model.bQuestions) OutContent->SetStringField(Key, FString::Join(Labels, TEXT(", ")));
			else if (!Values.IsEmpty()) OutContent->SetArrayField(Key, Values);
			continue;
		}
		if (Field.Value.TrimStartAndEnd().IsEmpty())
		{
			if (Field.bRequired) { Error = FText::Format(LOCTEXT("EnterAnswerFor", "Enter an answer for {Field}"), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Label)}}); return false; }
			continue;
		}
		if (Field.Control == EFormControl::Number)
		{
			double Number;
			if (!FDefaultValueHelper::ParseDouble(Field.Value,Number) || !FMath::IsFinite(Number) || (Field.bInteger && Number != FMath::FloorToDouble(Number))
				|| (Field.Minimum && Number < *Field.Minimum) || (Field.Maximum && Number > *Field.Maximum))
			{ Error = FText::Format(Field.bInteger ? LOCTEXT("ValidWholeNumber", "Enter a valid whole number for {Field}") : LOCTEXT("ValidNumber", "Enter a valid number for {Field}"), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Label)}}); return false; }
			OutContent->SetNumberField(Key, Number);
		}
		else
		{
			if (Field.Control == EFormControl::Select && !Field.Choices.ContainsByPredicate([&](const FFormChoice& C) { return C.Value == Field.Value; }))
			{ Error = FText::Format(LOCTEXT("ChooseAvailableAnswerFor", "Choose an available answer for {Field}"), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Label)}}); return false; }
			OutContent->SetStringField(Key, Field.Value);
		}
	}
	return true;
}

bool BuildFormContent(const FFormModel& Model, TSharedRef<FJsonObject> OutContent, FString& Error)
{
 FText Message;
 const bool Success = BuildFormContent(Model, OutContent, Message);
 Error = Message.ToString(); return Success;
}

void SNativeChatForm::Construct(const FArguments& Args)
{
	Model = Args._Model;
	OnSubmit = Args._OnSubmit;
	if (!Model.bSchemaValid) Error = Model.SchemaError;
	const FNativeChatStyle& Style = FNativeChatStyle::Get();
	TSharedRef<SVerticalBox> Fields = SNew(SVerticalBox).IsEnabled_Lambda([this] { return !IsLocked(); });
	Fields->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
	[
		SNew(STextBlock)
		.Text((Model.bQuestions || Model.Title.IsEmpty() ? LOCTEXT("InputNeeded0ec053", "Input needed") : FText::FromString(Model.Title)))
		.Font(Style.StrongFont).AutoWrapText(true)
	];
	if (!Model.Description.IsEmpty())
	{
		Fields->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(STextBlock).Text(FText::FromString(Model.Description)).Font(Style.LabelFont)
			.AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	}
	for (int32 Index = 0; Index < Model.Fields.Num(); ++Index)
	{
		Fields->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[MakeField(Index)];
	}
	ChildSlot
	[
		SNew(SVerticalBox)
		// The enclosing permission panel owns the scroll viewport and its dock-height cap.
		+ SVerticalBox::Slot().AutoHeight()[Fields]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock).Text_Lambda([this] { return bSubmitted && !IsLocked() ? LOCTEXT("ResponseUnconfirmed", "The agent has not confirmed this response. You can send it again.") : Error; })
			.Font(Style.LabelFont).AutoWrapText(true)
			.Visibility_Lambda([this] { return Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.ColorAndOpacity_Lambda([this] { return IsLocked() ? FStyleColors::Success : FStyleColors::Error; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				SNew(SBox).MinDesiredHeight(FNativeChatStyle::ControlHeight)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").ContentPadding(FMargin(10, 2))
					.IsEnabled_Lambda([this] { return !IsLocked() && Model.bSchemaValid; })
					.OnClicked_Lambda([this] { return Submit(false); })
					[SNew(STextBlock).Text(LOCTEXT("Submit2dacf6", "Submit")).Font(Style.BodyFont)]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).MinDesiredHeight(FNativeChatStyle::ControlHeight)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").ContentPadding(FMargin(10, 2))
					.IsEnabled_Lambda([this] { return !IsLocked(); })
					.OnClicked_Lambda([this] { return Submit(true); })
					[SNew(STextBlock).Text(LOCTEXT("Skip3da474", "Skip")).Font(Style.BodyFont)]
				]
			]
		]
	];
}

TSharedRef<SWidget> SNativeChatForm::MakeField(int32 Index)
{
	const FFormField& Field = Model.Fields[Index];
	const FNativeChatStyle& Style = FNativeChatStyle::Get();
	const FText Label = FText::FromString(Field.Label + (Field.bRequired ? TEXT(" *") : TEXT("")));
	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
	// Boolean controls carry their label once, inside the clickable checkbox area.
	if (Field.Control != EFormControl::Toggle)
	{
		Content->AddSlot().AutoHeight().Padding(0, 0, 0, 3)
		[SNew(STextBlock).Text(Label).Font(Style.BodyFont).AutoWrapText(true)];
	}
	if (!Field.Description.IsEmpty())
	{
		Content->AddSlot().AutoHeight().Padding(0, 0, 0, 3)
		[
			SNew(STextBlock).Text(FText::FromString(Field.Description)).Font(Style.LabelFont)
			.AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	}
	if (Field.Control == EFormControl::Select)
	{
		for (const FFormChoice& Choice : Field.Choices)
		{
			TSharedRef<SVerticalBox> ChoiceText = SNew(SVerticalBox);
			ChoiceText->AddSlot().AutoHeight()
			[SNew(STextBlock).Text(FText::FromString(Choice.Label)).Font(Style.BodyFont).AutoWrapText(true)];
			if (!Choice.Description.IsEmpty())
			{
				ChoiceText->AddSlot().AutoHeight().Padding(0, 2, 0, 0)
				[
					SNew(STextBlock).Text(FText::FromString(Choice.Description)).Font(Style.LabelFont)
					.AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				];
			}
			Content->AddSlot().AutoHeight()
			[
				SNew(SBox).MinDesiredHeight(FNativeChatStyle::ControlHeight).VAlign(VAlign_Center)
				[
					SNew(SCheckBox).Style(FAppStyle::Get(), Field.bMultiple ? "Checkbox" : "RadioButton")
					.ForegroundColor(FStyleColors::Foreground)
					.CheckBoxImageVAlign(VAlign_Top)
					.IsChecked_Lambda([this, Index, Value = Choice.Value]
					{
						const FFormField& Current = Model.Fields[Index];
						return (Current.bMultiple ? Current.Selected.Contains(Value) : Current.Value == Value)
							? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this, Index, Value = Choice.Value](ECheckBoxState State)
					{
						FFormField& Current = Model.Fields[Index];
						if (Current.bMultiple)
						{
							if (State == ECheckBoxState::Checked) Current.Selected.Add(Value);
							else Current.Selected.Remove(Value);
						}
						else Current.Value = State == ECheckBoxState::Checked ? Value : FString();
					})
					[ChoiceText]
				]
			];
		}
	}
	else if (Field.Control == EFormControl::Toggle)
	{
		Content->AddSlot().AutoHeight()
		[
			SNew(SBox).MinDesiredHeight(FNativeChatStyle::ControlHeight).VAlign(VAlign_Center)
			[
				SNew(SCheckBox).ForegroundColor(FStyleColors::Foreground)
				.IsChecked(Field.Value == TEXT("true") ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
				.OnCheckStateChanged_Lambda([this, Index](ECheckBoxState State)
				{
					Model.Fields[Index].Value = State == ECheckBoxState::Checked ? TEXT("true") : TEXT("false");
				})
				[SNew(STextBlock).Text(Label).Font(Style.BodyFont).AutoWrapText(true)]
			]
		];
	}
	else if (Field.Control == EFormControl::Text || Field.Control == EFormControl::Number)
	{
		Content->AddSlot().AutoHeight()
		[
			SNew(SBox).MinDesiredHeight(FNativeChatStyle::ControlHeight)
			[
				SNew(SEditableTextBox).Text(FText::FromString(Field.Value)).Font(Style.BodyFont).Padding(FMargin(6, 3))
				.OnTextChanged_Lambda([this, Index](const FText& Text) { Model.Fields[Index].Value = Text.ToString(); })
			]
		];
	}
	else
	{
		Content->AddSlot().AutoHeight()
		[
			SNew(STextBlock).Text(LOCTEXT("ThisFieldTypeIsNotSupported1af927", "This field type is not supported.")).Font(Style.LabelFont)
			.AutoWrapText(true).ColorAndOpacity(FStyleColors::Warning)
		];
	}
	if (Field.bAllowOther)
	{
		Content->AddSlot().AutoHeight().Padding(0, 3, 0, 0)
		[
			SNew(SBox).MinDesiredHeight(FNativeChatStyle::ControlHeight)
			[
				SNew(SEditableTextBox).HintText(LOCTEXT("OrEnterYourOwnAnswer01f794", "Or enter your own answer"))
				.Font(Style.BodyFont).Padding(FMargin(6, 3))
				.OnTextChanged_Lambda([this, Index](const FText& Text) { Model.Fields[Index].Other = Text.ToString(); })
			]
		];
	}
	return Content;
}

bool SNativeChatForm::IsLocked() const
{
	return bSubmitted && FPlatformTime::Seconds() - SentAt < UnconfirmedSeconds;
}

void SNativeChatForm::ReopenForRetry(const FText& Reason)
{
	bSubmitted = false;
	Error = Reason;
	Invalidate(EInvalidateWidgetReason::Layout);
}

FReply SNativeChatForm::Submit(bool bDecline)
{
	if (IsLocked()) return FReply::Handled();
	TSharedRef<FJsonObject> Content = MakeShared<FJsonObject>(); FString Message;
	if (!bDecline && !BuildFormContent(Model, Content, Error)) return FReply::Handled();
	if (OnSubmit && OnSubmit(Content, bDecline, Message)) { bSubmitted = true; SentAt = FPlatformTime::Seconds(); Error = LOCTEXT("ResponseSentc89f6a", "Response sent."); }
	else Error = (Message.IsEmpty() ? LOCTEXT("TheResponseCouldNotBeSentTryAgainf67b06", "The response could not be sent. Try again.") : FText::FromString(Message));
	return FReply::Handled();
}
}

#undef LOCTEXT_NAMESPACE

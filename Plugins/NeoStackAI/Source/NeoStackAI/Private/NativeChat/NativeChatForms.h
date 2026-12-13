// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "Dom/JsonObject.h"
#include "Widgets/SCompoundWidget.h"

namespace NeoStackNativeChat
{
enum class EFormControl : uint8 { Text, Number, Toggle, Select, Unsupported };
struct FFormChoice { FString Value, Label, Description; };
struct FFormField
{
	FString Id, Label, Description, Value;
	EFormControl Control = EFormControl::Unsupported;
	bool bRequired = false, bMultiple = false, bInteger = false, bAllowOther = false;
	TArray<FFormChoice> Choices;
	TSet<FString> Selected;
	FString Other;
	TOptional<double> Minimum, Maximum;
};
struct FFormModel
{
	FString Title, Description;
	TArray<FFormField> Fields;
	bool bQuestions = false;
	bool bSchemaValid = false;
	FText SchemaError;
};
FFormModel ParseElicitationForm(const TSharedRef<FJsonObject>& Request);
FFormModel MakeQuestionForm(const FACPPermissionRequest& Request);
bool BuildFormContent(const FFormModel& Model, TSharedRef<FJsonObject> OutContent, FString& Error);
bool BuildFormContent(const FFormModel& Model, TSharedRef<FJsonObject> OutContent, FText& Error);

class SNativeChatForm : public SCompoundWidget
{
public:
	using FSubmit = TFunction<bool(const TSharedRef<FJsonObject>&, bool, FString&)>;
	SLATE_BEGIN_ARGS(SNativeChatForm) {}
		SLATE_ARGUMENT(FFormModel, Model)
		SLATE_ARGUMENT(FSubmit, OnSubmit)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	// The runtime refused the answer; the question is still open.
	void ReopenForRetry(const FText& Reason);
	// Last resort only: refusals, stale answers and request timeouts (30 s) all
	// report explicitly. Past them, a sent answer nobody confirmed stops locking
	// the form. Answering twice is safe: the runtime takes the first answer and
	// reports the second as stale.
	static constexpr double UnconfirmedSeconds = 45.0;
private:
	FFormModel Model;
	FSubmit OnSubmit;
	FText Error;
	bool bSubmitted = false;
	double SentAt = 0;
	// Sent and still inside the confirmation window: the only state that locks the form.
	bool IsLocked() const;
	TSharedRef<SWidget> MakeField(int32 Index);
	FReply Submit(bool bDecline);
};
}

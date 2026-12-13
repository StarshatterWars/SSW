// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#include "EpicMCPConsumer.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "EpicMCPCommon.h"
#include "EpicMCPPublisher.h"
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolResourceProvider.h"
#include "IModelContextProtocolTool.h"
#include "ModelContextProtocolResources.h"
#include "ModelContextProtocolSession.h"
#include "ModelContextProtocolToolLibrary.h"
#include "NSAIEpicMCPSettings.h"
#include "Tools/UEToolsetsBridgePolicy.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

namespace NSAIEpicMCPConsumer
{
	namespace
	{
		constexpr int32 DefaultReadMaxBytes = 256 * 1024;
		constexpr int32 HardReadMaxBytes = 4 * 1024 * 1024;

		struct FCallState
		{
			FString ToolName;
			FCallComplete OnComplete;
			TSharedPtr<IModelContextProtocolTool> Tool;
			FModelContextProtocolToolRequestId RequestId;
			FTSTicker::FDelegateHandle Ticker;
			double StartSeconds = 0.0;
			double DeadlineSeconds = 0.0;
			bool bCompleted = false;
			bool bOwnsGuard = false;
		};

		TArray<TSharedPtr<FCallState>> GActiveCalls;

		void Complete(const TSharedPtr<FCallState>& State, const TSharedRef<FJsonObject>& Result)
		{
			check(IsInGameThread());
			if (!State.IsValid() || State->bCompleted)
			{
				return;
			}
			State->bCompleted = true;
			if (State->Ticker.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(State->Ticker);
				State->Ticker.Reset();
			}
			GActiveCalls.Remove(State);
			State->Tool.Reset();
			if (State->bOwnsGuard)
			{
				State->bOwnsGuard = false;
				UE::NeoStack::ToolsetsBridge::ReleaseExecutionGuard();
			}
			Result->SetStringField(TEXT("tool_name"), State->ToolName);
			Result->SetNumberField(TEXT("elapsed_seconds"), FPlatformTime::Seconds() - State->StartSeconds);
			State->OnComplete(Result);
		}

		TSharedRef<FJsonObject> Unavailable()
		{
			TSharedRef<FJsonObject> Result = NSAIEpicMCP::MakeErrorObject(
				TEXT("Epic MCP is unavailable: enable the experimental ModelContextProtocol plugin (UE 5.8+) and restart the editor."));
			Result->SetBoolField(TEXT("available"), false);
			return Result;
		}

		/**
		 * Public UFUNCTION names of every concrete UModelContextProtocolToolLibrary subclass, collected
		 * in one UClass walk. Tool name == UFunction name
		 * (ModelContextProtocolEngine/Private/ModelContextProtocolToolLibrary.cpp:169-173).
		 * Comparisons are case-insensitive because FName equality ignores case and Epic's tool
		 * namespace is case-insensitive.
		 */
		TSet<FName> CollectToolLibraryFunctionNames()
		{
			TSet<FName> Names;
			for (TObjectIterator<UClass> It; It; ++It)
			{
				UClass* Class = *It;
				if (!Class->IsChildOf(UModelContextProtocolToolLibrary::StaticClass())
					|| Class->HasAnyClassFlags(CLASS_Abstract))
				{
					continue;
				}
				for (TFieldIterator<UFunction> FunctionIt(Class, EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
				{
					if (FunctionIt->HasAnyFunctionFlags(FUNC_Public))
					{
						Names.Add(FunctionIt->GetFName());
					}
				}
			}
			return Names;
		}

		FString ClassifySourceWith(const FString& ToolName, const TSet<FName>& LibraryFunctions)
		{
			if (NSAIEpicMCP::IsEpicMetaToolName(ToolName))
			{
				return TEXT("epic_meta");
			}
			if (FEpicMCPPublisher::Get().OwnsToolName(ToolName))
			{
				return TEXT("neostack");
			}
			if (LibraryFunctions.Contains(FName(*ToolName)))
			{
				return TEXT("tool_library");
			}
			return TEXT("other");
		}

		/** LibraryFunctions is the per-call snapshot from CollectToolLibraryFunctionNames(). */
		void DescribeTool(const IModelContextProtocolTool& Tool, const TSharedRef<FJsonObject>& Out, bool bIncludeSchema, const TSet<FName>& LibraryFunctions)
		{
			const FString Name = Tool.GetName();
			Out->SetStringField(TEXT("name"), Name);
			Out->SetStringField(TEXT("description"), Tool.GetDescription());
			Out->SetStringField(TEXT("source"), ClassifySourceWith(Name, LibraryFunctions));
			FString Reason;
			const bool bAllowed = IsCallAllowed(Name, Reason);
			Out->SetBoolField(TEXT("execution_allowed"), bAllowed);
			if (!bAllowed)
			{
				Out->SetStringField(TEXT("policy_reason"), Reason);
			}
			if (bIncludeSchema)
			{
				const TSharedPtr<FJsonObject> Input = Tool.GetInputJsonSchema();
				Out->SetObjectField(TEXT("input_schema"), Input.IsValid() ? Input : MakeShared<FJsonObject>());
				const TSharedPtr<FJsonObject> Output = Tool.GetOutputJsonSchema();
				if (Output.IsValid())
				{
					Out->SetObjectField(TEXT("output_schema"), Output);
				}
			}
		}

		void CollectAllResources(IModelContextProtocolModule& Module, FModelContextProtocolResourceDescriptorList& OutList)
		{
			// Copy: providers may be added while we enumerate.
			const TArray<TSharedRef<IModelContextProtocolResourceProvider>> Providers = Module.GetResourceProviders();
			for (const TSharedRef<IModelContextProtocolResourceProvider>& Provider : Providers)
			{
				Provider->ListResources(OutList);
			}
		}

		FString ProviderLabelForUri(const FString& Uri)
		{
			return Uri.StartsWith(TEXT("neostack://"), ESearchCase::IgnoreCase) ? TEXT("neostack") : TEXT("other");
		}
	}

	FString ClassifySource(const FString& ToolName)
	{
		// Single-tool entry point: one UClass walk. List() snapshots the set once for all tools.
		return ClassifySourceWith(ToolName, CollectToolLibraryFunctionNames());
	}

	bool IsCallAllowedWith(const FString& ToolName, const TArray<FString>& Allowed, const TArray<FString>& Blocked, FString& OutReason)
	{
		const bool bAllowed = UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(ToolName, Allowed, Blocked, &OutReason);
		if (!bAllowed && ToolName.Equals(NSAIEpicMCP::CallToolName, ESearchCase::IgnoreCase))
		{
			OutReason += TEXT(" call_tool dispatches to any top-level Epic tool (including published NeoStack tools); use the ue_toolsets MCP tool or ue_tool('call') for toolset execution instead.");
		}
		return bAllowed;
	}

	bool IsCallAllowed(const FString& ToolName, FString& OutReason)
	{
		const UNSAIEpicMCPSettings* Settings = UNSAIEpicMCPSettings::Get();
		if (!Settings)
		{
			OutReason = TEXT("NeoStack Epic MCP settings are unavailable; execution is denied.");
			return false;
		}
		return IsCallAllowedWith(ToolName, Settings->AllowedEpicToolCalls, Settings->BlockedEpicToolCalls, OutReason);
	}

	TSharedRef<FJsonObject> List(bool bIncludeSchema)
	{
		IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
		if (!Module)
		{
			return Unavailable();
		}
		TSharedRef<FJsonObject> Result = NSAIEpicMCP::MakeOkObject();
		Result->SetBoolField(TEXT("available"), true);
		TArray<TSharedPtr<FJsonValue>> Tools;
		// Copy: GetTools() is a reference to the live array.
		const TArray<TSharedRef<IModelContextProtocolTool>> Snapshot = Module->GetTools();
		// One UClass walk per list call instead of one per tool.
		const TSet<FName> LibraryFunctions = CollectToolLibraryFunctionNames();
		for (const TSharedRef<IModelContextProtocolTool>& Tool : Snapshot)
		{
			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			DescribeTool(*Tool, Entry, bIncludeSchema, LibraryFunctions);
			Tools.Add(MakeShared<FJsonValueObject>(Entry));
		}
		Result->SetArrayField(TEXT("tools"), Tools);
		Result->SetNumberField(TEXT("count"), Tools.Num());
		return Result;
	}

	TSharedRef<FJsonObject> Describe(const FString& ToolName)
	{
		IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
		if (!Module)
		{
			return Unavailable();
		}
		if (ToolName.IsEmpty())
		{
			return NSAIEpicMCP::MakeErrorObject(TEXT("'tool_name' is required for action 'describe'."));
		}
		const TSharedPtr<IModelContextProtocolTool> Tool = Module->FindTool(ToolName);
		if (!Tool.IsValid())
		{
			return NSAIEpicMCP::MakeErrorObject(FString::Printf(TEXT("Unknown Epic MCP tool '%s'."), *ToolName));
		}
		TSharedRef<FJsonObject> Result = NSAIEpicMCP::MakeOkObject();
		DescribeTool(*Tool, Result, /*bIncludeSchema*/ true, CollectToolLibraryFunctionNames());
		return Result;
	}

	TSharedRef<FJsonObject> Resources()
	{
		IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
		if (!Module)
		{
			return Unavailable();
		}
		FModelContextProtocolResourceDescriptorList Scratch;
		CollectAllResources(*Module, Scratch);

		TArray<TSharedPtr<FJsonValue>> Resources;
		// GetJsonArray() builds a fresh TSharedRef<FJsonValueArray> on every call
		// (ModelContextProtocolResources.h:54, .cpp:71-74 -> FJsonDomBuilder::FArray::AsJsonValue,
		// JsonDomBuilder.h:123-126). Hold it for the whole loop: iterating the AsArray() reference of
		// the temporary dangles once the temporary is destroyed at the end of the range-for init.
		const TSharedRef<FJsonValueArray> ResourceArray = Scratch.GetJsonArray();
		for (const TSharedPtr<FJsonValue>& Value : ResourceArray->AsArray())
		{
			const TSharedPtr<FJsonObject>* Descriptor = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Descriptor) || !Descriptor || !Descriptor->IsValid())
			{
				continue;
			}
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			FString Uri;
			(*Descriptor)->TryGetStringField(TEXT("uri"), Uri);
			Entry->SetStringField(TEXT("uri"), Uri);
			FString Field;
			if ((*Descriptor)->TryGetStringField(TEXT("name"), Field)) { Entry->SetStringField(TEXT("name"), Field); }
			if ((*Descriptor)->TryGetStringField(TEXT("title"), Field)) { Entry->SetStringField(TEXT("title"), Field); }
			if ((*Descriptor)->TryGetStringField(TEXT("description"), Field)) { Entry->SetStringField(TEXT("description"), Field); }
			if ((*Descriptor)->TryGetStringField(TEXT("mimeType"), Field)) { Entry->SetStringField(TEXT("mime_type"), Field); }
			Entry->SetStringField(TEXT("provider"), ProviderLabelForUri(Uri));
			Resources.Add(MakeShared<FJsonValueObject>(Entry));
		}
		TSharedRef<FJsonObject> Result = NSAIEpicMCP::MakeOkObject();
		Result->SetBoolField(TEXT("available"), true);
		Result->SetArrayField(TEXT("resources"), Resources);
		Result->SetNumberField(TEXT("count"), Resources.Num());
		Result->SetNumberField(TEXT("provider_count"), Module->GetResourceProviders().Num());
		return Result;
	}

	TSharedRef<FJsonObject> ReadResource(const FString& Uri, int32 MaxBytes)
	{
		IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
		if (!Module)
		{
			return Unavailable();
		}
		if (Uri.IsEmpty())
		{
			return NSAIEpicMCP::MakeErrorObject(TEXT("'uri' is required for action 'read_resource'."));
		}
		const int32 Limit = MaxBytes > 0 ? FMath::Min(MaxBytes, HardReadMaxBytes) : DefaultReadMaxBytes;

		// Only listed resources are readable; the owning provider is found the same way
		// Epic's resources/read does (Private/ModelContextProtocolServer.cpp:1018-1033).
		FModelContextProtocolResourceDescriptorList Scratch;
		CollectAllResources(*Module, Scratch);
		const TSharedPtr<const IModelContextProtocolResourceProvider> Provider = Scratch.FindResourceProvider(Uri);
		if (!Provider.IsValid())
		{
			return NSAIEpicMCP::MakeErrorObject(FString::Printf(TEXT("Resource '%s' is not listed by any Epic MCP resource provider."), *Uri));
		}

		TValueOrError<FModelContextProtocolResource, FString> Read = Provider->ReadResource(Uri);
		if (Read.HasError())
		{
			return NSAIEpicMCP::MakeErrorObject(Read.GetError());
		}

		const TSharedRef<FJsonObject> Body = Read.GetValue().GetJsonObject();
		TSharedRef<FJsonObject> Result = NSAIEpicMCP::MakeOkObject();
		Result->SetStringField(TEXT("uri"), Uri);
		Result->SetStringField(TEXT("provider"), ProviderLabelForUri(Uri));
		FString MimeType;
		if (Body->TryGetStringField(TEXT("mimeType"), MimeType))
		{
			Result->SetStringField(TEXT("mime_type"), MimeType);
		}
		bool bTruncated = false;
		FString Text;
		if (Body->TryGetStringField(TEXT("text"), Text))
		{
			if (Text.Len() > Limit)
			{
				Text.LeftInline(Limit);
				bTruncated = true;
			}
			Result->SetStringField(TEXT("text"), Text);
		}
		FString Blob;
		if (Body->TryGetStringField(TEXT("blob"), Blob))
		{
			// Base64: keep whole quads so a truncated blob still decodes.
			const int32 BlobLimit = (Limit / 3) * 4;
			if (Blob.Len() > BlobLimit)
			{
				Blob.LeftInline(BlobLimit - (BlobLimit % 4));
				bTruncated = true;
			}
			Result->SetStringField(TEXT("blob_base64"), Blob);
		}
		Result->SetBoolField(TEXT("truncated"), bTruncated);
		return Result;
	}

	void Call(const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments, float TimeoutSeconds, FCallComplete OnComplete)
	{
		if (!IsInGameThread())
		{
			AsyncTask(ENamedThreads::GameThread, [ToolName, Arguments, TimeoutSeconds, OnComplete = MoveTemp(OnComplete)]() mutable
			{
				Call(ToolName, Arguments, TimeoutSeconds, MoveTemp(OnComplete));
			});
			return;
		}

		TSharedPtr<FCallState> State = MakeShared<FCallState>();
		State->ToolName = ToolName;
		State->OnComplete = MoveTemp(OnComplete);
		State->StartSeconds = FPlatformTime::Seconds();

		IModelContextProtocolModule* Module = NSAIEpicMCP::GetEpicModule();
		if (!Module)
		{
			Complete(State, Unavailable());
			return;
		}
		if (ToolName.IsEmpty())
		{
			Complete(State, NSAIEpicMCP::MakeErrorObject(TEXT("'tool_name' is required for action 'call'.")));
			return;
		}

		FString PolicyReason;
		if (!IsCallAllowed(ToolName, PolicyReason))
		{
			TSharedRef<FJsonObject> Refused = NSAIEpicMCP::MakeErrorObject(PolicyReason);
			Refused->SetStringField(TEXT("policy_reason"), PolicyReason);
			Refused->SetBoolField(TEXT("execution_allowed"), false);
			Complete(State, Refused);
			return;
		}

		// Same process-wide guard as ue_toolsets: one Epic-side dispatch at a time, and any
		// re-entry into NeoStack while it is held is refused by the published adapters.
		if (!UE::NeoStack::ToolsetsBridge::TryAcquireExecutionGuard())
		{
			Complete(State, NSAIEpicMCP::MakeErrorObject(
				TEXT("A recursive epic_mcp dispatch was blocked by NeoStack: another Epic MCP or ToolsetRegistry call is still in flight.")));
			return;
		}
		State->bOwnsGuard = true;

		State->Tool = Module->FindTool(ToolName);
		if (!State->Tool.IsValid())
		{
			Complete(State, NSAIEpicMCP::MakeErrorObject(FString::Printf(TEXT("Unknown Epic MCP tool '%s'."), *ToolName)));
			return;
		}

		const UNSAIEpicMCPSettings* Settings = UNSAIEpicMCPSettings::Get();
		const float Timeout = FMath::Clamp(TimeoutSeconds > 0.0f ? TimeoutSeconds : (Settings ? Settings->CallTimeoutSeconds : 30.0f), 1.0f, 300.0f);
		State->DeadlineSeconds = State->StartSeconds + Timeout;
		State->RequestId = FModelContextProtocolToolRequestId(MakeShared<FJsonValueString>(FString::Printf(TEXT("neostack-%s"), *FGuid::NewGuid().ToString(EGuidFormats::DigitsLower))));
		GActiveCalls.Add(State);

		// Deliberately no FScopedTransaction: the tool may finish on a later frame and a
		// transaction spanning that boundary would capture unrelated user edits.
		TWeakPtr<FCallState> WeakState = State;
		State->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakState](float) -> bool
		{
			TSharedPtr<FCallState> Pinned = WeakState.Pin();
			if (!Pinned.IsValid() || Pinned->bCompleted)
			{
				return false;
			}
			if (FPlatformTime::Seconds() >= Pinned->DeadlineSeconds)
			{
				if (Pinned->Tool.IsValid())
				{
					Pinned->Tool->CancelAsync(Pinned->RequestId);
				}
				Complete(Pinned, NSAIEpicMCP::MakeErrorObject(
					TEXT("Epic MCP tool call timed out. NeoStack stopped waiting and requested CancelAsync; the underlying tool may still complete.")));
				return false;
			}
			return true;
		}));

		const TSharedPtr<FJsonObject> Args = Arguments.IsValid() ? Arguments : MakeShared<FJsonObject>();
		const TSharedPtr<IModelContextProtocolTool> Tool = State->Tool;
		Tool->RunAsync(State->RequestId, Args, [WeakState](const FModelContextProtocolToolResult& ToolResult)
		{
			// FResultCallback may fire from any thread (IModelContextProtocolTool.h:30); hop like Epic's server does.
			auto Deliver = [WeakState, ToolResult]()
			{
				TSharedPtr<FCallState> Pinned = WeakState.Pin();
				if (!Pinned.IsValid() || Pinned->bCompleted)
				{
					return;
				}
				TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
				NSAIEpicMCP::NormalizeEpicResult(ToolResult, Result);
				bool bIsError = false;
				Result->TryGetBoolField(TEXT("is_error"), bIsError);
				Result->SetBoolField(TEXT("ok"), !bIsError);
				if (bIsError)
				{
					FString Text;
					Result->TryGetStringField(TEXT("text"), Text);
					Result->SetStringField(TEXT("error"), Text.IsEmpty() ? TEXT("Epic MCP tool reported isError.") : Text);
				}
				Complete(Pinned, Result);
			};
			if (IsInGameThread())
			{
				Deliver();
			}
			else
			{
				AsyncTask(ENamedThreads::GameThread, MoveTemp(Deliver));
			}
		});
	}

	void CancelAll()
	{
		check(IsInGameThread());
		const TArray<TSharedPtr<FCallState>> Snapshot = GActiveCalls;
		for (const TSharedPtr<FCallState>& State : Snapshot)
		{
			if (State.IsValid() && State->Tool.IsValid())
			{
				State->Tool->CancelAsync(State->RequestId);
			}
			Complete(State, NSAIEpicMCP::MakeErrorObject(TEXT("Epic MCP tool call was cancelled by NeoStack.")));
		}
	}
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION

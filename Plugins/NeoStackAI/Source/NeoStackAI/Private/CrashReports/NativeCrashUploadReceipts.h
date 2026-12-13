// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CrashReports/NativeCrashReportOperation.h"

namespace NeoStackCrashReports
{
struct FStoredUploadReceipt
{
 FString CrashId, HistoryIdentity;
 FManualReportReceipt Receipt;
};
struct FUploadReceiptRead
{
 TArray<FStoredUploadReceipt> Records;
 bool bWritable = false;
};
// Worker-only, at most 32 small receipts / 64 KiB. This sidecar never writes the
// canonical history, whose legacy writers have independent synchronous behavior.
FUploadReceiptRead ReadUploadReceipts(const FString& HistoryPath, TFunctionRef<bool()> IsCancelled);
bool SaveUploadReceipt(const FString& HistoryPath, const FString& CrashId, const FString& HistoryIdentity,
 const FManualReportReceipt& Receipt, TFunctionRef<bool()> IsCancelled);
}

// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatLicenceChip.h"
#include "Widgets/SWidget.h"

namespace
{
class FFakeLicenceSource final : public NeoStackNativeChat::INativeLicenceSource
{
public:
	NeoStackNativeChat::FNativeLicenceSnapshot Snapshot;
	FSimpleMulticastDelegate Bridge;
	NeoStackNativeChat::FNativeLicenceSnapshot Read() const override { return Snapshot; }
	FSimpleMulticastDelegate& Changed() override { return Bridge; }
};
NeoStackNativeChat::FNativeLicenceSnapshot Snapshot(bool bEntitled, ELicenceSource Source, EEntitlementRefusal Refusal, ENeoStackAuthStatus Status = ENeoStackAuthStatus::SignedOut)
{
	NeoStackNativeChat::FNativeLicenceSnapshot S;
	S.bEntitled = bEntitled; S.Source = Source; S.Refusal = Refusal; S.Status = Status;
	S.NowSeconds = 1'800'000'000;
	return S;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatLicenceChipFormatTest, "NeoStack.NativeChat.LicenceChip.Format",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatLicenceChipFormatTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	// Verified users see nothing, whatever the build.
	TestFalse(TEXT("live verified hidden"), FormatNativeLicenceChip(Snapshot(true, ELicenceSource::Live, EEntitlementRefusal::None, ENeoStackAuthStatus::SignedIn)).bVisible);
	TestFalse(TEXT("source build hidden"), FormatNativeLicenceChip(Snapshot(true, ELicenceSource::SourceBuild, EEntitlementRefusal::None)).bVisible);

	auto Check = [&](const TCHAR* Row, const FNativeLicenceSnapshot& S, const TCHAR* Label, bool bAttention)
	{
		const FNativeLicenceChipView View = FormatNativeLicenceChip(S);
		TestTrue(FString::Printf(TEXT("%s visible"), Row), View.bVisible);
		TestEqual(FString::Printf(TEXT("%s label"), Row), View.Label.ToString(), FString(Label));
		TestEqual(FString::Printf(TEXT("%s attention"), Row), View.bAttention, bAttention);
		TestFalse(FString::Printf(TEXT("%s has a detail"), Row), View.Detail.IsEmpty());
		return View;
	};
	Check(TEXT("signed out"), Snapshot(false, ELicenceSource::None, EEntitlementRefusal::SignInRequired), TEXT("Signed out"), true);
	Check(TEXT("org required"), Snapshot(false, ELicenceSource::None, EEntitlementRefusal::OrgRequired, ENeoStackAuthStatus::SignedIn), TEXT("Not verified"), true);
	Check(TEXT("no plan"), Snapshot(false, ELicenceSource::None, EEntitlementRefusal::NotEntitled, ENeoStackAuthStatus::SignedIn), TEXT("Not verified"), true);
	{
		FNativeLicenceSnapshot S = Snapshot(false, ELicenceSource::None, EEntitlementRefusal::VerificationPending, ENeoStackAuthStatus::SignedIn);
		S.bPending = true;
		Check(TEXT("checking"), S, TEXT("Checking"), false);
	}
	Check(TEXT("signing in"), Snapshot(false, ELicenceSource::None, EEntitlementRefusal::VerificationPending, ENeoStackAuthStatus::SigningIn), TEXT("Signing in"), false);
	{
		FNativeLicenceSnapshot S = Snapshot(true, ELicenceSource::Lease, EEntitlementRefusal::None);
		S.bUnreachable = true; S.LeaseExpiresAt = S.NowSeconds + 40 * 86400;
		const FNativeLicenceChipView View = Check(TEXT("lease"), S, TEXT("Working offline (lease)"), false);
		TestTrue(TEXT("lease detail names the date"), View.Detail.ToString().Contains(TEXT("until")));
		// The same lease while the gateway is merely being asked is not "offline".
		S.bUnreachable = false; S.bPending = true;
		Check(TEXT("lease while checking"), S, TEXT("Checking"), false);
		S.Status = ENeoStackAuthStatus::SigningIn; S.bPending = false;
		Check(TEXT("lease while signing in"), S, TEXT("Signing in"), false);
	}
	{
		FNativeLicenceSnapshot S = Snapshot(true, ELicenceSource::Grace, EEntitlementRefusal::None);
		S.bUnreachable = true; S.GraceEndsAt = S.NowSeconds + 3 * 86400 + 60;
		Check(TEXT("grace"), S, TEXT("Working offline (grace, 4 days left)"), false);
		S.GraceEndsAt = S.NowSeconds + 60;
		Check(TEXT("grace last day"), S, TEXT("Working offline (grace, 1 days left)"), false);
	}
	{
		FNativeLicenceSnapshot S = Snapshot(false, ELicenceSource::None, EEntitlementRefusal::OfflineNoLease);
		S.bUnreachable = true;
		const FNativeLicenceChipView NoLease = Check(TEXT("offline no lease"), S, TEXT("Offline"), true);
		S.Refusal = EEntitlementRefusal::OfflineLeaseExpired;
		const FNativeLicenceChipView Expired = Check(TEXT("offline lease expired"), S, TEXT("Offline"), true);
		TestFalse(TEXT("expired lease has its own detail"), NoLease.Detail.EqualTo(Expired.Detail));
		TestTrue(TEXT("expired lease detail says expired"), Expired.Detail.ToString().Contains(TEXT("expired")));
	}
	// Offline copy never accuses the user.
	for (const EEntitlementRefusal Refusal : { EEntitlementRefusal::OfflineNoLease, EEntitlementRefusal::OfflineLeaseExpired })
	{
		FNativeLicenceSnapshot S = Snapshot(false, ELicenceSource::None, Refusal);
		S.bUnreachable = true;
		TestFalse(TEXT("offline detail never mentions billing"), FormatNativeLicenceChip(S).Detail.ToString().Contains(TEXT("billing")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatLicenceChipWidgetTest, "NeoStack.NativeChat.LicenceChip.Widget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatLicenceChipWidgetTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const auto Source = MakeShared<FFakeLicenceSource>();
	Source->Snapshot = Snapshot(true, ELicenceSource::Live, EEntitlementRefusal::None, ENeoStackAuthStatus::SignedIn);
	int32 Opened = 0;
	const TSharedRef<SWidget> Chip = BuildNativeLicenceChipForTest(Source, FSimpleDelegate::CreateLambda([&] { ++Opened; }));
	TestFalse(TEXT("verified: hidden"), NativeLicenceChipViewForTest(Chip).bVisible);
	TestEqual(TEXT("verified: collapsed"), int32(Chip->GetVisibility().IsVisible()), 0);
	ClickNativeLicenceChipForTest(Chip);
	TestEqual(TEXT("a hidden chip does not open settings"), Opened, 0);

	Source->Snapshot = Snapshot(false, ELicenceSource::None, EEntitlementRefusal::SignInRequired);
	Source->Bridge.Broadcast();
	TestTrue(TEXT("signed out: visible"), NativeLicenceChipViewForTest(Chip).bVisible);
	TestEqual(TEXT("signed out: label"), NativeLicenceChipViewForTest(Chip).Label.ToString(), FString(TEXT("Signed out")));
	TestTrue(TEXT("signed out: widget visible"), Chip->GetVisibility().IsVisible());
	ClickNativeLicenceChipForTest(Chip);
	TestEqual(TEXT("click opens Account settings"), Opened, 1);

	Source->Snapshot = Snapshot(true, ELicenceSource::Live, EEntitlementRefusal::None, ENeoStackAuthStatus::SignedIn);
	Source->Bridge.Broadcast();
	TestFalse(TEXT("verified again: hidden"), NativeLicenceChipViewForTest(Chip).bVisible);

	Source->Snapshot = Snapshot(false, ELicenceSource::None, EEntitlementRefusal::NotEntitled, ENeoStackAuthStatus::SignedIn);
	Source->Bridge.Broadcast();
	TestTrue(TEXT("not entitled: visible"), NativeLicenceChipViewForTest(Chip).bVisible);
	ShutdownNativeLicenceChip(Chip);
	TestFalse(TEXT("shutdown hides"), NativeLicenceChipViewForTest(Chip).bVisible);
	ClickNativeLicenceChipForTest(Chip);
	Source->Snapshot = Snapshot(false, ELicenceSource::None, EEntitlementRefusal::SignInRequired);
	Source->Bridge.Broadcast();
	TestEqual(TEXT("shutdown detaches the source and the delegate"), Opened, 1);
	TestFalse(TEXT("no refresh after shutdown"), NativeLicenceChipViewForTest(Chip).bVisible);
	return true;
}
#endif

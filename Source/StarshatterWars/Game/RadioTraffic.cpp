/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         RadioTraffic.cpp
	AUTHOR:       Carlos Bott
	ORIGINAL AUTHOR AND STUDIO: John DiCamillo / Destroyer Studios LLC


	OVERVIEW
	========
	Radio message handler class implementation
*/

#include "RadioTraffic.h"
#include "../Display/TaskforceDlg.h"
#include "SimRegion.h"
#include "StarSystem.h"

#include "RadioMessage.h"
#include "RadioView.h"
#include "RadioVox.h"
#include "RadioBanks.h"
#include "Instruction.h"
#include "Ship.h"
#include "FlightDeck.h"
#include "SimContact.h"
#include "SimElement.h"
#include "Sim.h"
#include "Game.h"
#include "Text.h"
#include <string>

// Unreal logging (replaces Print):
#include "Logging/LogMacros.h"

// Local log category for this translation unit:
DEFINE_LOG_CATEGORY_STATIC(LogRadioTraffic, Log, All);

// +----------------------------------------------------------------------+

RadioTraffic* RadioTraffic::radio_traffic = nullptr;
static int32 RadioDispatchDepth = 0;

// +----------------------------------------------------------------------+

RadioTraffic::RadioTraffic()
{
	radio_traffic = this;
}

RadioTraffic::~RadioTraffic()
{
	traffic.destroy();
}

// +----------------------------------------------------------------------+

void
RadioTraffic::Initialize()
{
	if (!radio_traffic)
		radio_traffic = new RadioTraffic;
}

void
RadioTraffic::Close()
{
	delete radio_traffic;
	radio_traffic = nullptr;
}

// +--------------------------------------------------------------------+

void
RadioTraffic::SendQuickMessage(Ship* ship, RadioMessageAction action)
{
	if (!ship) return;

	SimElement* elem = ship->GetElement();

	if (elem) {
		if (action >= RadioMessageAction::REQUEST_PICTURE) {
            InboundSlot* Inbound = ship->GetInbound();
            Ship* controller = (action == RadioMessageAction::CALL_FINALS || action == RadioMessageAction::REQUEST_LANDING_CLEARANCE) && Inbound && Inbound->GetDeck()
                ? const_cast<Ship*>(Inbound->GetDeck()->GetCarrier()) : ship->GetController();

			if (controller && !ship->IsStarship()) {
				RadioMessage* msg = new RadioMessage(controller, ship, action);
				Transmit(msg);
			}
		}
		else if (action >= RadioMessageAction::SPLASH_1 && action <= RadioMessageAction::DISTRESS) {
			RadioMessage* msg = new RadioMessage((SimElement*)0, ship, action);
			Transmit(msg);
		}
		else {
			RadioMessage* msg = new RadioMessage(elem, ship, action);

			if (action == RadioMessageAction::ATTACK || action == RadioMessageAction::ESCORT)
				msg->AddTarget(ship->GetTarget());

			Transmit(msg);
		}
	}
}

// +----------------------------------------------------------------------+

void
RadioTraffic::Transmit(RadioMessage* msg)
{
	if (msg && radio_traffic) {
		radio_traffic->SendRadioMessage(msg);
	}
    else delete msg;
}

// +----------------------------------------------------------------------+

void
RadioTraffic::SendRadioMessage(RadioMessage* msg)
{
	if (!msg) return;
    ++RadioDispatchDepth;

	Sim* sim = Sim::GetSim();
	Ship* player = sim ? sim->GetPlayerShip() : nullptr;
	int   iff = 0;

	if (player)
		iff = player->GetIFF();

	if (msg->DestinationShip()) {
		traffic.append(msg);

		if (msg->GetChannel() == 0 || msg->GetChannel() == iff)
			DisplayMessage(msg);

		msg->DestinationShip()->HandleRadioMessage(msg);
	}

	else if (msg->DestinationElem()) {
		traffic.append(msg);

		if (msg->GetChannel() == 0 || msg->GetChannel() == iff)
			DisplayMessage(msg);

		msg->DestinationElem()->HandleRadioMessage(msg);
	}

	else {
		if (msg->GetChannel() == 0 || msg->GetChannel() == iff)
			DisplayMessage(msg);

		delete msg;
	}
    if (--RadioDispatchDepth == 0)
        while (traffic.size() > 256) delete traffic.removeIndex(0);
}

// +----------------------------------------------------------------------+

Text
RadioTraffic::TranslateVox(const char* phrase)
{
	Text vox = "vox.";
	vox += phrase;
	vox.toLower();
	vox = Game::GetText(vox);

	if (vox.contains("vox."))  // failed to translate
		return Text(phrase);   // return the original text

	return vox;
}

void
RadioTraffic::DisplayMessage(RadioMessage* msg)
{
	if (!msg) return;

	std::string Message;
	std::string DisplayText;
	char src_buf[64];    src_buf[0] = 0;
	char dst_buf[64];    dst_buf[0] = 0;
	char act_buf[64];    act_buf[0] = 0;
	int  vox_channel = 0;

	Ship* dst_ship = msg->DestinationShip();
	SimElement* dst_elem = msg->DestinationElem();

	// BUILD SRC AND DST BUFFERS -------------------

	if (msg->GetSender()) {
		const Ship* sender = msg->GetSender();

        const bool Capital = sender->IsStarship();
        vox_channel = SSWRadioBanks::Select(sender->GetIdentity(), Capital,
            Capital ? 0 : sender->GetElementIndex());

        // orders to self?
        if (dst_elem && dst_elem->GetNumShips() == 1 && dst_elem->GetShip(1) == sender) {
            if (msg->GetRadioAction() >= RadioMessageAction::CALL_ENGAGING)
                sprintf_s(src_buf, "%s", sender->GetName());
        }
        else {
			if (msg->GetRadioAction() >= RadioMessageAction::CALL_ENGAGING) {
				sprintf_s(src_buf, "%s", sender->GetName());
			}
			else {
				sprintf_s(src_buf, "This is %s", sender->GetName());

				if (dst_ship) {
					// internal announcement
					if (dst_ship->GetElement() == sender->GetElement()) {
						dst_elem = sender->GetElement();
						int index = sender->GetElementIndex();

						if (index > 1 && dst_elem) {
							sprintf_s(dst_buf, "%s Leader", (const char*)dst_elem->GetName());
							sprintf_s(src_buf, "this is %s %d", (const char*)dst_elem->GetName(), index);
						}
						else {
							sprintf_s(src_buf, "this is %s leader", (const char*)dst_elem->GetName());
						}
					}

					else {
						strcpy_s(dst_buf, (const char*)dst_ship->GetName());
						src_buf[0] = tolower(src_buf[0]);
					}
				}

				else if (dst_elem) {
					// flight
					if (dst_elem->GetNumShips() > 1) {
						sprintf_s(dst_buf, "%s Flight", (const char*)dst_elem->GetName());

						// internal announcement
						if (sender->GetElement() == dst_elem) {
							int index = sender->GetElementIndex();

							if (index > 1) {
								sprintf_s(dst_buf, "%s Leader", (const char*)dst_elem->GetName());
								sprintf_s(src_buf, "this is %s %d", (const char*)dst_elem->GetName(), index);
							}
							else {
								sprintf_s(src_buf, "this is %s leader", (const char*)dst_elem->GetName());
							}
						}
					}

					// solo
					else {
						strcpy_s(dst_buf, (const char*)dst_elem->GetName());
						src_buf[0] = tolower(src_buf[0]);
					}
				}
			}
		}
	}

	// BUILD ACTION AND TARGET BUFFERS -------------------

	SimObject* target = 0;

	strcpy_s(act_buf, RadioMessage::ActionName(msg->GetRadioAction()));

	if (msg->TargetList().size() > 0)
		target = msg->TargetList()[0];

	if (msg->GetRadioAction() == RadioMessageAction::ACK || msg->GetRadioAction() == RadioMessageAction::NACK) {

		if (dst_ship == msg->GetSender()) {
			src_buf[0] = 0;
			dst_buf[0] = 0;

			if (msg->GetRadioAction() == RadioMessageAction::ACK)
				Message = std::string(TranslateVox("Acknowledged").data()) + ".";
			else
				Message = std::string(TranslateVox("Unable").data()) + ".";
		}
		else if (msg->GetSender()) {
			dst_buf[0] = 0;

			if (msg->GetInfo().length()) {
				Message = std::string(TranslateVox(act_buf).data()) + ". " + msg->GetInfo().data();
			}
			else {
				Message = std::string(TranslateVox(act_buf).data()) + ".";
			}
		}
		else {
			if (msg->GetInfo().length()) {
				Message = std::string(TranslateVox(act_buf).data()) + ". " + msg->GetInfo().data();
			}
			else {
				Message = std::string(TranslateVox(act_buf).data()) + ".";
			}
		}
	}

	else if (msg->GetRadioAction() == RadioMessageAction::MOVE_PATROL) {
		Message = TranslateVox("Move patrol.").data();
	}

	else if (target && dst_ship && msg->GetSender()) {
		SimContact* c = msg->GetSender()->FindContact(target);

		if (c && c->GetIFF(msg->GetSender()) > 10) {
			Message = std::string(TranslateVox(act_buf).data()) + " " + TranslateVox("unknown contact").data() + ".";
		}

		else {
			Message = std::string(TranslateVox(act_buf).data()) + " " + target->GetName() + ".";
		}
	}

	else if (target) {
		Message = std::string(TranslateVox(act_buf).data()) + " " + target->GetName() + ".";
	}

	else if (msg->GetInfo().length()) {
		Message = std::string(TranslateVox(act_buf).data()) + " " + msg->GetInfo().data();
	}

	else {
		Message = TranslateVox(act_buf).data();
	}

	if (Message.empty() || (Message.back() != '!' && Message.back() != '.' && Message.back() != '?'))
		Message += '.';

	if (dst_buf[0])
		DisplayText = std::string(TranslateVox(dst_buf).data()) + " ";
	if (src_buf[0])
		DisplayText += std::string(TranslateVox(src_buf).data()) + ". ";
	DisplayText += Message;
	if (dst_buf[0] || src_buf[0])
		DisplayText[0] = static_cast<char>(toupper(static_cast<unsigned char>(DisplayText[0])));

	// Debug (replaces legacy Print):
	UE_LOG(LogRadioTraffic, Verbose, TEXT("RADIO: %hs"), DisplayText.c_str());

	// vox:
    if constexpr (SSWRadioBanks::Imported != 0u)
        vox_channel = SSWRadioBanks::VoiceFor(msg->GetSender(),vox_channel);
    const char* path[] = { "1", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10",
        "11", "12", "13", "14", "15", "16" };

	RadioVox* vox = new RadioVox(vox_channel, path[vox_channel], DisplayText.c_str());
    Sim* CurrentSim = Sim::GetSim();
    const Ship* Player = CurrentSim ? CurrentSim->GetPlayerShip() : nullptr;
    const Ship* Sender = msg->GetSender();
    if (Player && Sender && Sender != Player && Sender->GetIFF() == Player->GetIFF())
    {
        FFleetRadioReport& Report = FleetReports.Emplace_GetRef();
        Report.Sequence = NextReportSequence++;
        const auto Action = msg->GetRadioAction();
        Report.bRecovery = Action >= RadioMessageAction::CALL_INBOUND && Action <= RadioMessageAction::CALL_WAVE_OFF;
        const Ship* Vessel = Report.bRecovery && dst_ship && dst_ship != Player && dst_ship->GetIFF() == Player->GetIFF()
            && !dst_ship->IsStarship() ? dst_ship : Sender;
        Report.ShipId = Vessel->GetIdentity();
        Report.HullId = Vessel->GetHullId();
        Report.ShipName = UTF8_TO_TCHAR(Vessel->GetName());
        if (SimElement* Element = Vessel->GetElement())
            Report.TaskForce = ResolveFleetTaskForce(Element->GetCombatGroup());
        Report.Message = UTF8_TO_TCHAR(DisplayText.c_str());
        if (SimRegion* Region = Vessel->GetRegion())
        {
            Report.Sector = UTF8_TO_TCHAR(Region->GetName());
            if (const StarSystem* System = Region->GetSystem())
                Report.System = UTF8_TO_TCHAR(System->GetName());
        }
        if (FleetReports.Num() > 128)
            FleetReports.RemoveAt(0);
    }
    const int HUDSource = msg->GetSender()
        ? (Sim::GetSim() && msg->GetSender() == Sim::GetSim()->GetPlayerShip() ? 1 : 2) : 0;

	if (vox) {
        vox->SetHUDSource(HUDSource);
		vox->AddPhrase(dst_buf);
		vox->AddPhrase(src_buf);
		vox->AddPhrase(act_buf);

		if (!vox->Start()) {
			RadioView::Message(DisplayText.c_str(), HUDSource);
			delete vox;
		}
	}
}

// +----------------------------------------------------------------------+

bool RadioTraffic::AcknowledgeFleetReport(uint64 Sequence)
{
    if (!radio_traffic) return false;
    auto* Report = radio_traffic->FleetReports.FindByPredicate([Sequence](const FFleetRadioReport& Entry)
    {
        return Entry.Sequence == Sequence;
    });
    if (!Report) return false;
    Report->bAcknowledged = true;
    return true;
}

TArray<FFleetRadioReport> RadioTraffic::IncomingFleetReports()
{
    return radio_traffic ? radio_traffic->FleetReports : TArray<FFleetRadioReport>();
}

void
RadioTraffic::DiscardMessages()
{
    if (radio_traffic)
    {
        radio_traffic->traffic.destroy();
        radio_traffic->FleetReports.Reset();
    }
}

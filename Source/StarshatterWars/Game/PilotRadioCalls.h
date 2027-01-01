#pragma once

// Stable clip names match the approved recording sheets. No asset index rebuild per take.
namespace PilotRadio
{
    struct FCall { const char* Key; const char* Caption; };
    inline constexpr FCall Calls[] = {
        { "nav_joker", "Joker fuel." },
        { "nav_bingo", "Bingo fuel." },
        { "nav_bingo_rtb", "Bingo fuel, returning to base." },
        { "nav_minimum", "Minimum fuel." },
        { "nav_emergency", "Mayday, emergency fuel!" },
        { "nav_empty", "Mayday, out of fuel!" },
        { "nav_vampire_missile_warning", "Vampire! Vampire! Vampire!" },
        { "nav_multiple_vampires", "Multiple vampires inbound!" },
        { "nav_missile_defensive", "Missile inbound, defending!" },
        { "nav_spike", "Spiked!" },
        { "nav_mud", "Mud spike!" },
        { "nav_defeat", "Missile defeated." },
        { "nav_bogey", "Bogey, unknown contact." },
        { "nav_bandit", "Bandit, radar contact." },
        { "nav_no_joy", "No joy." },
        { "nav_visual", "Visual, friendly." },
        { "nav_blind", "Blind, lost visual." },
        { "nav_merged", "Merged!" },
        { "nav_pitbull", "Pitbull!" },
        { "nav_guns", "Guns, guns, guns!" },
        { "nav_rifle", "Rifle!" },
        { "nav_pickle", "Pickle!" },
        { "nav_winchester", "Winchester." },
        { "nav_dry_guns", "Guns dry." },
        { "nav_inbound", "Marshal, inbound for recovery." },
        { "nav_holding", "Established in marshal." },
        { "nav_ball", "I have the ball." },
        { "nav_clara", "Clara." },
        { "nav_waveoff", "Waving off!" },
        { "nav_bolter", "Bolter, going around!" },
        { "nav_foul", "Foul deck, going around!" },
        { "nav_clear", "Clear of the landing area." },
        { "atis_with_information_alpha", "With information Alpha." },
        { "atis_with_information_bravo", "With information Bravo." },
        { "atis_with_information_charlie", "With information Charlie." },
        { "atis_with_information_delta", "With information Delta." },
        { "atis_with_information_echo", "With information Echo." },
        { "atis_with_information_foxtrot", "With information Foxtrot." },
        { "atis_with_information_golf", "With information Golf." },
        { "atis_with_information_hotel", "With information Hotel." },
        { "atis_with_information_india", "With information India." },
        { "atis_with_information_juliett", "With information Juliett." },
        { "atis_with_information_kilo", "With information Kilo." },
        { "atis_with_information_lima", "With information Lima." },
        { "atis_with_information_mike", "With information Mike." },
        { "atis_with_information_november", "With information November." },
        { "atis_with_information_oscar", "With information Oscar." },
        { "atis_with_information_papa", "With information Papa." },
        { "atis_with_information_quebec", "With information Quebec." },
        { "atis_with_information_romeo", "With information Romeo." },
        { "atis_with_information_sierra", "With information Sierra." },
        { "atis_with_information_tango", "With information Tango." },
        { "atis_with_information_uniform", "With information Uniform." },
        { "atis_with_information_victor", "With information Victor." },
        { "atis_with_information_whiskey", "With information Whiskey." },
        { "atis_with_information_xray", "With information X-ray." },
        { "atis_with_information_yankee", "With information Yankee." },
        { "atis_with_information_zulu", "With information Zulu." },
        { "customs_on_station", "Dispatch, on station for customs patrol." },
        { "customs_scan", "Customs inspection. Hold course for cargo scan." },
        { "customs_clear", "Cargo checks out. Cleared to proceed." },
        { "customs_pursue", "Contraband confirmed. In pursuit." },
        { "customs_stop", "Police! Cut your engines and stand by for boarding." },
        { "customs_detained", "Dispatch, transport detained. Returning to base." },
        { "customs_harm", "Cease fire! Civilian transport damaged!" },
        { "customs_escape", "Dispatch, we lost the runner." },
    };
    inline constexpr int NavalCount = 32;
    inline constexpr int Count = sizeof(Calls)/sizeof(Calls[0]);
    inline constexpr int PoliceStart = NavalCount + 26;
    enum EPoliceCall { OnStation = PoliceStart, Scan, Cleared, Pursuit, StopEngines, Detained, Harmed, Escaped };
    static_assert(Count == Escaped + 1);
    struct FGroup { const char* Label; int First; int Size; };
    inline constexpr FGroup Groups[] = {
        {"Fuel and emergencies",0,6}, {"Threat warnings",6,6},
        {"Contacts",12,6}, {"Weapons",18,6}, {"Carrier recovery",24,8}
    };
}

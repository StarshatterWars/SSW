#pragma once

class Ship;
namespace SSWRadioBanks
{
    int VoiceFor(const Ship* Sender, int Fallback);
    // A new bank is enabled only after the import audit has indexed its full set.
    #include "RadioBankAvailability.inl"

    constexpr int Select(unsigned Identity, bool Starship, int ElementIndex, unsigned Ready=Imported)
    {
        if (Starship)
        {
            const int Ships[] = {5,6,7,10};
            return Ships[Identity%((Ready & (1u<<10)) ? 4u : 3u)];
        }
        const int Pilots[] = {1,2,3,4,8,9};
        const bool Eight=(Ready & (1u<<8))!=0, Nine=(Ready & (1u<<9))!=0;
        if (!Eight && !Nine)
            return ElementIndex<=0 ? 1 : 1+(ElementIndex-1)%4;
        const unsigned Slot=Identity%(4u+Eight+Nine);
        return Slot==4 && !Eight ? 9 : Pilots[Slot];
    }
    static_assert(Select(3,true,1,0)==5 && Select(3,true,1,1024)==10);
    static_assert(Select(4,false,1,256)==8 && Select(4,false,1,512)==9);
    static_assert(Select(5,false,1,768)==9 && Select(5,false,4,0)==4);
}

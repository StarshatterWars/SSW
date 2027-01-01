#pragma once

namespace MiningReportRange
{
    constexpr int MaxIndex=5;
    constexpr int Required(int Index) { return Index*2; }
    constexpr int Unlocked(int Level) { return Level<2?0:Level>=10?MaxIndex:Level/2; }
    constexpr int Hops(int Index) { return Index>1?Index-1:0; }

    // Discover each system once, using only the previous hop's frontier.
    template<class Frontier,class Systems,class Discover>
    void Expand(Frontier Current,const Systems& All,int Limit,Discover Visit)
    {
        for (int Hop=0;Hop<Limit;++Hop)
        {
            Frontier Next;
            bool Found=false;
            for (auto* From:Current)
                for (auto* To:All)
                    if (To && Visit(From,To))
                    {
                        Next.Add(To);
                        Found=true;
                    }
            if (!Found) break;
            Current=Next;
        }
    }
}

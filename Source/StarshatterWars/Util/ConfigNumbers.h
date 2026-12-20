#pragma once

#include <charconv>
#include <initializer_list>
#include <limits>
#include <string_view>

namespace SSW::ConfigNumbers
{
    inline bool Decimal(std::string_view Field, int& Value)
    {
        constexpr std::string_view Space = " \t\r\n\v\f";
        const auto Start = Field.find_first_not_of(Space);
        if (Start == Field.npos) return false;
        Field = Field.substr(Start, Field.find_last_not_of(Space) - Start + 1);
        // from_chars accepts a minus sign but legacy bindings also allow +N.
        if (Field.front() == '+')
        {
            Field.remove_prefix(1);
            if (Field.empty() || Field.front() == '-') return false;
        }
        int Parsed = 0;
        const auto End = Field.data() + Field.size();
        const auto Result = std::from_chars(Field.data(), End, Parsed);
        if (Result.ec != std::errc{} || Result.ptr != End) return false;
        Value = Parsed;
        return true;
    }

    inline bool MissionSeconds(std::string_view Input, int& Seconds)
    {
        // Existing missions can omit the day and trailing clock fields.
        int Days = 0;
        const auto Slash = Input.find('/');
        if (Slash != Input.npos)
        {
            if (!Decimal(Input.substr(0, Slash), Days)) return false;
            Input.remove_prefix(Slash + 1);
        }
        long long Total = Days * 86400LL;
        for (const int Factor : {3600, 60, 1})
        {
            const auto Colon = Input.find(':');
            int Part = 0;
            if (!Decimal(Input.substr(0, Colon), Part)) return false;
            Total += static_cast<long long>(Part) * Factor;
            if (Colon == Input.npos) break;
            if (Factor == 1) return false;
            Input.remove_prefix(Colon + 1);
        }
        if (Total < (std::numeric_limits<int>::min)() || Total > (std::numeric_limits<int>::max)()) return false;
        Seconds = static_cast<int>(Total);
        return true;
    }
}

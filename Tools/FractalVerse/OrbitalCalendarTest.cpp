#include "../../Source/StarshatterWars/Hyper/OrbitalCalendar.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
int main(){
    using namespace OrbitalCalendar;
    int n=0;
    for (double e:{0.,.0167,.21834701595,.75}) {
        double y=28490226.883462224;
        for(int m=0;m<12;m++){
            double t=y*Boundary(m,e);
            auto a=At(t+.01,0,y,e,72182.4);
            auto b=At(t+y-.01,0,y,e,72182.4);
            assert(a.Month==m+1 && a.Day==1 && a.Year==1);
            assert(b.Month==(m==0?12:m) && b.Year==(m==0?1:2));
            assert(At(t+.01,0,y,e,0).Day==0);
            ++n;
        }
        assert(At(y,0,y,e,72182.4).Year==2);
        assert(At(72182.41,0,y,e,72182.4).Day==2);
    }
    printf("%d arc boundaries checked\n",n);
}
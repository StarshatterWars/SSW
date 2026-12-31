#pragma once
#include <cmath>

namespace MentorCircuit
{
    constexpr int MissionId = 900003;
    constexpr double EntrySpeed = 1670. / 30.;
    enum class Action { StopAndLaunch, WaveOff, TouchAndGo, Park };
    constexpr Action Next(int pass)
    {
        switch (pass)
        {
            case 0: case 2: return Action::StopAndLaunch;
            case 1: return Action::WaveOff;
            case 3: return Action::TouchAndGo;
            default: return Action::Park;
        }
    }

    struct Pose { double forward, right, yaw, speed; bool done; };

    // Integrate a quintic speed profile so the endpoint is independent of tick rate.
    inline Pose Straight(double seconds, double duration, double from, double to, double start, double lane)
    {
        const double u = seconds >= duration ? 1. : seconds/duration;
        const double v = from+(to-from)*u*u*u*(10.+u*(-15.+6.*u));
        const double x = duration*(from*u+(to-from)*u*u*u*u*(2.5+u*(-3.+u)));
        return {start+x,lane,0.,v,seconds>=duration};
    }

    inline Pose Departure(double seconds, double side, double scale)
    {
        // Give the side shutter two seconds of travel, then leave the stall nose first.
        const double t=(seconds>2. ? seconds-2. : 0.)/scale;
        constexpr double halfPi=1.5707963267948966;
        constexpr double radius=29., length=45.+halfPi*radius;
        const double u=t>=18. ? 1. : t/18.;
        const double distance=length*u*u*u*(10.+u*(-15.+6.*u));
        const double speed=length*30.*u*u*(1.-u)*(1.-u)/18.;
        if (distance<45.)
            return {87.*scale,side*(106.-distance)*scale,-side*halfPi,speed,false};
        const double a=(distance-45.)/radius;
        return {(116.-radius*std::cos(a))*scale,side*(61.-radius*std::sin(a))*scale,
            side*(a-halfPi),speed,t>=18.};
    }

    inline Pose Sample(Action mode, double seconds, double side, double scale=1.)
    {
        if (scale!=1.)
        {
            Pose p=Sample(mode,seconds/scale,side);
            p.forward*=scale;
            p.right*=scale;
            return p;
        }
        const double lane = 32.*side;
        if (mode == Action::TouchAndGo)
            return Straight(seconds,5.,EntrySpeed,165.,-30.,lane);
        if (mode == Action::StopAndLaunch)
        {
            constexpr double brake=176./EntrySpeed;
            if (seconds < brake+3.)
            {
                Pose p=Straight(seconds,brake,EntrySpeed,0.,-30.,lane);
                p.done=false;
                return p;
            }
            return Straight(seconds-brake-3.,5.,0.,180.,58.,lane);
        }
        constexpr double taxi=8.5, radius=29., halfPi=1.5707963267948966;
        constexpr double brake=176./(EntrySpeed+taxi), turn=halfPi*radius/taxi;
        if (seconds<brake)
            return Straight(seconds,brake,EntrySpeed,taxi,-30.,lane);
        if (seconds<brake+turn)
        {
            const double angle=(seconds-brake)*taxi/radius;
            return {58.+radius*std::sin(angle),lane+side*radius*(1.-std::cos(angle)),side*angle,taxi,false};
        }
        const Pose p=Straight(seconds-brake-turn,90./taxi,taxi,0.,61.,0.);
        return {87.,side*p.forward,side*halfPi,p.speed,p.done};
    }
}

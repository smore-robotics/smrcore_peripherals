#pragma once
#include <algorithm>
#include <array>
#include <cmath>
namespace smrcore::peripherals::detail
{
inline std::array<double, 2> PhysicalHandAmplitudes(double left_arm,
                                                   double right_arm,
                                                   bool face_to_face)
{
    return face_to_face ? std::array<double, 2>{right_arm, left_arm}
                        : std::array<double, 2>{left_arm, right_arm};
}

// Feedback only: never used by the motion controller.
class ForceHaptics
{
public:
    double Update(const std::array<double, 6>& wrench, double dt, bool active)
    {
        if (!active || !std::isfinite(dt) || dt <= 0.0 || dt > 0.1)
        {
            Reset();
            return 0.0;
        }
        for (double value : wrench)
        {
            if (!std::isfinite(value))
            {
                Reset();
                return 0.0;
            }
        }
        const double force = std::hypot(wrench[0], wrench[1], wrench[2]);
        filtered_ += (1.0 - std::exp(-dt / 0.1)) * (force - filtered_);
        const double target = 0.7 * std::clamp((filtered_ - 5.0) / 15.0, 0.0, 1.0);
        amplitude_ += std::clamp(target - amplitude_, -2.0 * dt, 2.0 * dt);
        return amplitude_;
    }
    void Reset() { filtered_ = 0.0; amplitude_ = 0.0; }
private:
    double filtered_ = 0.0;
    double amplitude_ = 0.0;
};
}

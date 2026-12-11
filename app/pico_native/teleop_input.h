#pragma once

#include <math.h>
#include <stdint.h>
#include <time.h>

typedef struct
{
    XrPosef pose;
    XrVector2f thumbstick;
    float grip;
    float trigger;
    bool tracked;
    bool pulsing;
    double last_pulse_ms;
    int haptic_result;
    unsigned pulses;
} TeleopHand;

typedef struct
{
    XrPosef head;
    TeleopHand hands[2];
    bool head_tracked;
    double time_ms;
    uint64_t sequence;
} TeleopSample;

typedef struct
{
    XrAction pose;
    XrAction grip;
    XrAction trigger;
    XrAction thumbstick;
} TeleopActions;

static double monotonic_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000.0 + now.tv_nsec / 1000000.0;
}

static bool read_pose(XrSpace from, XrSpace local, XrTime time, XrPosef *pose)
{
    XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION};
    const XrSpaceLocationFlags flags = XR_SPACE_LOCATION_POSITION_VALID_BIT |
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
        XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
        XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    if (xrLocateSpace(from, local, time, &loc) != XR_SUCCESS ||
        (loc.locationFlags & flags) != flags)
    {
        return false;
    }
    const XrPosef value = loc.pose;
    if (!isfinite(value.position.x) || !isfinite(value.position.y) ||
        !isfinite(value.position.z) || !isfinite(value.orientation.x) ||
        !isfinite(value.orientation.y) || !isfinite(value.orientation.z) ||
        !isfinite(value.orientation.w))
    {
        return false;
    }
    *pose = value;
    return true;
}

static bool read_input_float(XrSession session, XrPath hand, XrAction action,
                             float *dst)
{
    XrActionStateGetInfo query = {XR_TYPE_ACTION_STATE_GET_INFO};
    query.action = action;
    query.subactionPath = hand;
    XrActionStateFloat value = {XR_TYPE_ACTION_STATE_FLOAT};
    if (xrGetActionStateFloat(session, &query, &value) != XR_SUCCESS ||
        !value.isActive || !isfinite(value.currentState))
    {
        *dst = 0.0f;
        return false;
    }
    *dst = value.currentState;
    return true;
}

static void sample_input(TeleopSample *s, XrSession session, XrSpace local,
                         XrSpace head, const XrSpace hand_spaces[2],
                         const TeleopActions *actions, const XrPath hands[2],
                         XrTime time, bool focused)
{
    s->time_ms = monotonic_ms();
    ++s->sequence;
    s->head_tracked = focused && read_pose(head, local, time, &s->head);
    for (int i = 0; i < 2; ++i)
    {
        TeleopHand *hand = &s->hands[i];
        hand->tracked = s->head_tracked &&
            read_pose(hand_spaces[i], local, time, &hand->pose) &&
            read_input_float(session, hands[i], actions->grip, &hand->grip) &&
            read_input_float(session, hands[i], actions->trigger, &hand->trigger);
        hand->thumbstick = (XrVector2f){0};
        if (!hand->tracked)
        {
            hand->grip = hand->trigger = 0.0f;
            continue;
        }

        XrActionStateGetInfo query = {XR_TYPE_ACTION_STATE_GET_INFO};
        query.action = actions->thumbstick;
        query.subactionPath = hands[i];
        XrActionStateVector2f stick = {XR_TYPE_ACTION_STATE_VECTOR2F};
        if (xrGetActionStateVector2f(session, &query, &stick) == XR_SUCCESS &&
            stick.isActive && isfinite(stick.currentState.x) && isfinite(stick.currentState.y))
        {
            hand->thumbstick = stick.currentState;
        }
    }
}

static XrResult apply_pulse(XrSession session, XrAction action, XrPath hand,
                            float amplitude)
{
    XrHapticActionInfo info = {XR_TYPE_HAPTIC_ACTION_INFO};
    info.action = action;
    info.subactionPath = hand;
    if (amplitude <= 0.0f)
    {
        return xrStopHapticFeedback(session, &info);
    }
    XrHapticVibration pulse = {XR_TYPE_HAPTIC_VIBRATION};
    pulse.duration = 85000000;
    pulse.amplitude = amplitude;
    pulse.frequency = XR_FREQUENCY_UNSPECIFIED;
    return xrApplyHapticFeedback(session, &info, (const XrHapticBaseHeader *)&pulse);
}

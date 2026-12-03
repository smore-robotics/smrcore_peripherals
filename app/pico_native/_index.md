> DIR: app/pico_native/
> SRC: AndroidManifest.xml, build.sh, bridge.py, receiver.c, teleop_input.h
> REF: ../../docs/pico-force-haptics.md

- Android NativeActivity and OpenXR session sample headset and both hand poses, Grip, Trigger and thumbsticks, and apply independent haptics. The native listener binds to headset loopback on 18767.
- The host bridge uses ADB forwarding, publishes only new pose frames to the existing localhost Pico WebSocket, and relays per-hand amplitude with 250 ms expiry. Native haptics require focus, fresh tracking, and Grip; loss of the request stream stops 85 ms pulses naturally.
- Probe and simulated-force modes do not open the robot bridge. APKs and keys are local outputs.

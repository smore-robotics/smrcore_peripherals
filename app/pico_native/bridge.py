#!/usr/bin/env python3
"""Relay Pico OpenXR input and right-hand vibration over Wi-Fi ADB."""
import argparse
import json
import math
import socket
import subprocess
import threading
import time

import websocket


def poll_native(port, amplitude, hand="right"):
    with socket.create_connection(("127.0.0.1", port), timeout=0.18) as conn:
        base = 128 if hand == "right" else 1
        conn.sendall(bytes([base + round(100 * amplitude)]))
        with conn.makefile("rb") as stream:
            payload = stream.read(1536)
    packet = json.loads(payload)
    if packet.get("type") != "pico_controller_pose":
        raise ValueError("unexpected native reply")
    return packet


class Feedback:
    def __init__(self):
        self.lock = threading.Lock()
        self.amplitude = {"left": 0.0, "right": 0.0}
        self.received_at = -math.inf

    def receive(self, conn, stop):
        try:
            while not stop.is_set():
                try:
                    msg = json.loads(conn.recv())
                except websocket.WebSocketTimeoutException:
                    continue
                if msg.get("type") == "force_haptics":
                    amplitudes = {"left": float(msg.get("left_amplitude", 0.0)),
                                  "right": float(msg["amplitude"])}
                    with self.lock:
                        self.amplitude = {
                            hand: min(0.7, max(0.0, value)) if math.isfinite(value) else 0.0
                            for hand, value in amplitudes.items()
                        }
                        self.received_at = time.monotonic()
        except (OSError, ValueError, KeyError, TypeError, websocket.WebSocketException):
            stop.set()

    def latest(self, hand):
        with self.lock:
            if time.monotonic() - self.received_at <= 0.25:
                return self.amplitude[hand]
            return 0.0


def relay(native_port, host_url, dual=False):
    conn = websocket.create_connection(host_url, timeout=0.2)
    stop = threading.Event()
    feedback = Feedback()
    worker = threading.Thread(target=feedback.receive, args=(conn, stop), daemon=True)
    worker.start()
    last_sequence = None
    last_haptic_result = {}
    last_reply_at = time.monotonic()
    blackout = False
    hand = "right"
    try:
        print("Native relay connected. Waiting for fresh OpenXR frames.", flush=True)
        while not stop.is_set():
            started_at = time.monotonic()
            try:
                amplitude = 0.0 if blackout else feedback.latest(hand)
                packet = poll_native(native_port, amplitude, hand)
                if dual and "left" not in packet.get("controllers", {}):
                    raise ValueError("Dual input requires Pico Native Teleop 1.1 or newer")
            except OSError:
                blackout = True
                if time.monotonic() - last_reply_at >= 0.4:
                    raise
                continue
            blackout = False
            last_reply_at = time.monotonic()
            sequence = packet["sequence"]
            if last_sequence is None or sequence > last_sequence:
                last_sequence = sequence
                conn.send(json.dumps(packet, separators=(",", ":"), allow_nan=False))
            elif sequence < last_sequence:
                raise ValueError("OpenXR session restarted; restart the relay before reclutching")
            haptic_result = packet.get("haptic_result")
            if haptic_result != last_haptic_result.get(hand):
                print(f"OpenXR {hand} haptic result: {haptic_result}", flush=True)
                last_haptic_result[hand] = haptic_result
            if dual:
                hand = "left" if hand == "right" else "right"
            stop.wait(max(0.0, 0.02 - (time.monotonic() - started_at)))
        raise RuntimeError("Host WebSocket closed")
    finally:
        stop.set()
        for output_hand in (("right", "left") if dual else ("right",)):
            try:
                poll_native(native_port, 0.0, output_hand)
            except (OSError, ValueError):
                pass
        conn.close()
        worker.join(timeout=0.5)


def simulate(port, stage_seconds=5.0, hand="right"):
    """Require a tracked hand and a held Grip throughout the test."""
    start = poll_native(port, 0.0, hand)
    initial = start["controllers"][hand]
    last_pulse_count = start["pulses"]
    if not initial["tracked"] or initial["grip"] <= 0.1:
        raise RuntimeError("Put the native app in focus and hold the selected Grip")
    try:
        for force, amplitude in [(8.75, 0.175), (12.5, 0.35), (20, 0.7)]:
            print(f"Simulated force {force:g} N, amplitude {amplitude:.3f}", flush=True)
            deadline = time.monotonic() + stage_seconds
            while time.monotonic() < deadline:
                packet = poll_native(port, amplitude, hand)
                controller = packet["controllers"][hand]
                if not controller["tracked"] or controller["grip"] <= 0.1:
                    raise RuntimeError("Grip released or tracking lost")
                if packet["haptic_result"] != 0:
                    raise RuntimeError(f"OpenXR haptic error: {packet['haptic_result']}")
                time.sleep(0.05)
            if packet["pulses"] <= last_pulse_count:
                raise RuntimeError("No OpenXR pulse was accepted at this level")
            last_pulse_count = packet["pulses"]
    finally:
        poll_native(port, 0.0, hand)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device", help="ADB serial or IP:port; omit when just one device is connected")
    parser.add_argument("--dual", action="store_true", help="Relay both controllers and haptic channels")
    parser.add_argument("--hand", choices=["left", "right"], default="right", help="Simulated haptic output hand")
    parser.add_argument("--host-port", type=int, default=8765)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--probe", action="store_true", help="Read input with no vibration or robot connection")
    mode.add_argument("--simulate", action="store_true", help="Send three simulated force levels, with no robot connection")
    parser.add_argument("--stage-seconds", type=float, default=5.0,
                        help="Seconds per simulated force level (default 5)")
    args = parser.parse_args()
    if not 0.1 <= args.stage_seconds <= 10.0:
        parser.error("--stage-seconds must be between 0.1 and 10")
    adb = ["adb"]
    if args.device:
        adb.extend(["-s", args.device])
    adb.append("forward")
    local_port = subprocess.check_output(adb + ["tcp:0", "tcp:18767"], text=True).strip()
    try:
        if args.probe:
            print(json.dumps(poll_native(int(local_port), 0.0), indent=2))
        elif args.simulate:
            simulate(int(local_port), args.stage_seconds, args.hand)
        else:
            relay(int(local_port), f"ws://127.0.0.1:{args.host_port}/ws", args.dual)
    except KeyboardInterrupt:
        pass
    finally:
        subprocess.run(adb + ["--remove", "tcp:" + local_port], check=False)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
import argparse
import math
import struct
import sys

STATE = "/tmp/com.amon.hal.state"
FIELDS = struct.Struct("<IIfffIIIIII")
MAGIC = 0x414D4F4E
VERSION = 3


def gain_from_raw(raw):
    return 10.0 ** (((raw - 255.0) * 0.5) / 20.0)


def raw_from_gain(gain):
    if gain <= 0:
        return 0.0
    return 255.0 + 40.0 * math.log10(gain)


def read_state():
    try:
        data = open(STATE, "rb").read()
    except FileNotFoundError:
        return None
    if len(data) < FIELDS.size:
        return None
    values = FIELDS.unpack_from(data)
    if values[0] != MAGIC or values[1] != VERSION:
        return None
    keys = [
        "magic",
        "version",
        "volumeLeft",
        "volumeRight",
        "inputGain",
        "outputMute",
        "inputMute",
        "inputSource",
        "monitor",
        "link",
        "sequence",
    ]
    return dict(zip(keys, values))


def write_state(state):
    state["sequence"] = (state["sequence"] + 1) & 0xFFFFFFFF
    values = [
        state[key]
        for key in [
            "magic",
            "version",
            "volumeLeft",
            "volumeRight",
            "inputGain",
            "outputMute",
            "inputMute",
            "inputSource",
            "monitor",
            "link",
            "sequence",
        ]
    ]
    with open(STATE, "wb") as handle:
        handle.write(FIELDS.pack(*values))


def parse_bool(value):
    return 1 if value.lower() in ("1", "on", "true", "yes") else 0


def main():
    parser = argparse.ArgumentParser(description="AMON shared state helper")
    parser.add_argument("--left", type=float, help="left fader raw value 127..255")
    parser.add_argument("--right", type=float, help="right fader raw value 127..255")
    parser.add_argument("--gain", type=float, help="input gain raw value 0..255")
    parser.add_argument("--source", choices=["line", "mic", "aux"])
    parser.add_argument("--monitor", type=parse_bool)
    parser.add_argument("--imute", type=parse_bool)
    parser.add_argument("--omute", type=parse_bool)
    parser.add_argument("--link", type=parse_bool)
    parser.add_argument("--show", action="store_true")
    args = parser.parse_args()

    state = read_state()
    if state is None:
        state = {
            "magic": MAGIC,
            "version": VERSION,
            "volumeLeft": 1.0,
            "volumeRight": 1.0,
            "inputGain": 1.0,
            "outputMute": 0,
            "inputMute": 0,
            "inputSource": 0,
            "monitor": 0,
            "link": 1,
            "sequence": 0,
        }

    if args.left is not None:
        state["volumeLeft"] = gain_from_raw(max(127.0, min(255.0, args.left)))
    if args.right is not None:
        state["volumeRight"] = gain_from_raw(max(127.0, min(255.0, args.right)))
    if args.gain is not None:
        state["inputGain"] = gain_from_raw(max(0.0, min(255.0, args.gain)))
    if args.source is not None:
        state["inputSource"] = {"line": 0, "mic": 1, "aux": 2}[args.source]
    if args.monitor is not None:
        state["monitor"] = args.monitor
    if args.imute is not None:
        state["inputMute"] = args.imute
    if args.omute is not None:
        state["outputMute"] = args.omute
    if args.link is not None:
        state["link"] = args.link

    if args.show:
        print(state)
        return

    write_state(state)
    print("sequence", state["sequence"])


if __name__ == "__main__":
    sys.exit(main())

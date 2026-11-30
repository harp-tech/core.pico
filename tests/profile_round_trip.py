#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.12"
# dependencies = [
#     "harp",
#     "numpy",
#     "matplotlib",
# ]
# ///
"""Profile the PC -> Harp device -> PC round trip delay.

Each sample is the time from just before a read request is written to the
serial port until its matching reply has been parsed on the PC.

Two modes are available:
  device (default): uses harp.serial.open_device() and Device.read(). This is
      the latency an application using the harp library sees, including the
      library's reader thread hand-off.
  raw: writes the request frame with pyserial and parses the reply inline with
      harp's HarpFramer. This removes the library's threading overhead to better
      isolate USB transport + firmware latency.

Examples:
  ./profile_round_trip.py /dev/ttyACM0
  ./profile_round_trip.py COM3 -n 20000 --mode raw --register DeviceName
  ./profile_round_trip.py /dev/ttyACM0 --interval 0.001 --csv rtt.csv --plot
"""

import argparse
import sys
from time import perf_counter_ns, sleep

import numpy as np
from harp.device import core
from harp.device.client import HarpFramer
from harp.protocol import MessageType
from harp.serial import open_device

REGISTERS = {cls.__name__: cls for cls in core.REGISTER_MAP.values()}


def profile_device(port, register, count, warmup, interval):
    """Time Device.read() calls through the harp library."""
    rtt_ns = np.zeros(count, dtype=np.int64)
    with open_device(port=port) as device:
        for _ in range(warmup):
            device.read(register)
        for i in range(count):
            start = perf_counter_ns()
            device.read(register)
            rtt_ns[i] = perf_counter_ns() - start
            if interval:
                sleep(interval)
    return rtt_ns


def profile_raw(port, register, count, warmup, interval, timeout=1.0):
    """Time request/reply pairs with pyserial + HarpFramer (no reader thread)."""
    import serial

    frame = register.format(message_type=MessageType.Read)
    framer = HarpFramer()
    rtt_ns = np.zeros(count, dtype=np.int64)
    timeout_ns = int(timeout * 1e9)

    def round_trip(ser):
        start = perf_counter_ns()
        ser.write(frame)
        while True:
            chunk = ser.read(ser.in_waiting or 1)
            if chunk:
                framer.feed(chunk)
                while (msg := framer.next_frame()) is not None:
                    # Skip unrelated traffic (i.e: heartbeat events).
                    if (msg.address == register.address
                            and msg.message_type == MessageType.Read):
                        if msg.has_error:
                            raise RuntimeError(
                                f"Device replied with an error reading {register.__name__}.")
                        return perf_counter_ns() - start
            if perf_counter_ns() - start > timeout_ns:
                raise TimeoutError(f"No reply within {timeout}s.")

    with serial.Serial(port, timeout=timeout) as ser:
        ser.dtr = True
        sleep(0.1)
        ser.reset_input_buffer()
        for _ in range(warmup):
            round_trip(ser)
        for i in range(count):
            rtt_ns[i] = round_trip(ser)
            if interval:
                sleep(interval)
        ser.dtr = False
    return rtt_ns


def print_summary(rtt_us, threshold_us):
    pcts = [50, 90, 99, 99.9]
    print(f"Samples:  {len(rtt_us)}")
    print(f"min:      {rtt_us.min():10.1f} us")
    print(f"mean:     {rtt_us.mean():10.1f} us")
    print(f"std dev:  {rtt_us.std():10.1f} us")
    for p, v in zip(pcts, np.percentile(rtt_us, pcts)):
        print(f"p{p:<7}: {v:10.1f} us")
    print(f"max:      {rtt_us.max():10.1f} us (sample {int(rtt_us.argmax())})")
    slow = np.flatnonzero(rtt_us > threshold_us)
    print(f"Samples > {threshold_us:g} us: {len(slow)} "
          f"({100 * len(slow) / len(rtt_us):.3f}%)")
    if len(slow):
        print(f"  first indices: {slow[:20].tolist()}")


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port", help='Serial port, i.e: "/dev/ttyACM0" or "COM3".')
    parser.add_argument("-n", "--count", type=int, default=10000,
                        help="Number of timed round trips (default: 10000).")
    parser.add_argument("--warmup", type=int, default=100,
                        help="Untimed round trips before profiling (default: 100).")
    parser.add_argument("--mode", choices=["device", "raw"], default="device",
                        help="Measurement path (default: device).")
    parser.add_argument("--register", choices=sorted(REGISTERS), default="WhoAmI",
                        help="Core register to read (default: WhoAmI).")
    parser.add_argument("--interval", type=float, default=0.0,
                        help="Delay in seconds between requests (default: 0).")
    parser.add_argument("--threshold", type=float, default=3000.0,
                        help="Report samples slower than this many us (default: 3000).")
    parser.add_argument("--csv", help="Save per-sample round trip times [us] to this file.")
    parser.add_argument("--plot", action="store_true", help="Show a histogram and time series.")
    args = parser.parse_args()

    register = REGISTERS[args.register]
    print(f"Profiling {args.count} round trips reading {args.register} "
          f"(address {register.address}) on {args.port} in '{args.mode}' mode...")
    profile = profile_device if args.mode == "device" else profile_raw
    try:
        rtt_ns = profile(args.port, register, args.count, args.warmup, args.interval)
    except KeyboardInterrupt:
        sys.exit("Interrupted.")
    rtt_us = rtt_ns / 1e3

    print_summary(rtt_us, args.threshold)
    if args.csv:
        np.savetxt(args.csv, rtt_us, fmt="%.3f", header="round_trip_us", comments="")
        print(f"Saved samples to {args.csv}")
    if args.plot:
        from matplotlib import pyplot as plt
        fig, (ax_hist, ax_time) = plt.subplots(1, 2, figsize=(12, 4))
        ax_hist.hist(rtt_us, bins="auto")
        ax_hist.set_xlabel("round trip [us]")
        ax_hist.set_ylabel("count")
        ax_hist.set_yscale("log")
        ax_time.plot(rtt_us, ".", markersize=2)
        ax_time.set_xlabel("sample")
        ax_time.set_ylabel("round trip [us]")
        fig.suptitle(f"{args.register} read round trip ({args.mode} mode)")
        fig.tight_layout()
        plt.show()


if __name__ == "__main__":
    main()

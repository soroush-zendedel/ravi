#!/usr/bin/env python3
"""Convert test-afsun CPU_SAMPLE and PRODUCER_TRACE lines to a compact CSV."""

import argparse
import csv
import json
from pathlib import Path


def load_trace(path):
    events = []
    samples = []
    result = None
    with path.open() as source:
        for line in source:
            if line.startswith("PRODUCER_TRACE "):
                events.append(json.loads(line[len("PRODUCER_TRACE "):]))
            elif line.startswith("CPU_SAMPLE "):
                samples.append(json.loads(line[len("CPU_SAMPLE "):]))
            elif line.startswith("PROCESS_RESULT "):
                result = json.loads(line[len("PROCESS_RESULT "):])
    if not result:
        raise SystemExit("input has no PROCESS_RESULT record")
    events.sort(key=lambda row: row["monotonic_ns"])
    samples.sort(key=lambda row: row["monotonic_ns"])
    return events, samples, result


def sample_phase(event):
    name = event["event"]
    if name == "decode_begin":
        return "prefill_compute" if not event["prefill_done"] else "token_decode"
    if name == "decode_end":
        return "between_tokens"
    if name == "prefill_begin":
        return "prefill"
    if name == "prefill_end":
        return "generation_setup"
    if name in {"generation_begin", "sample_begin"}:
        return "sampling"
    if name == "sample_end":
        return "post_sample"
    if name in {"chunk_submitted", "chunk_accepted"}:
        return "delivery_wait"
    if name == "chunk_completed":
        return "between_outputs"
    if name == "producer_paused_boundary":
        return "paused"
    if name == "resume_observed":
        return "resumed"
    if name == "generation_end":
        return "generation_finished"
    if name == "producer_finished":
        return "finished"
    return "producer_control"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="test-afsun --producer-cpu-signature output")
    parser.add_argument("output", type=Path, help="CSV destination")
    parser.add_argument("--period-ms", type=float, default=25,
                        help="retain at most one thread sample per period (default: 25 ms)")
    args = parser.parse_args()

    events, samples, result = load_trace(args.input)
    pid = result["pid"]
    first = next(row["monotonic_ns"] for row in events if row["event"] == "prefill_begin")
    last = next(row["monotonic_ns"] for row in reversed(events) if row["event"] == "producer_finished")
    rows = []
    phase = "startup"
    token_index = 0
    prefill_token_index = 0
    event_index = 0
    previous_sample = {}

    for sample in samples:
        timestamp = sample["monotonic_ns"]
        while event_index < len(events) and events[event_index]["monotonic_ns"] <= timestamp:
            phase = sample_phase(events[event_index])
            token_index = events[event_index]["generated_tokens"]
            prefill_token_index = events[event_index]["prefill_tokens"]
            event_index += 1
        if sample["pid"] != pid or not first <= timestamp <= last:
            continue
        tid = sample["tid"]
        if timestamp - previous_sample.get(tid, 0) < args.period_ms * 1_000_000:
            continue
        previous_sample[tid] = timestamp
        rows.append({
            "monotonic_ns": timestamp,
            "phase": phase,
            "token_index": token_index,
            "prefill_token_index": prefill_token_index if phase.startswith("prefill") else "",
            "thread_id": tid,
            "logical_cpu": sample["last_cpu"],
            "record_kind": "cpu_sample",
            "event": "",
            "user_ticks": sample["utime_ticks"],
            "system_ticks": sample["stime_ticks"],
            "allowed_cpus_at_sample": sample["allowed_cpus"].strip(),
        })

    for event in events:
        if not first <= event["monotonic_ns"] <= last:
            continue
        name = event["event"]
        if name in {"decode_begin", "decode_end"}:
            kind = "computation_start" if name == "decode_begin" else "computation_end"
        elif name in {"sample_begin", "sample_end"}:
            kind = "sampling_start" if name == "sample_begin" else "sampling_end"
        elif name == "producer_paused_boundary":
            kind = "paused_start"
        elif name == "resume_observed":
            kind = "paused_end"
        elif name == "chunk_accepted":
            kind = "ack_wait_start"
        elif name == "chunk_completed":
            kind = "ack_wait_end"
        else:
            kind = "event"
        rows.append({
            "monotonic_ns": event["monotonic_ns"],
            "phase": sample_phase(event),
            "token_index": event["generated_tokens"],
            "prefill_token_index": event["prefill_tokens"] if sample_phase(event).startswith("prefill") else "",
            # Producer events are emitted synchronously by Ravi's main thread.
            "thread_id": pid,
            "logical_cpu": "",
            "record_kind": kind,
            "event": name,
            "user_ticks": "",
            "system_ticks": "",
            "allowed_cpus_at_sample": "",
        })

    rows.sort(key=lambda row: row["monotonic_ns"])
    fields = ["monotonic_ns", "phase", "token_index", "prefill_token_index", "thread_id", "logical_cpu",
              "record_kind", "event", "user_ticks", "system_ticks", "allowed_cpus_at_sample"]
    with args.output.open("w", newline="") as destination:
        writer = csv.DictWriter(destination, fieldnames=fields, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print(f"wrote {len(rows)} trace rows to {args.output}")


if __name__ == "__main__":
    main()

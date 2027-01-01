"""Opt-in terminal regression using the owner's local Qwen2.5-0.5B GGUF."""
import json
import os
import pty
import re
import signal
import subprocess
import sys
import tempfile
import termios
import time
from contextlib import contextmanager
from pathlib import Path

binary, model = sys.argv[1:]
assert Path(model).is_file()
prompt = "List four colors as a comma-separated list."


@contextmanager
def session(*options, manual=True, limit=12, temp="0", simple=True, multi=False):
    args = [binary, "--offline", "-m", model, "-p", prompt, "-t", "2", "-tb", "2",
            "--compute-policy", "human", "-c", "1024", "-v",
            "--seed", "42", "--temp", temp, "-n", str(limit)]
    if simple:
        args += ["--simple-io"]
    if not multi:
        args += ["--single-turn"]
    if manual:
        args += ["--generation-mode", "manual"]
    master, slave = pty.openpty()
    saved_mode = termios.tcgetattr(slave)
    with tempfile.TemporaryFile() as log, tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as result:
        fd = result.fileno()
        proc = subprocess.Popen(args + list(options), stdin=slave, stdout=out, stderr=log,
                                start_new_session=True, pass_fds=(fd,), env=dict(os.environ, RAVI_TUI_RESULT_FD=str(fd)))
        os.close(slave)

        def read(file=log):
            return os.pread(file.fileno(), os.fstat(file.fileno()).st_size, 0)

        def ids():
            return [int(i) for i in re.findall(rb"next token:\s+(\d+)", read())]

        cursor = 0

        def wait(marker):
            nonlocal cursor
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                data = read()
                pos = data.find(marker, cursor)
                if pos >= 0:
                    cursor = pos + len(marker)
                    return
                if proc.poll() is not None:
                    break
                time.sleep(0.01)
            raise AssertionError((marker, read()[-1000:]))

        def ready(count):
            wait(f"generated tokens: {count} | waiting for step".encode())

        def send(data):
            os.write(master, data)

        def finish():
            assert proc.wait(timeout=10) == 0, read()[-1000:]
            assert termios.tcgetattr(master) == saved_mode
            info = json.loads(read(result))
            assert b"Manual |" not in read(out)
            if manual:
                assert info["generation_mode"] == "manual" and info["has_generated_tokens"]
            else:
                assert "generation_mode" not in info
            return info

        try:
            yield proc, ready, send, wait, ids, finish, read, out
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            os.close(master)


def ticks(proc):
    fields = Path(f"/proc/{proc.pid}/stat").read_text().rsplit(")", 1)[1].split()
    return int(fields[11]) + int(fields[12])


for temperature in ("0", "0.7"):
    with session(temp=temperature, manual=False) as (_, _, _, _, ids, finish, _, _):
        reason = finish()["reason"]
        assert reason in ("generation_token_limit", "generation_end")
        baseline = ids()
        assert 1 < len(baseline) <= 12
    with session(temp=temperature) as (proc, ready, send, wait, ids, finish, read, _):
        wait(b"Manual generation |")
        send(b"   ")  # before prefill finishes
        wait(b"step discarded")
        ready(0)
        for count in range(len(baseline)):
            if count in (0, 1) and temperature == "0":
                time.sleep(0.1)  # allow log flushing
                before = ticks(proc)
                time.sleep(1)
                used = ticks(proc) - before
                print(f"hold at {count}: {used} CPU ticks in 1 s")
                assert used < os.sysconf("SC_CLK_TCK") / 4
                assert len(ids()) == count and read().count(b"slot decode token") == count
            send(b"    " if count == 0 else b"\n")
            if count == 0:
                wait(b"step discarded")
            if count + 1 < len(baseline):
                ready(count + 1)
        result = finish()
        assert result["reason"] == reason and result["permits_consumed"] == len(baseline)
        assert result["generated_tokens"] == len(baseline) - int(reason == "generation_end")
        assert ids() == baseline and read().count(b"slot decode token") == len(baseline) - 1
        print(f"matched temp={temperature}", baseline)

# Three non-EOG pieces form one scalar on this vocabulary. Grammar also
# exercises rejection/resampling within the same authorized decision.
with session("--grammar", 'root ::= "🪷"') as (_, ready, send, _, ids, finish, read, out):
    for count in range(4):
        ready(count)
        if count < 3:
            assert "🪷".encode() not in read(out)
        send(b" ")
    result = finish()
    assert read(out).decode().count("🪷") == 1
    assert result["reason"] == "generation_end" and result["generated_tokens"] == 3
    assert result["permits_consumed"] == len(ids()) == 4 and read().count(b"slot decode token") == 3

with session("--hesitation", "pause", "--hesitation-tolerance", "0", limit=1) as (
        _, ready, send, wait, ids, finish, read, _):
    wait(b"waiting for tolerance")
    send(b" p")
    wait(b"operator paused + waiting for tolerance")
    send(b"+" * 20 + b" ")
    wait(b"operator paused | uncertainty")
    send(b"p ")
    ready(0)
    send(b"-" * 20 + b" ")
    wait(b"waiting for tolerance")
    send(b"+" * 20)
    ready(0)
    assert not ids()
    send(b"\n")
    result = finish()
    assert result["hesitation_scored"] == result["generated_tokens"] == result["permits_consumed"] == 1
    assert result["reason"] == "generation_token_limit" and b"slot decode token" not in read()

for key in (b"q", None):
    with session(simple=key is not None) as (proc, ready, send, wait, ids, finish, _, _):
        ready(0)
        send(b" p ")
        wait(b"operator paused")
        start = time.monotonic()
        if key:
            send(key)
        else:
            proc.send_signal(signal.SIGINT)
        result = finish()
        assert time.monotonic() - start < 2
        assert result["reason"] == "user_cancellation" and result["permits_consumed"] == 0 and not ids()

with session(limit=0) as (_, _, _, _, ids, finish, read, _):
    result = finish()
    assert result["reason"] == "generation_token_limit" and not ids() and b"waiting for step" not in read()

# The local Qwen template uses 38 positions for the unextended prompt.
with session("-c", "256", "-p", prompt + " word" * 217, limit=-2) as (_, ready, send, _, _, finish, read, _):
    ready(0)
    send(b" ")
    result = finish()
    assert result["reason"] == "context_limit" and result["generated_tokens"] == 1
    assert b"slot decode token" not in read()

with session() as (_, ready, send, _, ids, finish, _, _):
    ready(0)
    send(b" ")
    ready(1)
    send(b"q")
    result = finish()
    assert result["reason"] == "user_cancellation"
    assert result["generated_tokens"] == result["permits_consumed"] == len(ids()) == 1

with session("--logit-bias", "151645+100") as (_, ready, send, _, ids, finish, read, _):
    ready(0)
    send(b" ")
    result = finish()
    assert ids() == [151645] and result["generated_tokens"] == 0 and result["permits_consumed"] == 1
    assert result["reason"] == "generation_end" and b"slot decode token" not in read()

with session("--hesitation", "stop", "--hesitation-tolerance", "0") as (_, _, _, _, ids, finish, read, _):
    result = finish()
    assert result["reason"] == "token_uncertainty_limit" and result["permits_consumed"] == 0
    assert not ids() and b"waiting for step" not in read()

with session(limit=1, multi=True) as (_, ready, send, wait, ids, finish, read, out):
    ready(0)
    send(b"   ")
    wait(b"steps consumed: 1")
    deadline = time.monotonic() + 5
    while not read(out).endswith(b"> "):
        assert time.monotonic() < deadline
        time.sleep(0.02)
    send(b"Continue.\n")
    ready(0)
    send(b"q")
    result = finish()
    assert len(ids()) == 1 and result["generated_tokens"] == result["permits_consumed"] == 0

with session("--hesitation", "pause", "--hesitation-tolerance", "0", manual=False, limit=1) as (
        _, _, send, wait, ids, finish, _, _):
    wait(b"Pause reason: token uncertainty")
    send(b"+" * 20 + b"\n")
    assert finish()["reason"] == "generation_token_limit" and len(ids()) == 1

print("Manual terminal checks passed")

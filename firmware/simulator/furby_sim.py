"""Starts the simulator and talks to it. Shared by the tests and `serve.py`."""

import json
import pathlib
import queue
import subprocess
import threading
import time

FIRMWARE = pathlib.Path(__file__).resolve().parent.parent
PROGRAM = FIRMWARE / ".pio/build/simulator/program"
SETTINGS = FIRMWARE / "simulator/settings.json"
POSES = (
    "home",
    "eyes_open",
    "eyes_closed",
    "mouth_open",
    "mouth_closed",
    "ears_up",
    "ears_down",
    "lean_forward",
    "lean_back",
    "sleep",
)


class FurbySim:
    """One running simulator. Everything it reports is kept in `lines`."""

    def __init__(self, settings=SETTINGS):
        self.process = subprocess.Popen(
            [PROGRAM, settings], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True
        )
        self.lines = []
        self.answers = queue.Queue()
        self._changed = threading.Condition()
        self._web = threading.Lock()
        threading.Thread(target=self._read, daemon=True).start()
        self.port = self.wait(lambda line: line.get("port"))["port"]

    def _read(self):
        for text in self.process.stdout:
            line = json.loads(text)
            if "status" in line:
                self.answers.put(line)
                continue
            with self._changed:
                self.lines.append(line)
                self._changed.notify_all()

    def send(self, **line):
        """Pass one command to the simulator."""
        self.process.stdin.write(json.dumps(line) + "\n")
        self.process.stdin.flush()

    def web(self, method, path, body=None):
        """Make one call to the web interface; returns the status and the parsed answer."""
        text = "" if body is None else body if isinstance(body, str) else json.dumps(body)
        with self._web:
            self.send(web=f"{method} {path}", body=text)
            answer = self.answers.get(timeout=5)
        return answer["status"], json.loads(answer["body"])

    def command(self, control, payload):
        """Do what Home Assistant does when one of the entities is used."""
        text = payload if isinstance(payload, str) else json.dumps(payload)
        self.send(mqtt=f"furby/d03n3rfurby/set/{control}", payload=text)

    def press(self, which, seconds=0.1):
        """Press one of the switches for a while."""
        self.send(input=which, value=True)
        time.sleep(seconds)
        self.send(input=which, value=False)

    def set_clock(self, hour):
        """Change the time of day and wait until that has been noticed."""
        self.send(clock=hour * 60)
        time.sleep(0.05)

    def mark(self):
        """Remember this moment, for `wait(..., since=mark)`."""
        return len(self.lines)

    def wait(self, matches, timeout=5.0, since=0):
        """Return the first line after `since` that matches; fail when there is none in time."""
        deadline = time.monotonic() + timeout
        with self._changed:
            while True:
                for line in self.lines[since:]:
                    if matches(line):
                        return line
                since = len(self.lines)
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise AssertionError(f"not seen within {timeout} s")
                self._changed.wait(remaining)

    def event(self, name, timeout=5.0, since=0, **expected):
        """Wait for an MQTT event with the given members."""

        def matches(line):
            if line.get("mqtt") != f"furby/d03n3rfurby/event/{name}":
                return False
            payload = json.loads(line["payload"])
            return all(payload.get(key) == value for key, value in expected.items())

        return json.loads(self.wait(matches, timeout, since)["payload"])

    def state(self):
        """Return the current state as Home Assistant sees it."""
        return self.web("GET", "/api/status")[1]["state"]

    def calibrate(self):
        """Give every pose a position and wait until the shaft has been homed."""
        poses = {pose: 20 + 35 * index for index, pose in enumerate(POSES)}
        assert self.web("PUT", "/api/poses", poses)[0] == 200
        deadline = time.monotonic() + 10
        while True:
            motion = self.web("GET", "/api/status")[1]["motion"]
            if motion["homed"] and motion["state"] == "idle":
                return poses
            assert time.monotonic() < deadline, "homing takes too long"
            time.sleep(0.05)

    def close(self):
        """End the simulator; it must do so cleanly."""
        self.process.stdin.close()
        return self.process.wait(timeout=5)

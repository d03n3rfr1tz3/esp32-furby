"""Fixtures: a simulated Furby, and Home Assistant's side of a voice connection."""

import array
import asyncio
import contextlib
import math
import pathlib
import sys

import pytest
from wyoming.asr import Transcribe, Transcript
from wyoming.audio import AudioChunk, AudioStart, AudioStop
from wyoming.client import AsyncTcpClient
from wyoming.error import Error
from wyoming.info import Describe
from wyoming.ping import Ping
from wyoming.pipeline import RunPipeline
from wyoming.satellite import RunSatellite
from wyoming.snd import Played
from wyoming.vad import VoiceStarted, VoiceStopped

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))

from furby_sim import PROGRAM, FurbySim

TTS_RATE = 22050
CHUNK = 1024


@pytest.fixture
def furby():
    """A simulated Furby with calibrated poses."""
    if not PROGRAM.exists():
        pytest.exit("build it first: pio run --project-dir firmware -e simulator", 2)
    sim = FurbySim()
    sim.poses = sim.calibrate()
    yield sim
    assert sim.close() == 0


def tone(seconds, rate=TTS_RATE):
    """Audible 16-bit mono audio."""
    samples = (int(12000 * math.sin(i * 0.12)) for i in range(int(seconds * rate)))
    return array.array("h", samples).tobytes()


class HomeAssistant:
    """Behaves like the Wyoming integration's `assist_satellite.py`.

    One reader task handles whatever the satellite sends. A pipeline run consumes the audio that
    arrives while it is active; the test decides what the run leads to.
    """

    def __init__(self, port):
        self.client = AsyncTcpClient("127.0.0.1", port)
        self.runs = asyncio.Queue()
        self.received = []
        self.audio = bytearray()
        self.running = False
        self.stopped = asyncio.Event()
        self.played = asyncio.Event()
        self.gone = asyncio.Event()
        self._tasks = []

    async def __aenter__(self):
        await self.client.connect()
        await self.send(RunSatellite())
        await self.send(Describe())
        self._tasks = [asyncio.create_task(self._read()), asyncio.create_task(self._ping())]
        return self

    async def __aexit__(self, *_):
        for task in self._tasks:
            task.cancel()
        with contextlib.suppress(ConnectionError):
            await self.client.disconnect()

    async def send(self, message):
        """Send one message."""
        await self.client.write_event(message.event())

    async def _read(self):
        # The real one gives up after hearing nothing for five seconds.
        while event := await asyncio.wait_for(self.client.read_event(), 5):
            self.received.append(event)
            if RunPipeline.is_type(event.type):
                self.running = True
                self.stopped.clear()
                self.audio.clear()
                self.runs.put_nowait(RunPipeline.from_event(event))
            elif AudioChunk.is_type(event.type) and self.running:
                chunk = AudioChunk.from_event(event)
                assert (chunk.rate, chunk.width, chunk.channels) == (16000, 2, 1)
                self.audio += chunk.audio
            elif AudioStop.is_type(event.type) and self.running:
                self.stopped.set()
            elif Played.is_type(event.type):
                self.played.set()
        self.gone.set()

    async def _ping(self):
        while True:
            await self.send(Ping())
            await asyncio.sleep(2)

    async def next_run(self, stage, timeout=3):
        """Wait for a request for a pipeline run starting at `stage`."""
        while True:
            run = await asyncio.wait_for(self.runs.get(), timeout)
            if run.start_stage == stage:
                return run

    async def hear(self, seconds):
        """Wait until that much audio has arrived in this run."""
        async with asyncio.timeout(seconds + 3):
            while len(self.audio) < seconds * 32000:
                await asyncio.sleep(0.01)

    async def understand(self, text="hello"):
        """Go through speech recognition."""
        await self.send(Transcribe(language="de"))
        await self.hear(0.2)
        await self.send(VoiceStarted(timestamp=0))
        await self.hear(0.4)
        await self.send(VoiceStopped(timestamp=400))
        await self.send(Transcript(text=text))

    async def speak(self, seconds, stop=True):
        """Stream speech, as fast as the satellite takes it."""
        self.running = False
        self.played.clear()
        await self.send(AudioStart(rate=TTS_RATE, width=2, channels=1, timestamp=0))
        audio = tone(seconds)
        for at in range(0, len(audio), CHUNK):
            await self.send(
                AudioChunk(rate=TTS_RATE, width=2, channels=1, audio=audio[at : at + CHUNK])
            )
        if stop:
            await self.send(AudioStop())

    async def announce(self, seconds):
        """Do what `assist_satellite.announce` does; True if the end was reported in time."""
        await self.speak(seconds)
        try:
            await asyncio.wait_for(self.played.wait(), seconds + 0.5)
        except TimeoutError:
            return False
        return True

    async def fail(self, code):
        """End the run with an error."""
        self.running = False
        await self.send(Error(text="failed", code=code))


@pytest.fixture
def connect(furby):
    """Connect to the simulated Furby as Home Assistant does."""
    return lambda: HomeAssistant(furby.port)

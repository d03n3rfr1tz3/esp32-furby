"""Loads the package into a real Home Assistant core; only the Furby itself is made up."""

import asyncio
import json
import pathlib
from unittest.mock import AsyncMock

import pytest
from homeassistant.exceptions import HomeAssistantError
from homeassistant.setup import async_setup_component
from homeassistant.util.yaml import load_yaml

ROOT = pathlib.Path(__file__).resolve().parent.parent
MODE = "select.d03n3rfurby_mode"
PIPELINE = "select.d03n3rfurby_assistant"
SATELLITE = "assist_satellite.d03n3rfurby"
HISTORY = "sensor.furby_phrase_history"
PIPELINES = ["preferred", "Furby cute", "Furby evil"]


class Furby:
    """The entities of the device, and a satellite that is as picky as the real one."""

    def __init__(self, hass, mqtt):
        self.hass = hass
        self.mqtt = mqtt
        self.said = []  # (text, pipeline)
        self.voice_changes = 0
        self.speaking_time = 0
        self.playing = None
        hass.states.async_set(MODE, "normal")
        hass.states.async_set(PIPELINE, "preferred", {"options": PIPELINES})
        hass.states.async_set(SATELLITE, "idle")
        hass.services.async_register("assist_satellite", "announce", self._announce)
        hass.services.async_register("select", "select_option", self._select)
        mqtt.async_publish = AsyncMock(side_effect=self._published)

    async def _select(self, call):
        entity = call.data["entity_id"]
        assert entity in (PIPELINE, [PIPELINE])
        self.hass.states.async_set(PIPELINE, call.data["option"], {"options": PIPELINES})

    async def _announce(self, call):
        if self.playing is not None:
            raise HomeAssistantError("satellite is busy")
        self.playing = asyncio.Event()
        self.hass.states.async_set(SATELLITE, "responding")
        self.said.append((call.data["message"], self.hass.states.get(PIPELINE).state))
        try:
            async with asyncio.timeout(self.speaking_time):
                await self.playing.wait()
        except TimeoutError:
            pass
        self.playing = None
        self.hass.states.async_set(SATELLITE, "idle")

    def _published(self, topic, payload, *_args, **_options):
        if topic == "furby/d03n3rfurby/set/voice_changed":
            self.voice_changes += 1
            return
        assert topic == "furby/d03n3rfurby/set/speak_hint"
        if json.loads(payload)["priority"] == "alarm" and self.playing is not None:
            self.playing.set()

    @property
    def texts(self):
        """What was said, without the voice."""
        return [text for text, _ in self.said]

    @property
    def hints(self):
        """The hints sent ahead of the announcements."""
        calls = [call.args for call in self.mqtt.async_publish.call_args_list]
        return [json.loads(args[1]) for args in calls if args[0].endswith("/speak_hint")]

    async def call(self, script, **data):
        """Run one of the scripts without waiting for the speech to end."""
        await self.hass.services.async_call(
            "script", "turn_on", {"entity_id": f"script.{script}", "variables": data}, blocking=True
        )
        await asyncio.sleep(0.02)

    def let_time_pass(self, seconds):
        """Move everything that was said into the past."""
        history = self.hass.states.get(HISTORY).attributes["history"]
        aged = {event: {**entry, "at": entry["at"] - seconds} for event, entry in history.items()}
        self.hass.states.async_set(HISTORY, "", {"history": aged})

    async def silence(self, timeout=5):
        """Wait until everything has been said."""
        async with asyncio.timeout(timeout):
            while any(
                self.hass.states.get(f"script.furby_{name}").state == "on"
                for name in ("phrase", "speak", "alarm")
            ):
                await asyncio.sleep(0.01)


@pytest.fixture
def expected_lingering_timers():
    """The MQTT integration leaves its housekeeping timer behind."""
    return True


@pytest.fixture
def package():
    """The content of the package."""
    return load_yaml(ROOT / "packages/furby.yaml")


@pytest.fixture
async def furby(hass, mqtt_mock, package):
    """Home Assistant with the package loaded."""
    device = Furby(hass, mqtt_mock)
    for domain, config in package.items():
        assert await async_setup_component(hass, domain, {domain: config})
    await hass.async_block_till_done()
    yield device
    if device.playing is not None:
        device.playing.set()
    await device.silence()

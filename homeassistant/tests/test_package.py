"""The phrase logic of F-60 and the speak interface of F-61."""

import asyncio
import json
import os
import re
import shutil
import time

import pytest
from conftest import MODE, PIPELINE, ROOT, SATELLITE
from homeassistant.setup import async_setup_component
from pytest_homeassistant_custom_component.common import (
    async_fire_mqtt_message,
    async_mock_service,
)

FSD = ROOT.parent / "docs/FSD.md"


def catalogue(package):
    """All lines by key."""
    return package["script"]["furby_phrase"]["variables"]["catalogue"]


def test_catalogue_matches_the_specification(package):
    appendix = FSD.read_text(encoding="utf-8").split("## Appendix C")[1].split("## Glossary")[0]
    specified = dict(re.findall(r"^\| `([^`]+)` \| (.+?) \|$", appendix, re.MULTILINE))
    assert len(specified) == 52
    assert catalogue(package) == specified


async def test_every_line_can_be_said(furby, package):
    lines = catalogue(package)
    for key, text in lines.items():
        await furby.call("furby_phrase", phrase=key, serious=False)
        await furby.silence()
        base = key.split("-Variant-")[0]
        allowed = [t for k, t in lines.items() if k == key or k.startswith(f"{base}-Variant-")]
        assert furby.texts[-1] in allowed, key
        assert text in allowed


async def test_repetition_escalates(furby):
    await furby.call("furby_phrase", phrase="DoorBell")
    await furby.silence()
    await furby.call("furby_phrase", phrase="DoorBell")
    await furby.silence()
    furby.let_time_pass(601)
    await furby.call("furby_phrase", phrase="DoorBell")
    await furby.silence()
    calm = "Mach doch mal einer die Tür auf!"
    assert furby.texts == [calm, "Alter, ist da jemand auf der Klingel eingeschlafen?", calm]


async def test_escalation_can_be_forced_and_forbidden(furby):
    await furby.call("furby_phrase", phrase="AirHumidity", serious=True)
    await furby.silence()
    await furby.call("furby_phrase", phrase="AirHumidity", serious=False)
    await furby.silence()
    assert furby.texts == ["Ich schick dich gleich in die Wüste?", "Heul doch!"]


async def test_variants_never_repeat_in_a_row(furby):
    for _ in range(20):
        await furby.call("furby_phrase", phrase="PaxCount", serious=False)
        await furby.silence()
    assert len(set(furby.texts)) == 4
    assert all(a != b for a, b in zip(furby.texts, furby.texts[1:], strict=False))


async def test_group_of_variants_without_a_line_of_its_own(furby, package):
    await furby.call("furby_phrase", phrase="RetroPie")
    await furby.silence()
    assert furby.texts[0] in [
        text for key, text in catalogue(package).items() if key.startswith("RetroPie-Variant-")
    ]


async def test_unknown_phrase_says_nothing(furby):
    await furby.call("furby_phrase", phrase="NoSuchThing")
    await furby.silence()
    assert furby.hass.states.get("script.furby_phrase").attributes["last_triggered"]
    assert furby.texts == []


async def test_furby_asks_for_its_own_phrases(furby):
    furby.hass.states.async_set(MODE, "evil")
    async_fire_mqtt_message(
        furby.hass,
        "furby/d03n3rfurby/event/phrase_requested",
        json.dumps({"phrase": "Mode", "mode": "evil"}),
    )
    await furby.hass.async_block_till_done()
    await furby.silence()
    assert furby.said == [("Zerstörungsmodus, aktiviert!", "Furby evil")]


async def test_voice_follows_the_mode(furby):
    for mode, voice in (("cute", "Furby cute"), ("evil", "Furby evil"), ("normal", "preferred")):
        furby.hass.states.async_set(MODE, mode)
        await furby.call("furby_speak", message="Hallo")
        await furby.silence()
        assert furby.said[-1] == ("Hallo", voice)


@pytest.mark.parametrize("script", ["furby_speak", "furby_alarm"])
async def test_borrowed_voice_is_given_back(furby, script):
    await furby.call(script, message="Hallo", mode="evil")
    await furby.silence()
    await asyncio.sleep(0.05)
    assert furby.said == [("Hallo", "Furby evil")]
    assert furby.hass.states.get(PIPELINE).state == "preferred"
    assert furby.voice_changes == 2


async def test_phrases_queue(furby):
    furby.speaking_time = 0.2
    for phrase in ("WashBell", "DishBell", "PrinterBell"):
        await furby.call("furby_phrase", phrase=phrase)
    await furby.silence()
    assert len(furby.said) == 3


async def test_alarm_interrupts_and_goes_first(furby):
    furby.speaking_time = 3
    await furby.call("furby_phrase", phrase="WashBell")
    await furby.call("furby_phrase", phrase="DishBell")
    assert len(furby.said) == 1
    started = time.monotonic()
    furby.speaking_time = 0.2
    await furby.call("furby_phrase", phrase="FireAlarm")
    await furby.silence()
    assert time.monotonic() - started < 2
    assert [text.split()[0] for text in furby.texts] == ["Die", "FEUER,", "Hey,"]
    alarm = next(hint for hint in furby.hints if hint["priority"] == "alarm")
    assert alarm["animation"] == "startle"


async def test_alarm_insists_while_the_satellite_is_busy(furby):
    announce = furby._announce
    refusals = 3

    async def stubborn(call):
        nonlocal refusals
        if refusals > 0:
            refusals -= 1
            raise RuntimeError("busy")
        await announce(call)

    furby.hass.services.async_register("assist_satellite", "announce", stubborn)
    await furby.call("furby_phrase", phrase="WaterAlarm")
    await furby.silence()
    assert len(furby.said) == 1


@pytest.mark.parametrize("state", ["unavailable", "listening", "processing", "responding"])
async def test_waits_for_connection_and_conversations(furby, state):
    furby.hass.states.async_set(SATELLITE, state)
    await furby.call("furby_speak", message="Hallo", animation="nod")
    assert furby.said == []
    furby.hass.states.async_set(SATELLITE, "idle")
    await furby.silence()
    assert furby.texts == ["Hallo"]
    assert furby.hints[-1] == {"priority": "normal", "animation": "nod"}


async def test_blueprint(hass):
    phrase = async_mock_service(hass, "script", "furby_phrase")
    source = ROOT / "blueprints/automation/furby/phrase.yaml"
    target = hass.config.path("blueprints/automation/furby/phrase.yaml")
    await hass.async_add_executor_job(_copy, source, target)
    configuration = {
        "use_blueprint": {
            "path": "furby/phrase.yaml",
            "input": {
                "event": [{"trigger": "event", "event_type": "bell"}],
                "phrase": "DoorBell",
            },
        }
    }
    try:
        assert await async_setup_component(hass, "automation", {"automation": configuration})
        hass.bus.async_fire("bell")
        await hass.async_block_till_done()
    finally:
        await hass.async_add_executor_job(shutil.rmtree, hass.config.path("blueprints"))
    assert [call.data["phrase"] for call in phrase] == ["DoorBell"]


def _copy(source, target):
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copy(source, target)

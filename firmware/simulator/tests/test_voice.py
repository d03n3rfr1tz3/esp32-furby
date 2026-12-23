"""Conversations over a real socket, with the official Wyoming library on the other end."""

import asyncio
import json
import time

import pytest
from wyoming.client import AsyncTcpClient
from wyoming.info import Describe, Info
from wyoming.pipeline import PipelineStage
from wyoming.timer import TimerFinished
from wyoming.wake import Detect, Detection

pytestmark = pytest.mark.asyncio


async def seen(function, *arguments, **options):
    """Wait for something the simulator reports without blocking the event loop."""
    return await asyncio.to_thread(function, *arguments, **options)


async def test_describes_itself_as_a_satellite(furby):
    async with AsyncTcpClient("127.0.0.1", furby.port) as client:
        await client.write_event(Describe().event())
        info = Info.from_event(await asyncio.wait_for(client.read_event(), 2))
    assert info.satellite.name == "d03n3rFurby"
    assert info.satellite.installed


async def test_push_to_talk(furby, connect):
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)  # docked: always listening
        mark = furby.mark()
        pressed = time.monotonic()
        await seen(furby.press, "tummy", 0.06)
        await ha.next_run(PipelineStage.ASR)
        await seen(furby.event, "assist", since=mark, event_type="listening")
        assert time.monotonic() - pressed < 0.5
        await ha.understand()
        await seen(furby.event, "assist", since=mark, event_type="thinking")
        await ha.speak(1.0)
        await seen(furby.event, "assist", since=mark, event_type="speaking")
        assert (await seen(furby.wait, lambda line: "speaker" in line, since=mark))[
            "speaker"
        ] > 5000
        await asyncio.wait_for(ha.played.wait(), 2)
        await seen(furby.event, "assist", since=mark, event_type="idle")
        await ha.next_run(PipelineStage.WAKE)


async def test_wake_word_leads_into_the_conversation(furby, connect):
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        await ha.send(Detect())
        await ha.hear(0.5)
        mark = furby.mark()
        await ha.send(Detection(name="hey_furby"))
        await ha.understand()
        await seen(furby.event, "assist", since=mark, event_type="thinking")
        await ha.speak(0.3)
        await asyncio.wait_for(ha.played.wait(), 2)


async def test_undocked_does_not_listen_on_its_own(furby, connect):
    furby.send(input="dock", value=False)
    await seen(furby.event, "dock_changed", event_type="undocked")
    async with connect() as ha:
        with pytest.raises(TimeoutError):
            await ha.next_run(PipelineStage.WAKE, timeout=1)
        assert not ha.audio
        await seen(furby.press, "tummy")
        await ha.next_run(PipelineStage.ASR)


async def test_errors_are_shown_and_recovered_from(furby, connect):
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        await seen(furby.press, "tummy")
        await ha.next_run(PipelineStage.ASR)
        mark = furby.mark()
        await ha.fail("stt-provider-missing")
        await seen(
            furby.event, "assist", since=mark, event_type="error", code="stt-provider-missing"
        )
        await seen(furby.wait, lambda line: "speaker" in line, since=mark)  # the error sound
        await asyncio.sleep(1.5)
        await seen(furby.press, "tummy")
        await ha.next_run(PipelineStage.ASR)


async def test_lost_connection_in_the_middle_of_a_sentence(furby, connect):
    mark = furby.mark()
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        await ha.speak(3.0, stop=False)
        await seen(furby.event, "assist", since=mark, event_type="announcing")
    await seen(furby.event, "assist", since=mark, event_type="offline")
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        assert await ha.announce(0.3)


async def test_announcement_reports_its_end(furby, connect):
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        started = time.monotonic()
        assert await ha.announce(1.0)
        assert 0.9 < time.monotonic() - started < 1.5


async def test_long_announcement_survives_the_ping_timeout(furby, connect):
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        assert await ha.announce(9.0)
        assert not ha.gone.is_set()


async def test_quiet_hours_silence_announcements_but_not_answers(furby, connect):
    furby.set_clock(23)
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        mark = furby.mark()
        await ha.speak(0.5)
        await asyncio.wait_for(ha.played.wait(), 1)
        assert not [line for line in furby.lines[mark:] if "speaker" in line]

        await seen(furby.press, "tummy")
        await ha.next_run(PipelineStage.ASR)
        await ha.understand()
        await ha.speak(0.5)
        await seen(furby.wait, lambda line: "speaker" in line, since=mark)


async def test_alarm_interrupts_and_breaks_quiet_hours(furby, connect):
    async with connect() as ha:
        await ha.next_run(PipelineStage.WAKE)
        phrase = asyncio.create_task(ha.announce(4.0))
        await seen(furby.event, "assist", event_type="announcing")
        furby.set_clock(23)
        started = time.monotonic()
        furby.command("speak_hint", {"priority": "alarm", "animation": "shake"})
        assert await phrase
        assert time.monotonic() - started < 1.0  # cut short, so that the alarm gets through
        mark = furby.mark()
        assert await ha.announce(0.5)
        await seen(furby.wait, lambda line: "speaker" in line, since=mark)
        state = [
            json.loads(line["payload"])["animation"]
            for line in furby.lines[mark:]
            if line.get("mqtt") == "furby/d03n3rfurby/state"
        ]
        assert "shake" in state


async def test_timer(furby, connect):
    async with connect() as ha:
        mark = furby.mark()
        await ha.send(TimerFinished(id="1"))
        await seen(furby.event, "assist", since=mark, event_type="timer_finished")
        await seen(furby.wait, lambda line: "speaker" in line, since=mark)

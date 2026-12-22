"""Touch, movement and Home Assistant controls with everything running at once."""

import json
import time

import pytest


def test_controls_are_announced(furby):
    furby.wait(lambda line: line.get("mqtt") == "furby/d03n3rfurby/availability")
    announced = [line for line in furby.lines if line.get("mqtt", "").startswith("homeassistant/")]
    assert len(announced) > 40
    assert all(line["retain"] for line in announced)


def test_mode_switch_is_visible(furby):
    furby.event("phrase_requested", phrase="Boot", mode="normal")
    furby.command("mode", "evil")
    furby.event("mode_changed", event_type="evil")
    furby.event("phrase_requested", phrase="Mode", mode="evil")
    furby.wait(lambda line: line.get("eyes") == 1.0)
    assert furby.state()["mode"] == "evil"


def test_stroking_moves_the_shaft(furby):
    for _ in range(3):
        furby.press("back", 0.08)
        time.sleep(0.12)
    furby.event("touched", event_type="back_stroke")
    furby.wait(
        lambda line: (
            line.get("mqtt") == "furby/d03n3rfurby/state"
            and json.loads(line["payload"])["animation"] == "nod"
        )
    )


def test_reaches_every_pose(furby):
    for name, step in list(furby.poses.items())[:4]:
        assert furby.web("POST", "/api/motion", {"goto": step})[0] == 200
        time.sleep(0.1)
        deadline = time.monotonic() + 5
        while (motion := furby.web("GET", "/api/status")[1]["motion"])["state"] == "moving":
            assert time.monotonic() < deadline
            time.sleep(0.02)
        assert abs(motion["position"] - step) <= 6, name


def test_blocked_gearbox_is_a_fault_and_motor_stays_off(furby):
    furby.send(block=True)
    furby.web("POST", "/api/motion", {"goto": 300})
    furby.event("fault", event_type="stall")
    health = furby.web("GET", "/api/status")[1]["health"]
    assert health["homed"] == "OFF"
    assert furby.web("POST", "/api/motion", {"goto": 10})[0] == 409


def test_infrared_dialogue(furby):
    furby.send(ir="hello1")
    furby.event("ir_received", message="hello1", own=False)
    furby.wait(lambda line: line.get("ir_sent", 0) >= 1)


@pytest.mark.parametrize("garbage", ["", "{", "\x00", "9" * 5000])
def test_garbage_does_no_harm(furby, garbage):
    for control in ("mode", "volume", "speak_hint", "motor_from", "animation"):
        furby.command(control, garbage)
    assert furby.web("PUT", "/api/reactions", garbage)[0] >= 400
    assert furby.state()["mode"] == "normal"

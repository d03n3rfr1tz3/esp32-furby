# Home Assistant side

The Furby brings its voice satellite and its controls along by itself. This package adds what only
Home Assistant can know: the phrases, the voice for each mode, and which event leads to which line.

Requires Home Assistant 2025.4 or newer, the MQTT integration with a broker, and speech-to-text,
text-to-speech and — for hands-free use — a wake word engine for
[Assist](https://www.home-assistant.io/voice_control/).

## Installation

1. **Controls.** Enter the broker in `firmware/config.h`. The Furby then appears by itself under the
   MQTT integration.
2. **Voice.** Home Assistant discovers a Wyoming service named after the Furby; confirm it. If not,
   add the *Wyoming Protocol* integration by hand with the Furby's address and port 10700.
3. **Pipelines.** Under *Settings → Voice assistants*, the preferred assistant is the normal voice.
   Create two more named exactly **`Furby cute`** and **`Furby evil`**, each with a fitting voice
   and with the wake word "Hey Furby". Without them, every mode speaks with the preferred voice.
4. **Package.** Copy `packages/furby.yaml` into `<config>/packages/` and enable packages in
   `configuration.yaml`:

   ```yaml
   homeassistant:
     packages: !include_dir_named packages
   ```

5. **Blueprint.** Copy `blueprints/automation/furby/` into `<config>/blueprints/automation/`.
6. Restart Home Assistant.

The package expects the host name `d03n3rFurby`. With another one, replace `d03n3rfurby` in it.

## Use

Create an automation from the blueprint *Furby comments on an event*: choose the trigger and the
name of the phrase. Or call the scripts directly:

| Script | For |
| --- | --- |
| `script.furby_phrase` | A line of the catalogue: `phrase`, optionally `animation`, `serious`, `mode` |
| `script.furby_speak` | Any text: `message`, optionally `animation`, `mode`. Waits for its turn and for a running conversation |
| `script.furby_alarm` | The same, but interrupts and ignores quiet hours |
| `script.furby_voice` | Selects the pipeline of a mode. Automations call it on every mode change and after a phrase in another voice |

```yaml
action: script.furby_phrase
data:
  phrase: WashBell
  animation: nod
```

The catalogue is the list in `packages/furby.yaml`. Endings of a name have a meaning: `-Serious` is
used when the event repeats within ten minutes, `-Variant-…` are alternatives picked at random,
`-Cute` and `-Evil` replace the line in that mode.

Quiet hours, volume and motor limits are the Furby's own business. During quiet hours it accepts
an announcement and stays silent.

## Tests

They run against a real Home Assistant core, which needs Python 3.14:

```sh
pip install -r homeassistant/tests/requirements.txt
cd homeassistant/tests && pytest
```

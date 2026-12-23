# Advanced

For when you are at home with `adb` and a shell: the Echo's configuration file, adb over Wi-Fi, and Wyoming in place
of ESPHome. Nothing here is needed for everyday use; the [settings page](Settings-page.md) has everything else.

- [hassmic.conf](#hassmicconf)
- [adb over Wi-Fi](#adb-over-wi-fi)
- [ESPHome or Wyoming](#esphome-or-wyoming)
- [Echo Dot 5 development](#echo-dot-5-development)
- [When something goes wrong](#when-something-goes-wrong)

## hassmic.conf

One file on the Echo, `/data/local/hassmic/hassmic.conf`, is read at boot. The install writes it; you only change it
for the rare things below. It belongs to root and must stay readable by everyone (mode 644). Without it, the Echo
runs as a stock Echo.

To change it, edit it over adb and reboot:

```sh
adb pull /data/local/hassmic/hassmic.conf
# edit hassmic.conf on your PC
adb push hassmic.conf /data/local/hassmic/hassmic.conf
adb shell chmod 644 /data/local/hassmic/hassmic.conf
adb reboot
```

What it holds:

```sh
PROTO=esphome               # or wyoming (port 16700)
ARGS=""                     # extra options, below
#MODE=stock-online          # temporary: stock Alexa online without updates, see the model's install page
#ADB_WIFI=1                 # leave adb over Wi-Fi open, see below
#PLUGINS=0                  # no plugins at all
```

| Line | What it does |
|---|---|
| `PROTO` | How the Echo talks to Home Assistant: `esphome` (default) or `wyoming`. See [ESPHome or Wyoming](#esphome-or-wyoming). |
| `ARGS` | Extra options, in the table below. |
| `MODE=stock-online` | For now only: stock Alexa online, without updates. Your model's install page says when you need it. |
| `ADB_WIFI=1` | Leaves adb over Wi-Fi open for good: [adb over Wi-Fi](#adb-over-wi-fi). |
| `PLUGINS=0` | No plugins at all: [Plugins](Plugins.md). |

Options for `ARGS`, several separated by spaces (`ARGS="-E -L"`):

| Option | What it does |
|---|---|
| `-W 0` | No settings page (port 28931). |
| `-m <pryon.manifest>` | The wake word model to start with (the path of an Amazon model's `pryon.manifest`), until one is picked in Home Assistant. |
| `-w remote` | The wake word is heard by Home Assistant, not by the Echo: the Echo streams the microphone to it all the time. The same as the engine "Home Assistant" on the settings page, which then cannot change the engine. |
| `-E` | None of the Echo's own sounds: the wake sound, and the tones of the action button, the microphones, the volume and Bluetooth. Identify and calls still sound. |
| `-D` | Wyoming only. The microphone keeps streaming while a reply plays. A realtime agent handles interruptions. Some speaker audio can remain in the microphone signal. |
| `-A` | Use the wake microphone for native Wyoming instead of opening the second recorder. Requires `-C`. |
| `-C` | Experimental [native Wyoming audio](#native-wyoming-audio) for Echo Show 5 (2nd gen). Requires `-D`, local wake and a compatible client. Off by default. |
| `-L` | Leave the light ring alone. |
| `-V` | Leave the volume buttons alone. |
| `-z 0` | No Sendspin player (Music Assistant). |
| `-a 0` | No arbitration with other Echos (UDP 28930), and so no Drop In. |
| `-i 0` | No Drop In (UDP 28932). |
| `-B` | No Bluetooth. |
| `-p <port>` | Another port for Home Assistant's connection (26053 for ESPHome, 16700 for Wyoming by default). The Echo's firewall only lets in TCP ports 16384 to 32767, so pick one there. |

## adb over Wi-Fi

adb on an unlocked Echo is a root shell that asks for no password or key. So over Wi-Fi it is closed; over USB it
always works. Three ways to open it over Wi-Fi:

| Way | When to use it |
|---|---|
| **Debug access** on the settings page | Everyday troubleshooting. Open for 30 minutes. |
| **`scripts/adb-wifi.sh <echo-ip>`** on your PC | When the settings page or Home Assistant cannot help. Open for 30 minutes. |
| **`ADB_WIFI=1`** in `hassmic.conf` | Development. Open for good. |

Once it is open: `adb connect <echo-ip>:5555`.

> [!WARNING]
> While adb over Wi-Fi is open, anyone on your network has a root shell on the Echo. Open it only for
> troubleshooting.

### Debug access on the settings page

1. On the settings page, go to **System › When something is wrong › Debug access** and press **Open**.
2. Press the action button on the Echo. Opening needs the press even from an approved browser. While the button is
   for adb, the row says "a press opens adb" with the seconds left.
3. `adb connect <echo-ip>:5555`.

It closes after 30 minutes, when you press **Close now**, and at every reboot. If a login waits for the button at that
moment, the page says so and asks nothing of you: only one thing waits for the button at a time
([Logging in](Settings-page.md#logging-in)).

### adb-wifi.sh from your PC

`scripts/adb-wifi.sh <echo-ip>`, on the PC you installed from. It proves who you are with your `secrets/update.key`
(made by the guided setup) instead of through Home Assistant. That makes it the way in when:

- the Echo is not added to Home Assistant yet, or lost its key,
- it runs Wyoming,
- or Home Assistant is down.

It needs hassmic running on the Echo.

### ADB_WIFI=1

`ADB_WIFI=1` in [hassmic.conf](#hassmicconf) keeps adb over Wi-Fi open until you take the line out again, which needs
no reboot. It is for development, and the only way with `MODE=stock-online`.

The log (`boot.log`) says each time adb opens and closes. If hassmic does not run, or the update key is lost, only USB
is left.

## ESPHome or Wyoming

The Echo talks to Home Assistant as an ESPHome device by default. `PROTO=wyoming` in [hassmic.conf](#hassmicconf)
makes it a Wyoming satellite instead (port 16700). ESPHome does much more:

| | ESPHome (default) | Wyoming |
|---|---|---|
| Voice, wake word on the Echo or in Home Assistant, interrupting a reply | ✅ | ✅ |
| Interrupting a reply with Home Assistant's wake word | ✅ | ❌ (the button) |
| Buttons, light ring, hardware mute | ✅ | ✅ |
| Music Assistant (Sendspin) | ✅ | ✅ |
| Only the nearest Echo answers | ✅ | ❌ |
| Drop In between Echos | ✅ | ❌ |
| Timers, announcements, follow-up questions, media player | ✅ | ❌ |
| Settings and sensors as entities | ✅ | ❌ |
| Bluetooth from phones | ✅ pairing from Home Assistant | phones paired already |
| Playing on a Bluetooth speaker | ✅ | keeps one already set up |
| Bluetooth proxy, sound detection, whisper detection, Wi-Fi motion | ✅ | ❌ |
| Encrypted link | ✅ key set by Home Assistant | ❌ plain TCP |
| Online updates | ✅ | ❌ pushed from your PC only |
| Settings page, setup from a phone, factory reset | ✅ | ✅ |

### Native Wyoming audio

On Echo Show 5 (2nd gen, `cronos`), set `PROTO=wyoming` and add `-D -C` to `ARGS`. Keep the wake word on the Echo.
An unsupported combination prevents startup. Remove `-C` and restart to restore ordinary duplex.

**Restrict the existing Wyoming port to a trusted gateway.** Wyoming uses plain TCP and has no authentication.
Connect only while access is authorized. Disconnect to revoke access. A request ID only matches messages to a wake.
The Echo keeps the listening indicator on. Mute, the action button (both volume keys together on this model),
or a recognized local stop command ends the session. A new session needs a new local wake.

The extension checks for echoes of recent playback. By default it opens a second recorder for calls.
On cronos, if replies are silent, use `-D -C -A` to keep the wake microphone for the entire request.
This avoids activating the VoIP processor through the recorder. The device applies gain and echo rejection
to the existing ASR stream. The selected microphone cannot change during a request.
With `-A`, soft speech can pass after 600 ms of quiet playback without requesting an interruption.
It must exceed −62 dBFS and rise more than 9 dB above the room floor.
A new reply immediately restores the usual echo gate.
It shares the audio hardware with calls and cannot take it from an existing call. It creates no phone or Drop In call.
Echo rejection and interruption depend on the room and speaker level. Use the built-in speaker.
Native replies use the wake chime's media output. The player leaves the system phone mode alone.
Only the dual path opens `VOICE_COMMUNICATION` beside `HOTWORD`. Check echo suppression in the room. Ordinary calls keep their own mode.
The log shows the initial gain, peak and duration of slots returned by OpenSL. Only slots with nonzero
samples count toward the second duration. Neither counter confirms audible output. No PCM is logged.

#### Gateway protocol

1. Send `run-satellite` as usual. Only an eligible local wake adds a positive integer `hassmic_call_id` to
   `run-pipeline`. Without a start event the ordinary Wyoming pipeline continues.
2. Send `hassmic-call-start` on that connection. Each custom event uses a Wyoming data block containing only
   `{"hassmic_call_id":N}`, with the offered integer in place of `N`. Keep reading ordinary microphone audio during
   setup. Wait for `hassmic-call-ready` before sending playback. On `hassmic-call-refused` or no reply within
   seven seconds, disconnect.
3. After readiness, each uplink `audio-chunk` and downlink `hassmic-call-audio` carries exactly 640 bytes of
   16 kHz mono signed 16-bit little-endian PCM. Pace playback at one frame every 20 ms. Pad a short final frame
   with zeros. Do not send standard playback events. Uplink `hassmic_near` is true when the gate detects a local
   talker in that frame. To interrupt, discard pending output and send `hassmic-call-clear`. Audio already in the
   device output buffer can still play.
4. Send `hassmic-call-stop` to end immediately. Allow for the playback tail first if needed. Listen for
   `hassmic-call-ended` from the offer onward. A local stop or mute can revoke the ID even before setup.
   Cancel pending work for that ID. There is no `played` event in native mode. Pause, error,
   failed native audio, or ten minutes since start also ends the session. The gateway should enforce its own
   shorter inactivity limit.

### The ESPHome version on the device page

Home Assistant shows the Echo's firmware as, for example, "2026.12.03.091530 (ESPHome 2026.11.2)".

- **The first number is hassmic's** version.
- **The second is not ESPHome code on the Echo.** hassmic has none: it speaks ESPHome's protocol, written anew for
  the Echo. The number is the newest ESPHome release whose protocol hassmic speaks in full (API 1.19 at the moment).
- It moves with ESPHome's releases for as long as their protocol stays the same, and past a change once hassmic has
  caught up with it.
- What ESPHome improves in its own firmware (the Bluetooth stack of its ESP32 boards, its media components) is for
  those boards. None of it would reach an Echo, whatever the number says.

## Echo Dot 5 development

The Echo Dot 5 (cannoli) is installed by hand, not by the guided setup: gamer-firebreak, Gamer92000's unofficial fork of [firebreak](https://github.com/bboe/firebreak), roots it with this project's
layer baked in, as [its page](../../devices/cannoli/README.md) says. The Echo Dot 4 and the Echo 4 go the same way
from their pages ([Echo Dot 4](../../devices/brownie/README.md), [Echo 4](../../devices/laser/README.md)). The work
still open on them is tracked in [PLAN.md](../../PLAN.md).

## When something goes wrong

### `FAILED busy ...` from adb-wifi.sh

From `scripts/adb-wifi.sh` (or `scripts/ota-push.sh`): the Echo's update port was busy at that moment. Either your
PC's address already had its two connections there, or all the port's places were taken. Run it again. If it stays,
another machine on your network keeps the port busy.

### adb connect is refused

- **Is it open?** Debug access closes after 30 minutes and at every reboot. Open it again.
- **Does hassmic run?** Both Debug access and `adb-wifi.sh` need it. If it does not, or the update key is lost, only
  USB is left.

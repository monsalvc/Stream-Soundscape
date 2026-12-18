# StreamRack

A dedicated processor for the livestream mix. It takes audio from the Behringer WING over Dante,
adds "color" (tone, glue, saturation, reverb, consistent loudness) with built-in processing and free
VST3/AU plugins, and sends the finished stereo mix on to Wirecast. The house mix is never touched.

StreamRack does two separate jobs, one per view:

```
            ┌──────────── 1. WING MIX (network) ─────────────┐
WING ─ Ethernet/Wi-Fi ─►  read names, sends, mutes, meters      │
                          adjust stream sends                  │
            └──────── sets the balance of the stream bus ─────┘
                                    │
WING ─ Dante (stream bus, 2 ch) ─► "Color" Mac (Dante Virtual Soundcard)
            ┌──────────── 2. BUS (audio) ────────────────────┐
            │ trim → leveler → bus comp → 4 inserts → fader → │
            │ limiter → loudness meter                       │
            └─────────────────────────────────────────────────┘
                 Dante Virtual Soundcard outputs 1-2
            ─ Dante ─► Wirecast Mac (unchanged) ─► YouTube
```

## Two views

Switch with the **Bus | WING Mix** buttons at the top left. The engine always processes the stream
bus; the views only change what you see. The color controls (leveler, compressor, inserts, limiter
and loudness) stay on screen in both.

- **Bus:** the stream bus coming in over Dante: pick its Dante pair, trim it, watch the leveler and
  the signal flow. This is the audio StreamRack colors and sends to Wirecast. While the WING is
  connected, the **Input** step of the signal flow has an **EQ** tab (lit when the bus EQ is on):
  click it to open the stream bus's WING EQ as its own section between the input and the leveler
  (the page makes room for it), the same editor as in WING Mix. Click the tab again or **Done** to close it.
- **WING Mix:** the WING channels that feed the stream bus, read from the console over the network
  and shown as a condensed fader bank (see "Watching and adjusting the WING mix" below).

## What it does

- **Automatic leveler:** slowly turns the stream up or down toward a loudness target (default
  -16 LUFS, within +/-9 dB) so the stream stays even from worship to sermon to announcements, and
  when FOH rides a post-fader bus. It holds its gain through pauses instead of pumping up room noise.
- **Master chain:** leveler, glue compressor, **four VST3/AU insert slots in order**, master fader and a
  look-ahead brickwall limiter (default ceiling -1 dBFS). Each loaded insert has a round **on/off**
  (power) switch at its right end: green is on; off passes the sound through untouched and greys
  the insert out. The setting is saved with scenes.
- **Loudness meter** (ITU-R BS.1770 / EBU R128): momentary, short-term and integrated loudness
  against the -14 LUFS YouTube target. Green means on target, amber means quiet, red means hot.
- **WING Mix:** the console channels feeding the stream bus, with who is talking, what is muted, and
  the stream sends, which can be adjusted from here without touching the house mix.
- **Monitor:** the round **headphone** button plays the finished stream mix (after color) on this
  Mac's own speakers, or on headphones as soon as they're plugged in. It turns orange while on. Use
  the Mac's volume to set how loud. It's a separate output: the main output chosen in **Audio → Audio Settings...** (menu bar)
  keeps feeding the stream computer whether the monitor is on or off. It's off every time
  StreamRack starts.
- **A/B (FX | DRY):** while the monitor is on, a switch appears next to the headphone button.
  **FX** plays the stream as it goes out; **DRY** plays the bus as it comes in from the WING, with no
  trim, leveler, compressor, inserts or limiter (the Channels choice, such as Left only, still
  applies). It switches all the effects at once with a short crossfade. Only your listening changes:
  the stream always gets FX. Expect DRY to sound quieter, since the leveler brings the stream up to
  its loudness target. It goes back to FX each time the monitor is turned on.
- **Recording:** **● Record** in the top bar saves the finished stream mix (exactly what goes to
  Wirecast) as a 24-bit WAV file, about 1 GB per hour, in `~/Music/StreamRack Recordings` (named by
  date and time). The round button turns red while recording (the status line shows the running time); clicking it again asks before stopping. The
  **Record** menu in the menu bar opens the folder, picks another folder, and can also save the raw bus (before any
  color) as a second file for remixing later. The file is kept playable every 5 s even if the Mac
  crashes, and the status line warns when the disk has less than 2 GB free. **Record automatically
  when the stream has sound** (in the **Record** menu, off unless you turn it on) starts a recording after
  3 seconds of sound and stops it after a stretch of silence you choose (2, 5, 10 or 20 minutes). It
  never stops a recording started by hand, and after a hand stop it waits for a quiet minute
  before it may start again. Volunteers can start and
  stop recording in Lock mode.
- **Menu bar:** **Audio**, **Plugins**, **Scenes** and **Record** (recording options) are in the Mac menu bar at the top of the screen, next to the Apple logo and StreamRack.
- **Scenes:** save and recall full snapshots (settings and plugins), for example "Sabbath Worship" or
  "Sabbath School". They are stored in `~/Documents/StreamRack Scenes`.
- **Lock mode for volunteers:** a PIN-protected view that shows only meters, loudness, faders and
  scene recall, and makes the WING Mix view look-only. Lock mode survives a restart.
- Everything autosaves every 30 seconds and on quit, and comes back on the next launch.

The engine still contains the earlier channel-strip mode (24 channels with EQ, dynamics and pitch
correction); it isn't on screen now and can be brought back if needed.

## Recommended free plugins

StreamRack's built-in EQ, gate, compressor, reverb, leveler and limiter cover the basics. These free,
well-regarded plugins add the "color". They are available for macOS as VST3/AU; check each developer's
site for the current Apple Silicon build before installing, and download only from the developers' own sites.

| Plugin | Use it for | Where it goes |
|---|---|---|
| [TDR Nova](https://www.tokyodawn.net) (Tokyo Dawn Labs) | Dynamic EQ: tames a boomy pastor voice only when it booms, and works as a de-esser (a dynamic band around 6-8 kHz) | Speech and vocal channels |
| [TDR Kotelnikov](https://www.tokyodawn.net) (Tokyo Dawn Labs) | Clean, transparent bus compression that glues the mix | Master insert 1 |
| [Analog Obsession](https://www.patreon.com/analogobsession) ATONE, BritBundle, dB Comp | Console-style EQ and compressor character (warmth, punch) | Vocals, keys, bass |
| [Klanghelm DC1A](https://klanghelm.com) | One-knob musical compressor | Any channel that needs evening out |
| [Bertom Denoiser Classic](https://www.kvraudio.com/product/denoiser-classic-by-bertom-audio) | Zero-latency hiss and room-noise reduction | Lavalier, podium and room mics |
| [Valhalla Supermassive](https://valhalladsp.com) | Lush reverbs and delays | The reverb bus slot (set **Mix to 100%**) |
| [Kilohearts Essentials](https://kilohearts.com) | Saturation, transient shaper, stereo width, clipper | Wherever needed |
| [Softube Saturation Knob](https://www.softube.com/saturationknob) | One-knob warmth/grit (needs a free Softube + iLok account) | Master insert, vocals |
| [Klanghelm IVGI](https://klanghelm.com) | Subtle analog-style saturation and crosstalk ("glue") | Master insert |
| [Voxengo Tube Amp](https://www.voxengo.com) | Tube-style drive (closest free relative of Magma BB Tubes) | Master insert, vocals |
| [Analog Obsession TUBA](https://www.patreon.com/analogobsession) | Tube harmonics, adjustable low/high balance | Master insert, vocals |
| [Slate Digital Fresh Air](https://slatedigital.com) | High-frequency exciter for "air" and clarity (needs a free iLok account) | Master insert, vocals |

### Starting points

- **Pastor / speech:** HPF 100 Hz → Denoiser Classic (only if the mic is noisy) → Nova with a dynamic
  cut around 200-300 Hz and a de-ess band at 6-8 kHz → built-in compressor 3:1. No reverb.
- **Lead vocal:** HPF 100 Hz → Nova de-ess → ATONE or DC1A for character → a little reverb send.
- **Band:** keep it light: HPF, a broad EQ move, and reverb on keys/pads. Let the master bus glue it.
- **Master / Bus mode:** leveler on → insert 1 Nova (tame mud around 250 Hz and harshness around
  3 kHz) → insert 2 a saturator (Saturation Knob, IVGI or Tube Amp, kept subtle) → insert 3 Fresh Air
  (a touch of air) → insert 4 Kotelnikov at about 2:1 with 1-2 dB of gain reduction → built-in limiter
  at -1 dB. Aim for a short-term loudness around -14 LUFS.

Use the **reverb bus slot** (in the master panel's REVERB BUS section) rather than a channel insert for
reverb, so all channels share one reverb. When a plugin is loaded there it replaces the built-in reverb;
set the plugin to 100% wet, and the channels' Reverb knobs control how much each one sends.

## Download

Get the newest Mac version (Apple Silicon) here, no GitHub account needed:
**https://github.com/monsalvc/Stream-Soundscape/releases/latest/download/StreamRack.dmg**

Open the disk image and drag StreamRack onto Applications. The first time, macOS may say it can't
check the app: open **System Settings → Privacy & Security** and click **Open Anyway**.

## One-time setup

### 1. WING → Dante

1. The **WING-DANTE** card sends the stream bus to a Dante pair.
2. Ask whoever runs the bus whether its sends can be **pre-fader**, so FOH fader moves don't change
   the stream balance.
3. Leave the WING card as the Dante clock leader at **48 kHz**.

### 2. The "color" Mac (runs StreamRack)

1. Install **Dante Virtual Soundcard** (each Mac needs its own licence) and **Dante Controller**.
   Set DVS to 48 kHz.
2. In StreamRack click **Audio → Audio Settings...** (menu bar) and choose **Dante Virtual Soundcard** for both input and output,
   at 48 kHz. Using one device for both keeps everything on the Dante clock. A buffer of 256 samples
   is plenty; latency doesn't matter for a stream.
3. In **Dante Controller**:
   - WING card → this Mac's DVS receive channels (the bus pair, or the individual channels).
   - This Mac's DVS transmit channels **1-2** → the Wirecast Mac's DVS receive channels that Wirecast
     already uses. StreamRack sends the finished mix to every output pair, so 1-2 is all you need.
4. The top of **STREAM BUS IN** says where the audio really comes from ("From: Dante Virtual
   Soundcard", green). If it names another interface (amber, e.g. a USB box), StreamRack is not
   hearing the WING over Dante: click **Use Dante Virtual Soundcard** (shown when it's installed),
   or choose it in **Audio → Audio Settings...** (menu bar). On a Mac where StreamRack has never run, it picks Dante Virtual
   Soundcard by itself. Input pairs are only labelled "Dante" when they come from Dante.
   In Bus mode, pick the Dante pair the bus arrives on in **STREAM BUS IN** and check the meters move.
   If only one meter moves (the bus is mono on the WING, or only one Dante channel is routed), set
   **Channels** under the dropdown to **Left only** or **Right only** to put it on both sides; the
   screen offers this itself when one side stays silent. **Mono sum** folds both sides together.
   If the WING sends several buses (say the stream bus on 1-2 and a youth-service bus on 3-4),
   select each pair and click **Name...**. Every named pair gets a one-click button under the
   dropdown with a dot that lights when that pair has signal. Switching crossfades over 50 ms, so it
   doesn't click on the stream. Names are saved with the session and in scenes.

### 3. The Wirecast Mac

Nothing changes: it keeps receiving over Dante. After the first test, use Wirecast's audio delay to
line the audio up with the video (the extra hop adds a few milliseconds).

**Backup:** the color Mac is now in the audio path. Also route the WING's raw bus straight to two
spare DVS inputs on the Wirecast Mac and set up a second Wirecast audio source for it, so a volunteer
can switch to it in seconds if the color Mac ever freezes.

**Running StreamRack on the Wirecast Mac instead** (one computer): install **BlackHole 2ch**, create an
**Aggregate Device** in Audio MIDI Setup with DVS as the clock source and BlackHole (plus headphones,
if wanted) with drift correction on, choose it in StreamRack's **Audio → Audio Settings...** (menu bar), and set Wirecast's audio
source to BlackHole.

### Using Waves SoundGrid instead of Dante

StreamRack doesn't care which network carries the audio: it uses whatever Mac audio device you pick.
With the **Waves SoundGrid Driver** installed, choose the SoundGrid device in **Audio → Audio Settings...** (menu bar) (for input
and output) and patch channels in SoundGrid Studio the same way you would in Dante Controller. Waves
plugins installed through Waves Central load in StreamRack's inserts like any AU/VST3 plugin; they
run on the Mac's processor, not on a SoundGrid DSP server. (This path is covered by simulated-device
tests but has not been tried on real SoundGrid hardware yet.)

### 4. Plugins (optional)

Click **Plugins... → Options... → Scan for new or updated VST3 plug-ins** (and AudioUnit). Scanning
runs inside the app; if a plugin crashes the scan, relaunch and scan again and that plugin will be
skipped. Then click any **+ insert** button to load one.

### 5. Watching and adjusting the WING mix (network)

Click **WING Mix** to see the WING channels feeding the stream bus, the way BoxCast RemoteMix does,
as a condensed fader bank: each channel's scribble strip (name and colour from the console), its
send to the stream bus drawn as a fader (with PRE/POST), its input meter, its channel fader, the
send's **ON** button and the channel's **MUTE** light, plus the stream bus as a master strip on the
right.

- **Connect:** the color Mac must reach the WING's own **Ethernet port** (on the back of the console,
  not the Dante card's ports), by cable or through a Wi-Fi router the WING is plugged into (not a
  guest network). Choose **Audio → Connect to WING... → Search the network**, or type the WING's IP address (on the
  WING: **Setup → Network**). macOS will ask whether StreamRack may find devices on the local
  network: click **Allow** (it can be changed later in System Settings → Privacy & Security → Local
  Network). StreamRack reconnects to the same console when it starts.
- **Sidebar (like BoxCast's):** pick the stream bus under **Mix Target** (it picks a bus named
  "STREAM" by itself). **Channels** shows bank tiles (**Input 1-16, 17-32, 33-40, Aux 1-8**) with mini
  meters; click one to show those strips. **Virtual Groups** shows your groups instead.
- **What the strips mean:** a green outline (and green signal light) means the channel is live on
  the stream. An amber outline means someone is talking or playing on a channel the stream can't
  hear: it's muted (**MUTE!**) or it's a post-fader send with the channel fader down. **OFF** under
  the fader means the send is switched off.
- **Changing the stream mix:** while the console is connected, drag a send fader (double-click for
  0 dB), turn a channel's **pan knob** (its left-right place in the stream bus; drag right/up or
  left/down, double-click to centre; it follows the channel's own pan until you move it), switch a send **ON**/off, or move and mute the stream bus on the master strip. These only
  change the stream: the channel faders and mutes that the house hears stay on the console (their
  lights are display-only). Lock mode makes the view look-only.
- **Stream bus EQ:** the **EQ** button under BUS OUT on the master strip (lit while the EQ is on)
  opens the stream bus's own EQ on the WING: a low shelf (L), six bands (1-6) and a high shelf (H),
  drawn as a curve. Drag a dot sideways for frequency and up or down for gain, scroll on it for Q
  (width), double-click it for 0 dB. **EQ ON** switches the whole EQ, **Flat** sets every gain to
  0 dB, **Done** closes it. It's the same EQ as on the console, so either place can change it. Only
  the stream bus has it, so the house mix is never affected. Lock mode makes it look-only.
- **Virtual groups:** **Voices**, **Instruments** and any group made with **+ New group** show only
  the channels you put in them, from anywhere on the console. To fill a group, select its tile, click
  **Choose channels**, click the strips that belong (a tick marks members; click again to take one
  out), then **Done**. **Rename / delete** is under it. Groups are saved on this Mac straight away and
  only change what's shown, never the console.
- **Names:** StreamRack shows the name the WING's screen shows. If a channel has no name of its own,
  it shows the name of the input it's patched to. If names are still missing, **Audio → Connect to WING... → Copy
  diagnostics** copies what the console has been answering, to send to whoever looks after
  StreamRack.
- **Demo console:** a pretend WING on the same Mac (in the Connect dialog) for learning the screen
  away from the booth.

How it works: control values come over the WING's OSC interface (UDP 2223, change notifications kept
alive every 4 s), meters over its binary meter interface (TCP 2222 plus a UDP stream, kept alive
every 3 s), and discovery is a "WING?" broadcast to UDP 2222. Each church sets its console address
locally; nothing goes through the internet. The protocol is tested against a simulated console;
on real WINGs, check that the names, sends and meters match the console's own screen the first time.

### 6. Lock it for Sabbath

Set things up, save a scene, then click **Lock** and choose a PIN. Volunteers get the simple view
(meters, loudness, faders and scene recall). **Unlock** asks for the PIN.

### 7. Remote control from an iPad or phone (network)

Walk around the campus, listen on whatever device is in your hand, and adjust from there.
Choose **Audio → Remote control on the network**. StreamRack shows the address to open (for
example `http://192.168.1.20:8080`) in Safari or Chrome on any iPad, phone or laptop on the same
network; **Audio → Remote address...** shows it again. It stays on until it's switched off there.

- **Everything on one page.** On an iPad: the WING stream mix (the sends to the stream bus, the bus
  fader and mute, virtual groups) with the stream bus EQ under it, and StreamRack's own controls on
  the right (input source and channels, trim, leveler, compressor, insert on/off, limiter, output
  fader, loudness). On a phone the same three parts are tabs.
- **Record** starts and stops recording on the Mac (the files are saved there, as usual).
- **Listen** plays the stream on the device, about a second behind, with **FX | DRY** to compare it
  with the bus as it arrived. Tap Listen once to start (phones need a tap before they play sound).
  On an iPhone, iOS 17 or later plays it even with the silent switch on.
- **Who can change what.** Anyone on the network can watch and listen. Changing anything needs the
  Lock PIN (tap **PIN**); each device remembers it until the PIN is changed on the Mac. While
  StreamRack is locked on the Mac, the remote can only watch and start or stop recording. Five wrong
  PINs in a minute make it wait a minute.
- The remote never touches the house mix: on the WING it changes only the sends to the stream bus
  and the stream bus itself, the same things the WING Mix view can change.
- Tip: in Safari, **Share → Add to Home Screen** gives the remote its own icon.

It's plain HTTP on the local network (port 8080, or the next free one), meant for the church's own
network rather than the internet. If the page doesn't open, check that the device is on the same
network as the Mac (not a guest network that keeps devices apart) and that the Mac's firewall allows
StreamRack.

## Building from source

Requires CMake 3.22+ and Xcode (or the Command Line Tools). JUCE 8 is downloaded automatically.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
./build/StreamRackTests_artefacts/Release/StreamRackTests   # engine tests
open build/StreamRack_artefacts/Release/StreamRack.app
```

Every push also builds an Apple Silicon macOS app in GitHub Actions (**Actions → Build → Artifacts**).
CI skips link-time optimisation to keep builds quick; local builds use it by default
(`-DSTREAMRACK_LTO=OFF` turns it off, `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` makes an Intel + Apple Silicon build).
The download is a zip containing **StreamRack.dmg**: open the disk image and drag StreamRack into
Applications. The app has an ad-hoc signature but isn't notarized by Apple, so the first time you open
it macOS will refuse; go to **System Settings → Privacy & Security** and click **Open Anyway**. If macOS
still says the app is damaged, run `xattr -dr com.apple.quarantine /Applications/StreamRack.app` once.

To use an existing JUCE checkout instead of downloading it, pass `-DSTREAMRACK_JUCE_DIR=/path/to/JUCE`.

## Code layout

| Path | What's there |
|---|---|
| `Source/Engine/RackProcessor.*` | The engine: routing, reverb, master bus, state save/restore |
| `Source/Engine/ChannelStrip.*` | One channel's processing chain |
| `Source/Engine/Dsp.h` | EQ filters, compressor, gate, limiter, delay compensation |
| `Source/Engine/LoudnessMeter.h` | BS.1770 loudness measurement |
| `Source/Engine/Leveler.h` | Automatic leveler |
| `Source/Engine/PitchCorrector.h` | Vocal pitch detection (YIN) and pitch-synchronous shifter |
| `Source/Engine/PluginSlot.*`, `PluginHost.*` | VST3/AU hosting |
| `Source/Engine/Recorder.*` | WAV recording of the stream mix and the raw bus |
| `Source/Engine/MonitorFeed.h`, `MonitorOutput.*` | Listening on the Mac's own output, separate from the main output |
| `Source/Engine/Params.*` | Every parameter, its range and its default |
| `Source/Console/*` | WING network protocol (OSC control, binary meters, discovery), the client, and a simulated WING |
| `Source/Remote/*`, `Resources/remote.html` | The network remote: a small HTTP server, its API (state, actions, PIN), the Listen feed and the web page |
| `Source/UI/*` | Main window, Bus view, WING Mix view, master panel, plugin windows |
| `Tests/EngineTests.cpp` | Headless tests: loudness against EBU reference signals, limiter ceiling, EQ, compressor, leveler, pitch correction accuracy/stability/latency, Bus mode and channel routing, state, and the full device path with simulated Dante/SoundGrid-style devices (channel counts, 44.1-96 kHz, 32-1024 sample buffers), the WING client against the simulated console, and the network remote (requests, PIN, look-only when locked, Listen audio) |

## Licensing

StreamRack is built on [JUCE](https://juce.com). JUCE is dual-licensed (AGPLv3 or a commercial
licence); check that your use fits one of them before distributing builds outside your church.
VST is a trademark of Steinberg Media Technologies GmbH.

## Ideas for later

- True-peak (oversampled) limiting and metering
- Out-of-process plugin scanning so a bad plugin can't crash a scan
- Per-channel presets ("Pastor lav", "Acoustic guitar")
- Solo/PFL to the headphone output
- Bringing back the channel-strip mode (EQ, dynamics and pitch correction per Dante channel)

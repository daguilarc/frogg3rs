# Frogg3rs Manual

This is the manual for **Frogg3rs**, a modular synthesizer program running on the Sheaf design platform.

At a 48 kHz audio-device rate, the native sound engine runs at 192 kHz and the modulation matrix updates at 48 kHz. In the browser, the sound engine and modulation matrix both run at the device rate. Recordings use the audio-device rate on both paths.

The same instrument core runs in five hosts:

- **Standalone** — a self-contained desktop app, with its own audio-device and
  MIDI-controller configuration (see MIDI controllers, below).
- **Browser build** — the same core running in web browser.
- **Android app** — the browser build installed as an app on an Android phone (see Installing the
  Android app, below).
- **VST3** and **AU plugin** — the same core loaded inside a DAW, where the host owns audio
  devices, transport and tempo.

Every parameter and every page below is identical across all five; what differs between them is covered
in Audio configuration and MIDI controllers.

A different instrument, the frozen **Daisy Field hardware firmware**, shares this repository and is
documented separately, since its parameter model does not map onto this one: [`DAISY_MANUAL.md`](DAISY_MANUAL.md).

Terse one-line-per-parameter glossary for this app: [`QUICK_DICT.md`](QUICK_DICT.md).

## Release platforms

The desktop application releases for macOS and Windows. Each desktop release carries both: a macOS
disk image and a Windows zip holding the standalone executable.

The VST3 plugin releases for macOS and Windows. The Audio Unit releases for macOS only, because
the format exists only there.

The Android app is the browser build, installed from Chrome on the phone (Installing the Android app,
below).

### Opening a downloaded build

The first time you open Frogg3rs, your computer will refuse and warn you it cannot check the app for
malware, because these builds are not registered with Apple or Microsoft.

You have to say yes once, and then it opens normally from then on. The steps are different on each
system.

**macOS.** Double-clicking shows **"Frogg3rs" Not Opened** — "Apple could not verify Frogg3rs is free
of malware..." — with a single **Done** button. This dialog never offers a way to continue. The
permission lives elsewhere:

1. Click **Done** to dismiss the dialog. Dismissing it is what registers the blocked attempt.
2. Open **System Settings → Privacy & Security** and scroll to **Security**.
3. Click **Open Anyway** next to Frogg3rs, and authenticate.

The **Open Anyway** button only appears after a blocked attempt, and only for a short window
afterwards. If it is not there, double-click the app again to be blocked again, then go straight
back to Privacy & Security.

macOS remembers the choice, so later launches open normally. The same three steps apply the first
time a DAW loads the VST3 or the Audio Unit.

Control-clicking the app and choosing **Open** does not open it on current macOS; the Privacy &
Security panel above is the only way through.

**Windows.** Opening the executable shows Microsoft Defender SmartScreen's blue **Windows protected
your PC** dialog, which names an unrecognised app and offers only **Don't run**. Click **More info**,
then **Run anyway**. Windows remembers this for that copy of the file; later launches open normally.

### Why the extra step is permanent

Removing these prompts takes an Apple Developer Program membership on macOS and an Authenticode
code-signing certificate on Windows. This project has neither, so expect these steps on every
release.

### Installing the Android app

On your phone, open the [Frogg3rs site](https://daguilarc.github.io/frogg3rs/) in Chrome, open Chrome's
menu and choose **Install app** (on some phones, **Add to Home screen**, then **Install**). Frogg3rs gets
its own icon and opens full screen. After it has opened once with a connection, it also opens and plays
with none; with a connection it picks up a newer version by itself.

---

Six parameter pages — **Audio**, **Envelope**, **Drive**, **Filter**, **Delay**, **Reverb** — each with
16 encoder slots: 14 page parameters (slots 0–13), a page-local **Crispy** (slot 14), and one shared
global **Crunchy** (slot 15, the same control in every page). All six pages process audio every sample
regardless of which one is on screen — switching pages only changes what you're looking at.

## Global controls

### Crispy and Crunchy (fuego-ization)

Both controls apply the same bit-scramble ("fuego") to parameter values on their way to the DSP. What
they corrupt is the *values* other knobs are already set to, so what you hear depends on where those
other knobs are sitting.

A parameter's value is treated internally as an 8-bit number. The higher the fuego amount, the more of
that number's low bits get folded into an XOR/shift scramble keyed to the slot the parameter sits in.
At the knob's minimum, values pass through untouched. As the amount rises, small knob and modulation
moves stop being smooth: values snap between islands. Different slots on the same page scramble
differently from each other, because the scramble pattern follows the slot index.

- **Crispy** (slot 14, one instance per page, colored like that page) scrambles only that page's own 14
  page parameters (slots 0–13). It does not touch Crunchy, and it does not touch any other page.
- **Crunchy** (slot 15) is a single shared parameter wired into all six pages at once. It scrambles
  every page parameter in every page, and it scrambles every page's own Crispy value before that
  Crispy value is used to scramble its page — Crunchy stacks underneath Crispy, never the other way
  around. Crunchy itself receives no scramble.
- Both default to 0 (no-op). Turning up Crunchy alone is a fast way to add grit everywhere at once
  without touching six separate Crispy knobs.

### Page selection

Six named buttons — Audio, Envelope, Drive, Filter, Delay, Reverb — pick which page's 16 slots populate
the encoder grid on screen. Every page keeps processing audio whichever one is selected; the buttons
change what you can see and edit.

The **L∞P** button beside Record (beside Freeze in the plugin, which has no Record button) opens the LooP page, four loops you record from the instrument (see
LooP page, below). Press it again to go back to the page you came from. The page arrows skip it.

### Transport and the envelope gate

**Play** / **Stop** control the master clock's transport. Starting the transport is what plays notes:
while it runs, the shared envelope gate driving all three VCOs' Attack/Decay/Sustain/Release stages
(Envelope page) pulses automatically — **open for the first half of every quarter note, closed for the
second half** — at whatever tempo the BPM control (30–300 BPM) is set to. That re-triggers the
envelopes on every beat. This app takes no MIDI note input. The Play plate swaps to its held colours
while the transport runs and back to idle once it stops, the same swap Freeze and Record show while
latched or armed.

**Swing**, the slider under BPM, makes every second beat late, for a long-short shuffle. The number is how
late, as a percentage of one beat: 0 is even, about 33 makes the long beat twice the short one, and 50,
the most, makes it three times the short one. The first beat of each two stays on time, so the tempo does
not change. The envelopes and the five stepped random sources follow it; the smooth one does not. Moving
the slider takes effect when the next two beats begin. Swing is not saved in patches, and Randomize and
Reset leave it alone.

**Stop** fades all three voices out over about 50 ms whatever the Release knobs are set to, so Stop
always reads as immediate, and clears the Delay/Reverb tails once every voice has gone silent.

**Freeze** is a latch. Engaging it stops the transport and holds the envelope gate open, and keeps the
delay recirculating, so the instrument drones on with the transport stopped. Releasing Freeze returns
the transport to where it was when Freeze engaged: if it was running, the transport starts again, the
same as pressing Play; if it was already stopped, releasing only silences the drone, the same teardown
Stop triggers. Pressing Play always disarms Freeze and starts the transport.

**Record** arms a capture of what you hear, in stereo; press again to stop it. A finished recording is
offered as a file named from today's date, `YYYY-MM-DD.wav` — the standalone through a save dialog on
that name in the Documents folder, with a warning before it overwrites an existing file of the same
name; the browser build, and so the Android app, as a download. Record refuses to arm while the
transport is stopped: "Press Play before recording." shows beneath the transport buttons until Play is
pressed or a recording arms.

On the standalone a recording has no length limit. It is written to disk as it records, into the
`takes` folder inside the standalone's data folder (macOS: `~/Library/Sheaf/synth/sheaf-patch/takes`;
Windows: `%APPDATA%\Sheaf\synth\sheaf-patch\takes`), and moved to the place you choose when you save.
Cancelling the save dialog deletes the take. Quitting the app while it is recording stops the take and keeps it in the `takes` folder with its full length. A take
over 4 GB (about six hours) is saved as RF64, the large-file form of WAV, which most audio editors open.
If the disk fills, or cannot keep up with the sound, recording stops and the file you are offered
holds everything written up to then, with a note saying why. If the app crashes while recording, the
take stays in the `takes` folder too, and nothing deletes it: look there. Its length is refreshed about
once a second, so a player may end the take up to a second early. Quitting while the save dialog is open
leaves the take in the `takes` folder the same way, and quitting while the disk is stalled waits for the
disk to finish its write. Quitting while a save to another drive is still copying can leave a file ending in
`.saving` beside the place you chose; the take itself is still in the `takes` folder.

In the browser the recording is held in memory, as the finished WAV file, and stops itself after 60
minutes (691 MB at 48 kHz). Above 48 kHz the limit is shorter so the take still fits in 768 MiB: 34
minutes at 96 kHz and 17 at 192 kHz. It is offered at that moment with a note naming the limit it
stopped at. If the browser cannot find the memory for a take, Record refuses with "Cannot record: there
is not enough memory for a take." and the app keeps running.

### Modulation assignment

Click any parameter's encoder — a page parameter, a page's own Crispy, or Crunchy — to open
a modulation view for that one parameter. It exposes 15 modulation sources, each with its own signed
depth. A depth of 0 means that source is off for this parameter. The parameter's own knob sets its
centre; each source moves the target away from that centre, scaled by that source's own signed depth.
The Random S&H, VCO Audio, Noise and External Audio sources swing it both ways. The four EF sources
push it one way only, further the louder the signal they follow, so a silent one leaves the target at
its centre. Several sources' swings sum together, clamped to the control's own travel. Turning a depth past its
centre position inverts which way that source pushes. Clicking one of those depth's own encoder drills
further in, to a modulation view for that depth, up to three levels deep in all. Click the parameter's
encoder again, or the back target in the corner, to go up exactly one level — from the deepest level
this returns to the level above it, not out of the modulation view entirely. Pressing the currently
viewed page's own sidebar button leaves every level at once, back to that page's top-level parameter
grid. (While Random Hold is on, a page button randomizes instead; see Randomize.)

The view fills the same 4×4 grid the parameters use: 15 sources and, in the last slot, the way back
out.

| | | | |
|---|---|---|---|
| Random S&H 1 | Random S&H 2 | Random S&H 3 | Random S&H 4 |
| Random S&H 5 | Random S&H 6 | VCO1 Audio | VCO2 Audio |
| VCO3 Audio | VCO1 EF | VCO2 EF | VCO3 EF |
| Noise | External Audio | External Audio EF | **[Back]** |

The six Random S&H sources are random values ordered so that each one lands on an extreme value less
often than the one before it:

- **Random S&H 1** takes a fresh value three times per quarter note, nearly always at the top or bottom
  of its range (about one step in sixteen rests at the centre), and moves to it instantly.
- **Random S&H 2** steps twice per quarter note, taking a fresh value on half its steps and repeating a
  held one on the rest; values favour the extremes and snap to five levels; each step smooths over
  about 5 ms.
- **Random S&H 3** steps once per quarter note through eight held values in random order, snapped to
  eight levels; each step smooths over about 20 ms.
- **Random S&H 4** steps once per two quarter notes through a four-bar phrase of eight held values,
  skipping to a random one on half its steps; values are unsnapped and lean slightly outward; each step
  smooths over about 100 ms.
- **Random S&H 5** steps once per four quarter notes through an eight-bar phrase in order, with a stray
  jump about once in fifty steps; values hug the centre; each step smooths over about 200 ms.
- **Random S&H 6** glides to a new value near the centre once every sixteen quarter notes, holding
  still for two thirds of that time and gliding for the rest.

Randomize All redraws the held values of the five stepped sources, and every launch starts them from a
different set. The VCO Audio sources are each oscillator's raw signal at audio rate. The VCO EF sources follow each oscillator's level after
its Envelope-page envelope, before Balance, Drive and Filter, so they rise on each beat's envelope gate
and fall back between beats. While the transport is stopped, Freeze included, they hold the level they
had when it stopped. Noise is broadband.

External Audio and External Audio EF carry signal once an external input is connected — see Audio configuration and
MIDI controllers, below, for how each host connects one. Until then External Audio holds at 0.5 and
its envelope follower at 0.0, so neither one modulates anything.

**Crispy and Crunchy are the two exceptions to the signed, both-ways law above.** For these two controls
only, every one of the 15 sources only ever pushes toward its own positive amount — never the signed,
both-ways swing the rest of this section describes, and never a subtraction. Modulation on these two
controls crossfades with the knob rather than adding on top of it: as more depth is assigned, the knob's
own contribution shrinks and the source's own value counts for more, so the result can land below the
knob's own setting well before full depth — something modulation never does elsewhere in this section. At
full depth on a single active source, the knob's own contribution reaches zero and the result is exactly
that source's own value. That is what keeps modulation audible even with the knob turned all the way up —
a plain add-on-top would leave no room left once the knob reached the top, which is why this pair works
differently from the rest of this section. Below full depth, a source that swings both
ways everywhere else still shows up here only on its positive side: a Random S&H, VCO Audio, Noise or
External Audio source sitting at its own resting value still moves Crispy or Crunchy's amount, where that
same source at that same resting value contributes nothing to a page parameter. The depth knob itself
runs one-sided, from off to full, with no inverting half. Turning it left of off stops there and goes no
further — a hard floor, not a dead zone that merely stops having an effect once you reach it.

### Randomize

Three randomize controls with different scopes.

**Randomize All** randomizes every page parameter in every page, plus their first-level modulation
depths, and randomizes the Crispy value of about two of the six pages: two is the likeliest number, each
step up or down from two is half as likely, and all six together come up about once in 43 presses. It never touches
Crunchy, and it does not descend into a depth's own sub-depths. Pressed while a modulation view is
open, it instead randomizes that parameter's depths and, where another level is available, the
depths inside those that are nonzero. In this view, each reached parameter draws at least one source when any source is connected.
Holding a gesture's Hold Gesture Select button gives the randomization to that gesture (see Gestures).
While a Gesture Pad or Record Gesture button is recording, one press of either Randomize button records the
whole result in the gesture, and the patch's own settings return when recording ends. Another press in the
same recording replaces what the last one drew. The depths a gesture recorded show their modulation badges
only while the gesture is on, even partway, and a Randomize pressed while it is off leaves them as they are. The held steps of the
stepped random sources are not part of it: Randomize All still changes those for good.

**Randomize Page** randomizes exactly what is on screen: on a parameter page, that page's values
including its own Crispy and no depths; in a modulation view, that view's depths only.

**Random Hold** is a switch: press it to turn it on, and again to turn it off. Its colours are swapped while
it is on. While it is on:

- Pressing a knob gives it a new value and new modulation, one to three levels deep, in place of all the
  modulation it had. Two levels is the most likely (50% of presses); one level comes up 18% of the time and
  three levels 32%. Crunchy is randomized too if it is the knob you press.
- In a modulation view, pressing a depth gives it a new amount and redraws what is under it. Levels count from
  the knob, so a depth on the first level gets up to two more under it, and one on the third gets only a new
  amount. The last cell still goes back.
- A Loop knob on the LooP page gets only a new value, and pressing it does not record.
- Pressing a page's own button is Randomize All for that page alone, without going to it: its knobs and its
  Crispy get new values, and new first-level modulation on some of its knobs replaces all the modulation they had.
  L∞P does this for the LooP page, where the Loop knobs take no modulation. Crunchy stays as it is, and so does any
  modulation on the page's Crispy. The page arrows still change pages.
- Turning a knob still turns it. While Hold Drill is held, a turn counts as a press, so it randomizes the knob.

While a Gesture Pad or Record Gesture button is recording, what a press randomizes goes into the gesture.
Whether Random Hold is on does not, and patches do not save it. With no recording in progress, a press changes the knob
and leaves its gestures as they are: while a gesture is up, the modulation it gives the knob still sounds.

On the LooP page, Randomize Page randomizes all sixteen LooP knobs and no depths. Randomize All
randomizes them too, except that it draws separately how many of the four Crispy knobs move, again about two,
along with first-level depths on Speed, Crispy and Pull; the Loop knobs take no modulation. Neither ever touches recorded loop audio or a take in progress.

Each press replaces the previous draw rather than adding to it — existing depths are cleared first, so
pressing twice does not accumulate more modulation than pressing once.

#### How many sources a randomize attaches

Each **Randomize All** press rolls a fair four-sided density die. It chooses how many
**parameters receive modulation**, across 96 of them: the 84 ordinary parameters on all six pages, and
Speed, Crispy and Pull on the four loops.
It does not increase the number of sources attached to each selected parameter.

| density | sparse | light | full | dense |
|---|---|---|---|---|
| parameters receiving modulation | 0–24 | 24–48 | 48–72 | 72–96 |

Integer boundary counts can belong to adjacent densities. The exact count is
`floor((quartile * 97 + r) / 4)`, with independent uniform `r` from 0 through 96.
Targets are selected without replacement; unselected targets' previous depths are cleared.

A page button pressed with **Random Hold** on rolls the same die over that page's knobs alone: 14 on a page,
or Speed, Crispy and Pull of the four loops, 12 in all, on the LooP page.

For each selected parameter, **two connected sources is the most likely outcome**.
Counts on either side have geometric falloff: one or three sources has half the
weight of two, four has one quarter, five one eighth, and so on. The distribution
is normalized over one through the connected-source count; with only one eligible
source, that source is used. No connected sources means no routes. Coverage,
source count and depth magnitude are independent draws.

In a modulation view, the selected parameter receives the same mode-two source
count. Below the drill cap, the density die selects how many of its actually
modulating depths receive further modulation, using the same independent source-count
law. The current view stays in place. Held gestures retain their usual edit behavior.

**Randomize Page** uses a sparse draw from zero:

| sources attached | 0 | 1 | 2 | 3 | 4 | 5 or more |
|---|---|---|---|---|---|---|
| chance | 50% | 25% | 12.5% | 6.25% | 3.125% | 3.125% |

Each next count is half as likely, up to the number of connected sources. The remaining probability
lands on that maximum count. Sources are always distinct, and only currently connected sources are
eligible — an unconnected External Audio source is never drawn.

**Random Hold** draws each knob's and depth's source count as Randomize All does. When it goes deeper,
between one and all of the depths just drawn under a knob or depth get depths of their own, each number equally likely.

#### How strong the depths are

**Randomize All** and **Random Hold** choose a base depth amount for each attached source:

| amount of full depth | 1 | 1/2 | 1/4 | 1/8 | … |
|---|---|---|---|---|---|
| chance | 50% | 25% | 12.5% | 6.25% | … |

Each further halving is half as likely. These are modulation amounts: half depth means half the
full modulation amount, rather than halfway along the depth knob's travel. Each source in each scene
gets a fresh, independent draw, independent of the press's density. Ordinary parameter depths also
choose positive or inverted direction with equal chance. Depths for Crispy and Crunchy, including
further depths inside them, use positive amounts only.

These are the base amounts before further modulation. Gestures keep their usual behavior: while
Hold Gesture Select is held, the first draw of a depth not yet in that gesture adds it at neutral;
already assigned depths receive edits through their gesture settings. A gesture being recorded takes the
drawn depth on the first draw. Gesture blending and
modulation of the depth itself can change the live amount.

**Randomize Page** draws continuous depth-control values across the available range, rather than
these halving steps: both directions for ordinary depths, and the positive range for Crispy and
Crunchy depths.

### Reset

**Reset All** on a parameter page returns the whole patch to its launch state: every page's
values, every modulation depth, every page's Crispy, and Crunchy. Pressed while a modulation
view is open, it instead returns that parameter's depths to their launch values and clears the
depths one level below them, where that level exists. Nothing outside that parameter changes.

**Reset Page** on a parameter page returns that page's values and its own Crispy to their
launch state and leaves every other page and Crunchy alone. In a modulation view, it does
what Reset All does there.

Reset All on a parameter page or the LooP page, and Reset Page on the LooP page, return the LooP knobs to their defaults, and stop every
recorded loop by putting its Speed knob in the stop band. Turn Speed out of the band to start the loop
again. Neither erases recorded loop audio, and a take in progress keeps recording.

---

## Audio configuration

### What the input does: None, Mod and Pass

You choose what Frogg3rs does with an audio input:

- **None** — no input is used. The standalone, browser and Android apps start here each time they open,
  and don't ask for a microphone or open one until you choose Mod or Pass.
- **Mod** — the input steers the instrument without being heard: it drives the External Audio and
  External Audio EF modulation sources (Global controls, above), and nothing else.
- **Pass** — the input is heard, played through the instrument the way Froggers Guitar does it: mostly
  the dry input, plus the input ring-modulated against the three VCOs, all through Drive, Filter, Delay
  and Reverb. While you play, the VCOs are heard only in that ring mod. When the input goes quiet, the plain
  VCOs come in instead, as in None, until you play again. With the transport stopped they are silent, unless
  Freeze is holding them. The input takes over above about -54 dB and gives way below about -60 dB, so a
  quieter input is not heard, and steady noise louder than -60 dB can keep the plain VCOs out once you have
  played. A microphone that hears the speakers makes the VCOs cut in and out: use headphones, or stop the
  transport. The
  Envelope page shapes how much ring you hear, and the Ringmod knobs still color the VCOs the input rings
  against. External Audio and External Audio EF show as disconnected and do nothing in Pass. Pass plays
  the input whether or not the transport is running, and Stop leaves Delay and Reverb tails ringing.
  Drive and Filter change the input's tone without making it much louder. A quiet input is turned up before it
  reaches them, by up to 12 dB, so that a note played at a healthy level is about as loud as the VCOs. A phone's own
  microphone is not turned up, since it would howl sooner: on a phone, choose the USB, wired or Bluetooth input by name
  on the Audio I/O page to have it turned up.
  The scope draws the input as a white line, after it is turned up.

**Feedback in Pass.** With a built-in microphone and speakers — a phone or a laptop — Pass hears itself
and howls, a laptop the more so because its input is turned up. Use headphones, or an audio interface with a line or instrument input. As a safety net, Pass
silences the input when its level stays high without a break for about a twentieth of a second, the way
a howl does; it lets the input back in after a second of quiet, and each time it has to step in again it
waits twice as long, up to about half a minute. Choosing Pass again starts it over. A long, loud held
note can trip it too.

### Standalone

An **Audio I/O** page (reached from the app's sidebar) offers an **Output device** selector and a
**Use input as** selector for None, Mod or Pass (above), which starts at None each time the app opens; it
is separate from the Audio parameter page. Choosing Mod or Pass opens the input device you used last and
shows an **Input device** selector beneath, plus a **Retry Input** button if capture fails; going back to
None closes the device and remembers it. The input is the device's first two channels mixed down to mono, so an
instrument plugged into either one is heard. An **Engine rate** selector on the same page matters only when the
audio device runs faster than 48 kHz: **Match device** (the default) runs the sound engine at the device's own
rate, which costs more processing the faster the device runs, and **Up to 48 kHz** keeps the engine at or below
48 kHz, for a device faster than 48 kHz that can't keep up; the change applies at once, and the choice is remembered. A
**Controllers** page maps an external MIDI controller to this app's own controls; see MIDI controllers, below. A **Sync** page offers **Send clock**, **Receive clock**, **Send transport** and
**Receive transport** toggles and a **PPQN** field 1–960; Receive clock and Receive transport slave
the transport to incoming MIDI clock, and while slaved, the BPM control (Global controls, above)
becomes a read-only status display instead of an editable slider.

### Plugin (VST3 / AU)

The DAW owns audio devices, transport and tempo. The plugin editor renders the same parameter/
modulation surface the standalone and browser builds show, with a sidebar holding **Controllers** and
**File**; there is no Audio I/O, Sync or load-readout page, because the DAW already owns what each of
those would control. A **?** button sits in the sidebar column below File.

**Transport and tempo** follow the host. The plugin's own surface shows only Freeze (labeled "FREEZE")
where the standalone shows Play, Stop, Freeze, and Record. A controller button mapped to Play, Stop or
Record does nothing in the plugin; only the host's own transport starts and stops the instrument.
Freeze — from the plugin's own surface, its host parameter, or a controller — stops the instrument, and
releasing it returns the transport to where it was when Freeze engaged, the same as in the standalone
(Transport and the envelope gate, above). Whenever the host reports a tempo, the BPM control becomes a
read-only display, "BPM `<value>` (external clock)", the same display the standalone shows while slaved
to incoming MIDI clock. Live always reports a tempo, so this holds for every Frogg3rs plugin instance: a
control mapped on the plugin's own Controllers page — a shifted Crispy turn on the Twister (MIDI Fighter
Twister, below), the APC40 mkII's master fader (Akai APC40 mkII (Generic), below), or any other control
mapped to the BPM action — does nothing there, because a plugin cannot set its host's tempo. To change
the tempo from a controller, map that control to Live's own tempo control through Live's MIDI mapping
instead (Remote switch on, above). Swing is not part of the host's tempo, so it still works in the plugin: move
it with its slider, a mapped control or its host parameter. The DAW project saves it.

**Controllers** works as it does in the standalone (MIDI controllers, below): each row opens its own
MIDI input and output ports directly, the same way a standalone row does, so a controller reaches the
instrument without going through the host's MIDI track. Encoders follow the shown page and drill level,
buttons do their jobs, and feedback and reconnect-on-replug work the same way.

To set up a controller in Ableton Live 12: open Settings (Cmd-comma), the Link, Tempo & MIDI tab; in MIDI
Ports, set the controller's input and output **Track**, **Sync** and **Remote** switches off; set up the
controller as its own subsection below describes; if it is also set as a Control Surface, set that to
None; then insert Frogg3rs on a MIDI track. DAW MIDI-learn onto a host parameter (below) instead needs
that port's **Remote** switch on; with the switch on, a control that a Live mapping and a controller row
both map moves both targets.

**Host parameters.** Every parameter — each page's 14 page parameters, its own Crispy, the one shared
Crunchy, Freeze, and Swing — is exposed to the host as a standard automatable plugin parameter, so a DAW's own
MIDI-learn/CC-mapping targets one of these the same way it would target any other plugin parameter. The
plugin's own controller rows are the only route a controller reaches the instrument through; the host's
MIDI buffer is accepted but never read for this.

**Input audio** is opt-in. The plugin has one optional stereo input bus, disabled until the host routes
into it. On the plugin's own surface, an **IN:** button beside Freeze steps through **None** (the
default), **Mod** and **Pass** (What the input does, above); either of the last two mixes whatever the
host routes in down to mono. Choosing Mod is what connects External Audio and External Audio EF — routing
the DAW's bus into the plugin is not itself enough. In Ableton Live, the input appears as the plug-in's sidechain: pick the source track in
the sidechain section on the left of the Frogg3rs device. Like every modulation source, External Audio
moves only while the transport is playing.

**File** works on the standalone's own patches folder: the patches listed here, and any patch saved here,
are the standalone's. Load applies a patch's sound and controller setup to this instance only, and no
File page action writes the standalone's runtime configuration. The File page, not a host preset, carries
a setup between instances — Live's Save as Default Configuration does not save one.

A newly inserted plugin instance reads none of the standalone's saved patches or configuration: it opens
at the default patch, with no controller rows and no current patch, whatever the standalone has saved or
opened.

**Saving.** The DAW project keeps this instance's parameter values, IN: choice, controller rows and the
File page's current patch; reopening the project returns all of it, and each row's ports reopen and its
feedback is sent again. A new instance always starts with no controller rows and no current patch, never
a previous instance's. Save the Live Set after changing the controller setup: the VST3 tells Live its
state changed, so Live offers to save it; the AU never asks.

### Browser build

The transport runs on its own internal clock, the same as the standalone (Play, Stop, Record, and an
editable BPM slider). Audio input needs the browser's own microphone permission. The browser asks for it
when you set **Use input as** to Mod or Pass on the Audio I/O page; if you refuse, **Allow Microphone**
asks again. Nothing is captured, and External Audio stays silent, until it is granted and an **Input
device** is chosen. A stopped recording downloads as `YYYY-MM-DD.wav`.

On a phone, the screen stays on while the sound is running, so it does not fall asleep on you mid-patch;
the power button still locks it.

### Android app

The Android app is the browser build (Browser build, above), installed from Chrome, so everything there
applies: Chrome asks for the microphone when you choose Mod or Pass, a stopped recording downloads as
`YYYY-MM-DD.wav` (a recording stops itself after 60 minutes, as in the browser, and sooner above 48 kHz), and the screen stays on while the sound is running. Installed, it opens full screen
with no browser bar. It keeps playing if you lock the phone. If you choose Pass with the phone's own
microphone and speaker, expect feedback (Feedback in Pass, above).

---

## MIDI controllers

### Overview

The Controllers page exists in the standalone, browser, Android and plugin builds; the Plugin subsection above
covers what differs there (a controller button mapped to Play, Stop or Record does nothing, and a
controller reaches the instrument through its own ports, never the host's MIDI track). "Available
controllers" lists each connected device that no row uses and that a preset recognizes
by its port names, together with every preset that matches it — an Akai APC40 mkII reads as one
device offering both **Akai APC40 mkII (Generic)** and **Akai APC40 mkII (Ableton)**. Every other
connected port that no row uses is listed as "Other inputs" or "Other outputs": a port no preset recognizes, or a
recognized device missing its other port. When nothing is connected the block reads "No connected controller is
waiting to be set up".

Below it, the add row offers a **Preset** selector — **MIDI Fighter Twister**, **Akai APC40 mkII
(Generic)**, **Akai APC40 mkII (Ableton)**, **Launchpad X**, **Launchpad Pro MK3**, **Launchpad
Mini MK3**, **Faderfox UC4**, **The DiegoStack**, or **Custom** — and an **Add** button. The selector starts on the first
waiting device's first preset, so pressing Add without touching it sets that device up in one
press. For a device more than one preset matches, such as the APC40 mkII, you pick the
preset first, and Add binds the device to whichever preset is picked. **The DiegoStack** adds three rows at
once (see The DiegoStack, below). Choosing a named preset and
pressing Add installs a new row carrying that preset's complete mapping, with its ports bound to
the matching connected device. Choosing Custom and pressing Add installs a row
named **Custom** (with a number appended when that name is taken); it carries no mappings and no
bound MIDI in/out ports, so its device reads "(none)" until a MIDI in device is bound. Rename it
from the **Name** field in the row's expanded editor, the same as any row (see Renaming, below). An
added row, from a preset or as Custom, opens with every section already open; its disclosure arrow
closes it, the same as any other row. A row keeps the identity of the preset that created it for as
long as the row exists, even after its mappings are edited by hand; if a row's mappings later
diverge from what its preset installs, a **Restore** button appears on the row, and pressing it
reinstalls the preset's mappings without renaming the row or changing its ports.

### Reading a controller row

Each row is two lines, or three while its stored mappings differ from the preset that created it.
The first line shows the disclosure arrow, the controller's name, its device label and, on a
Launchpad row, a **Model** selector holding the Launchpad model its profile records. The device
label is the preset that created the row (for example **MIDI Fighter Twister** or **Launchpad X**)
for as long as that preset still resolves; otherwise it is the MIDI input the row is bound to, or
"(none)" until one is bound. A Custom row has no preset, so it always shows this way. The second
line holds a status dot before each of the **MIDI in** and **MIDI out** port selectors, then
**Delete**. Once the row's mappings diverge from its preset, a third line appears with a sentence
saying so and **Restore**, which reinstalls the preset and discards the row's edits. A legend above
the first row names the dot colours: online, offline, not set.

While a row's device is unplugged, its **MIDI in** or **MIDI out** selector lists **(none)**,
every connected device, and the stored port's name, which stays selected. Leaving that entry
selected keeps the port, and the row reconnects when the device returns. Choosing a connected
device binds the row to it, and choosing **(none)** clears the port.

### Renaming

Open a row's editor with the disclosure arrow at its left. The editor's first line is a **Name**
field and a **Rename** button. Renaming leaves the row open with its sections as they were.

### Adding a controller

The add row at the bottom is a **Preset** selector and an **Add** button. Pressing Add without
touching the selector adds the preset the selector displays. The new row takes its preset's name,
with a number appended when that name is taken, and its ports bind to the connected device whose
port names match the chosen preset, whichever of that device's presets is picked. With no such
device its ports read "(none)".

### What can be mapped

Every front-screen control. Encoder turns (relative or absolute), encoder pushes (which drill into a
knob's modulation exactly like an on-screen press), Play, Stop, Freeze, Record, Randomize All,
Randomize Page, Random Hold (as a switch, or as **Hold Random**, on only while the button is down), Reset All, Reset Page, Page 1 to 6, Page Previous, Page Next, Scene 1 and Scene 2
(which set the scene blend to 0 and 1), the scene blend itself (an analog control), BPM (an analog
control, or a shifted encoder turn, 30 to 300; in the plugin, tempo is mapped in the DAW instead —
see Plugin, above), Swing (an analog control, or a shifted encoder turn, 0 to 50), **Hold Drill**, **Shift**, and gestures (see Gestures, below).
Buttons can be addressed by CC or by note number; analog controls by CC.

### Editing a field

Every mapping field — a channel, a CC or note number, a slot, a grid position, and so on — is
edited by typing into it, and the result is reported on the one status line at the bottom of the
page.

An edit that fails on its own terms is refused: the status line reads "Refused: " followed by the
reason, in the field's own wording (for example "last cc must be an integer 0-127"), and the field
goes back to the value it held.

A few edits are kept instead of refused outright: the typed value stays in the field and the status
line reads "Warning: " followed by the reason, but the mapping is not saved until the value is
fixed. This happens when a block's last value is set below its start, and when a grid mapping's X
or Y position is set to a cell the controller does not have.

Either way, the reason names the field, not the row it came from. With more than one row's editor
open, the status line does not say which open row the message belongs to — check each open field to
find the one holding the reported value.

### Connect messages

Every row's editor, Custom included, has a **Connect messages** section. Each entry is one SysEx
message the row sends to its MIDI out when that output connects. A preset that switches its
device into a mode installs its switch message here: **Akai APC40 mkII (Ableton)** carries
`F0 47 7F 29 60 00 04 41 09 07 01 F7`, and each Launchpad preset carries its programmer-mode
message. **Add** appends an empty message, `F0 F7`. Type a message into its **Message** field
as hex byte pairs, for example `F0 00 7F F7`. A message must be one SysEx message: `F0` first,
`F7` last, and data bytes `00` to `7F` between them. Any other entry is refused, and the stored
message stays. The **x** beside a message deletes it.

### Hold Drill

While a button mapped to Hold Drill is held, turning a knob drills into that knob's modulation
instead of changing its value (or randomizes it, while Random Hold is on), once per knob per hold; releasing the button makes every knob a plain
knob again. On an absolute knob, the first turn after release jumps to the knob's position.

### Shift

A button mapped to Shift is held rather than tapped. While it is held, any other button or encoder
turn on the same controller that has a shifted job assigned does that job instead of its ordinary
one. If Hold Drill is also held on that controller, a knob drills instead. The shifted job is set in the Shift column on the button's or turn's own row on the Controllers
page, editable per row and saved with the patch like every other mapping. If the controller is
unplugged while Shift is still held, its buttons and knobs stay shifted until Shift is pressed and
released again.

### Gestures

A gesture is a set of actions you choose, grouped into one MIDI control. Operating that
control does every action in the set.

To build one, map a button to **Hold Gesture Select** with a gesture number from 0 to 63, and map
one control to the same gesture number on an Analogs **Gestures** row. While the button is held,
turning a knob, on the controller or on screen, adds that knob to the gesture, in the scene the
blend is on (both scenes while the blend sits between them). The first turn of an endless knob, or
the first drag of an on-screen knob, only adds it and moves nothing; a control that sends absolute
positions adds the knob and sets it in the same move. From then on, every endless turn or drag of a
knob in the gesture, with the button held or not, is shared between the knob's own value and the
setting the gesture takes it to, by the gesture control's position: at the top it moves only that
setting, at the bottom only the knob. Moving the gesture's control takes every knob in the gesture
from its own value toward its setting. A Randomize pressed while the button is held adds every knob
it re-sets to the gesture. A depth not yet in the gesture is added at neutral on its first draw;
already assigned depths receive edits through their gesture settings.

A knob in a gesture shows a small grey square with the gesture's number in the lower half of its dial.
A knob in more than 16 gestures shows the first 15, then a square such as **+3** for the rest.

Four more jobs can be given to any button:

- **Gesture Pad** plays a gesture from one button. With nothing in the gesture, hold the button and turn
  knobs: they join it, and only the gesture's setting moves, not the knob's own. Let go and the knobs return.
  After that, each press switches the gesture fully on or off.
- **Record Gesture** starts recording a gesture on one tap and stops on the next. Or hold it, turn knobs and
  let go: a press in which a knob was turned stops recording when it ends. While it records, turning
  a knob changes only that gesture, wherever the gesture's control is, even if another gesture is moving the knob.
- **Hold Gesture Clear** deletes. While it is held, pressing a Gesture Pad or Record Gesture button empties
  that gesture, on any connected controller. If the controller is unplugged while the button is held, press
  the button once and let it go after plugging it back in.
- **Step Gesture Row** takes the number of the first of eight gestures. Each press turns on the next one that
  has something in it, turns off the others, and starts again after the last.

The gesture's mappings are saved with the row's other mappings. Which knobs belong to the gesture,
and the setting it takes each one to, are part of the patch: saving a patch keeps them, opening a
patch brings back the ones it was saved with, and quitting without saving loses any change to them,
like any other unsaved edit. Reset Page takes that page's knobs out of every gesture, and Reset All
on a parameter page takes every knob out. In a modulation view, the depths Reset returns to their
launch values leave their gestures too.

### MIDI Fighter Twister

The preset maps the 16 encoders (turn and push, with LED ring feedback) and the six side buttons, each
a press paired with a second job under Shift:

![The MIDI Fighter Twister's 16 encoders and six side buttons, labelled with the job each one does as the preset works](assets/manual/twister-preset.png)

![The same layout with Shift held: each side button's shifted press, Shift itself marked as held, Crunchy's knob reading Scene Blend with its push reading LooP, Crispy's knob reading BPM with its push reading Random Hold, and the knob left of Crispy reading Swing](assets/manual/twister-preset-shift.png)

| Button | Press | Shift + press |
|---|---|---|
| Left top | Page Next | Page Previous |
| Left middle | Play | Stop |
| Left bottom | Freeze | Reset Page |
| Right top | Scene 1 | Scene 2 |
| Right middle | Randomize Page | Randomize All |
| Right bottom | Shift | (none) |

Three of the sixteen encoders carry a shifted job on their turn too. Crunchy's own knob: turning it moves Crunchy
while Shift is released and moves the scene blend while Shift is held; the same turn moves Crunchy
again the moment Shift releases. Crispy's own knob: turning it moves Crispy while Shift is released
and moves the tempo while Shift is held, by the same amount whichever parameter page is on screen
(in the plugin, tempo is mapped in the DAW instead; see Plugin, above); the same turn moves Crispy
again the moment Shift releases. The knob left of Crispy: turning it while Shift is held moves Swing by 1
per click, on every page and in the plugin too; with Shift released it moves its own parameter. No other
Twister encoder turn has a shifted job.

Crunchy's push has one too: pushing Crunchy's knob while Shift is held presses L∞P, opening the LooP
page, and pressed again there returns to the page you were on. With Shift released the push opens
Crunchy's modulation as before. Pushing Crispy's knob while Shift is held turns Random Hold on or off. No other
Twister push has a shifted job.

On the LooP page the encoders hold the sixteen LooP knobs. Page Next presses **+** and Page Previous
presses **V** there, with no change to the mapping. Pushing a Loop encoder records, and pushing it twice
quickly clears that loop, as on screen. A Speed encoder's light turns red while that knob sits in the
stop band and goes back to yellow when it leaves; the ring itself still shows only the knob's position,
because the Twister cannot light chosen ring LEDs.

A Twister row whose mappings diverge from its preset shows Restore, which reinstalls the preset's
complete mapping (see Reading a controller row, above).

Utility settings the device needs, set in the Midi Fighter Utility: every encoder's sensitivity/mode to
"Enc 3FH/41H" (relative), all six side buttons to "CC Hold", and "Bank Side Buttons" unchecked, so the
side buttons keep sending CC 8 to 13 on channel 4 (channel 3 counted from 0) whatever bank the Twister
shows. CC Hold is also what lets the app see the Shift button's own release.

### Akai APC40 mkII (Generic)

The unit powers up in this mode; nothing is sent to it. Top-row track knobs 1 to 8 are encoders 1 to
8, device knobs 1 to 8 are encoders 9 to 16, SHIFT is Hold Drill, PLAY/STOP/RECORD are
Play/Stop/Record, SCENE LAUNCH 1 and 2 are Scene 1 and 2, the LEFT and RIGHT arrows are Page
Previous and Page Next, DEVICE ON/OFF is Randomize Page, DEVICE LOCK is Randomize All, CLIP/DEVICE
VIEW is Reset Page, DETAIL VIEW is Reset All, STOP ALL CLIPS is Freeze, the CLIP STOP buttons under
tracks 1 to 6 are Page 1 to 6, the crossfader is the scene blend and the master fader is BPM (in the
plugin, tempo is mapped in the DAW instead; see Plugin, above). Keep Track 1 selected: the device
knobs follow the selected track, and after pressing another Track Select button they stop reaching
encoders 9 to 16 until Track 1 is pressed again. The unit lights its own buttons in this mode.

### Akai APC40 mkII (Ableton)

The same mapping, and the app switches the unit into Ableton mode when its output connects, so the
device knobs stay on encoders 9 to 16 whatever track is selected. In this mode every button light is
controlled by the host and this app sends none, so the buttons stay dark.

### Launchpad X

The preset maps the row of round buttons above the 8x8 pad grid and the column of round buttons to
its right; the 8x8 grid itself is left unmapped. Top row, left to right: Play, Stop, Freeze, Record,
Scene 1, Scene 2, Randomize Page, Reset Page. Right column, top six buttons: Page 1 through Page 6.
The app switches the unit into programmer mode when its output connects; in that mode every pad's
light is controlled by the host and this app sends none, so the pads stay dark.

The preset matches the unit's MIDI ports, not its DAW ports. Those port names are taken from
Novation's manuals and have not been confirmed on a Launchpad X — if a connected one's MIDI in/out
read "(none)" after adding it, bind its ports by hand from the port selectors.

### Launchpad Pro MK3

The same pad map as Launchpad X, on the Pro MK3's own row of round buttons above the grid and column
beside it. The app switches the unit into programmer mode the same way when its output connects, and
its pads stay dark for the same reason. Its MIDI ports are matched the same unconfirmed way as
Launchpad X's; bind them by hand if they read "(none)".

### Launchpad Mini MK3

The 64 pads play gestures 0 to 63, counted from the top left.

- **An unlit pad is empty.** Hold it and turn knobs, on any controller or on screen: the pad turns red and the
  knobs join its gesture. The first click of an endless knob only adds it. Let go: the gesture is written and
  the knobs return.
- **A dim green pad is written.** Press it to switch its gesture on, and it turns bright green. Press it again
  to switch it off. Several can be on at once.
- **The arrows** beside the first seven rows step through that row: each press turns on the next written pad,
  turns off the others, and starts again after the last.
- **Stop/Solo/Mute**, at the bottom of that column, deletes: hold it and press the pads to empty.

The row of round buttons above the pads does the same as on Launchpad X. There are no page buttons, because the
arrows use that column; pick pages on screen or on another controller.

The app switches the unit into programmer mode when its output connects. Its MIDI port names were read
from a connected unit, so adding this preset with the Mini MK3 plugged in binds its ports; its DAW ports
are left alone.

### Faderfox UC4

Each vertical fader moves a gesture, and the button below it records that gesture. The horizontal fader blends the scenes.

| Control | Job |
|---|---|
| Vertical faders 1 to 8 | How far gestures 56 to 63 are pushed |
| Horizontal fader | Scene blend, from Scene 1 to Scene 2 |
| Green buttons 1 to 8 | Record the gesture of the fader above: hold, or tap to start and tap to stop |
| Hold encoder 5 pushed | Delete: press a green button to empty its gesture |
| Push encoder 8 | Switch Random Hold on, and again to switch it off. While it is on, press knobs on screen or on another controller to randomize them |

To record, hold a green button, turn knobs on screen or on another controller, and let go. Or tap the button,
turn the knobs, and tap it again. The fader can be anywhere while you record. The encoders' turns and the other
encoder pushes are left unmapped.

A row added from an earlier version keeps its old mappings; press its **Restore** button to get these.

The UC4's own **Shift** and **Edit** keys send no MIDI, so they cannot be mapped. The preset expects the factory
settings of setup 01, with group 1 selected for the encoders and for the faders and buttons. Holding Shift and
pressing a green button picks another fader group, and the vertical faders and green buttons then do nothing here;
holding Shift and pushing an encoder picks another encoder group, and pushes 5 and 8 then do nothing here. Hold
Shift and press the first green button, or push encoder 1, to return to group 1. A green button's light follows your finger with the factory setting; to have it stay lit while recording, set that
button's display scale to **EXt** in the unit's edit mode.

If the row's dots are green but the buttons or faders do nothing, setup 01 has probably been changed from its factory
settings. To reset it, which erases what was programmed in setup 01:

1. Hold Shift and press Edit twice. The red setup light comes on.
2. Turn encoder 1 until the display reads **SE01**.
3. Turn encoder 5 until it reads **rESc** if it does not already, then hold encoder 5 pushed until the bars on the
   display finish. Encoder 6 resets all 18 setups instead.
4. Press Edit.

The preset has been used on a real UC4 with setup 01 reset this way. If its MIDI in or out reads "(none)" after adding
it, bind the ports by hand.

### The DiegoStack

The MIDI Fighter Twister, the Launchpad Mini MK3 and the Faderfox UC4 together. **Add** creates one row for each,
bound to its own device; the row of a device that is not connected reads "(none)" until its ports are bound. A device that already has a row from the same preset keeps it, and no second one is
added. Afterwards they are ordinary rows: each can be edited, restored, renamed or deleted alone.

Hold a pad, or a green button on the UC4, and turn the Twister's knobs to record. The UC4's vertical faders and the
Launchpad's bottom row are the same eight gestures, column for column. The pad switches such a gesture fully on or off, and the fader takes over again when it is
next moved. The UC4's
horizontal fader blends the scenes.

Push encoder 8 of the UC4 to switch Random Hold on, push the Twister's knobs to randomize them one at a time, and push
encoder 8 again to switch it off. To put that in a gesture, tap a green button first, and tap it again when you are
done.

### Saving

Every change on the Controllers page is saved as it is made, and survives a relaunch without saving
a patch. A patch keeps the sound and the controller setup, and opening a patch applies both. A
relaunch reopens the patch version last opened or saved, with the controller setup as the page last
had it. After New, a relaunch starts from New's defaults. Sound changes that were never saved are
lost on relaunch.

The plugin keeps no configuration file of its own, so this does not apply to it: its project, in the
DAW, is what keeps the controller setup between sessions (Plugin, above).

---

## Audio page

Three independent oscillators. Each one's phase modulation and ring modulation run off its own
internal carrier, so nothing in this page reads another VCO's phase or output directly. Mixing is a
three-way balance. Cross-oscillator routing lives in the modulation view, where each VCO's audio-rate
output is a source (Modulation assignment, above).

**VCO1 / VCO2 / VCO3** (slots 0–2) — each VCO's pitch, mapped exponentially from 27.5 Hz (A0) at the
bottom of the knob to, at full travel, 1.76 kHz (A6) for VCO1, 880 Hz (A5) for VCO2 and 440 Hz (A4) for
VCO3. Default values land on 110 Hz, 220 Hz, and 330 Hz respectively, so a freshly launched app
already makes an audible chord. Each VCO's pitch also launches with a small
modulation depth from each of the other two VCOs' audio-rate output — six depths in all, each ±0.01 —
adding a light cross-VCO drift from the start.

**Shape 1 / Shape 2 / Shape 3** (slots 3–5) — each VCO's own waveform morph: sine at the
bottom, through saw at the middle, to square at the top, blending continuously rather than switching.
Independent per VCO.

**Ph.mod 1 / Ph.mod 2 / Ph.mod 3** (slots 6–8) — each VCO's own phase-modulation depth, driven
by that VCO's own internal sine LFO (no cross-VCO modulation). Below a small floor near 0 it's silent;
above it, it grows from a subtle vibrato into an increasingly warbly, FM-like wobble at full depth. The
size of the wobble is set here. All three VCOs' LFOs run at a fixed 2 Hz.

**Ringmod 1 / Ringmod 2 / Ringmod 3** (slots 9–11) — each VCO ring-modulates against its own
internal carrier oscillator. One knob sets the carrier and the amount
together: as it is raised, the carrier's own frequency sweeps 20 Hz–5 kHz and, at the same time, more
of the metallic ring-modulated product blends in, fully replacing the dry tone at maximum. Below a
small floor at the bottom of its travel, ring mod is off. Defaults to 0, so ring mod is off on a fresh app.

**Balance Y** (slot 12) and **Balance X** (slot 13) — the two coordinates of the oscillator mix.
Both centre defaults give equal thirds. Along the bottom edge, X crossfades VCO1 and VCO2; along the
left and right edges, Y crossfades that oscillator with VCO3. The top edge selects VCO3 alone. There
is no minimum share for an oscillator: the corners can solo one VCO.

---

## Envelope page

Per-voice Attack/Decay/Sustain/Release for each of the three VCOs, interleaved: slot = 4×VCO index +
{Attack, Decay, Sustain, Release}. So the slot order reads A1 D1 S1 R1, A2 D2 S2 R2, A3 D3 S3 R3, then
two knobs shared across all three voices.

**Attack VCO1 / Attack VCO2 / Attack VCO3** (`A1`/`A2`/`A3`, slots 0/4/8) — time for that VCO's level to
rise to full once the transport's envelope gate opens, mapped exponentially from 1 ms to 250 ms.
Defaults to the floor (fastest, essentially instant-on).

**Decay VCO1 / Decay VCO2 / Decay VCO3** (`D1`/`D2`/`D3`, slots 1/5/9) — time for that VCO's level to
fall from the Attack peak down to its Sustain level, mapped exponentially from 5 ms to 1 s.

**Sustain VCO1 / Sustain VCO2 / Sustain VCO3** (`S1`/`S2`/`S3`, slots 2/6/10) — the level held while the
gate stays open. Floored at 25%, so modulation cannot reduce it to silence, and
defaults to full level (100%), so a freshly launched app makes sound.

**Release VCO1 / Release VCO2 / Release VCO3** (`R1`/`R2`/`R3`, slots 3/7/11) — time for that VCO's
level to fall to silence once the gate closes, mapped exponentially from 5 ms to 2.5 s. Release VCO1
defaults to the floor (fastest); Release VCO2 rests at 3 o'clock (about 0.9 s) and Release VCO3 at
12 o'clock (about 110 ms). Stop always overrides this with a fast ~50 ms fade regardless of this knob's
position.

**Curve** (slot 12) — shared across all three voices. Morphs every Attack/Decay/Release ramp from a
straight line (bottom of travel, the default) toward the analog shape at the top: an attack that rises
fast and flattens into its peak, a decay or release that falls fast and lingers into its target. Across
the knob the ramp keeps roughly its length; at the top an attack reaches its peak sooner and a decay or
release settles a little later than the straight ramp. Sustain is a level rather than a ramp, so it is
unaffected.

**Grace** (slot 13) — shared across all three voices. A minimum-hold: once a note reaches
Sustain, Grace keeps it there for at least this long (0–1 s) before honoring a gate-close, so a very
short gate pulse does not cut a note off mid-way through its own Attack/Decay. At its default (0) a note
cuts to Release the instant the gate closes. Grace delays only when Release starts; Attack, Decay and
Release durations stay the same.

---

## Drive page

Signal path: an oversampled polynomial waveshaper (with a sine-fold/tanh-fuzz blend) → digital
reorganizer (bit XOR + bit-scramble) → two sample-rate reducers in series → a tone low-pass → dry/wet
Wet/Dry with an allpass Phase stage on the wet side.

Wet/Dry is the only control that switches off the whole page. Gain sets the input level driving the
waveshaper. The bit and rate reducers further down the chain act on a signal at any level, so they
still process a quiet signal.

**Wet/Dry** (slot 0) — crossfades the dry (pre-Gain) signal against the fully processed Drive
chain output. 0 = dry only, untouched by everything below and bit-for-bit identical to the input;
1 = fully wet. Unlike Delay's and Reverb's own wet/dry controls, this one is not capped: it reaches
fully wet.

The crossfade is equal-power rather than linear. That matters here more than on most mixes: the
wet path's fundamental is partly out of phase with the dry one, and which way it leans changes as
Gain moves. The worst dip across the page's range is about 1 dB.

**Gain** (slot 1) — input gain into the polynomial waveshaper (1×–5×). Higher gain pushes the
shaper into denser, more extreme harmonic territory.

**Shape** (slot 2) — recomputes the waveshaper's five polynomial coefficients along a
space-filling curve, continuously changing its harmonic character. (Distinct from the Audio page's
per-VCO waveform Shape knobs — same name, different control.)

**SRR 1** (slot 3) — first sample-rate-reducer stage. Raising the knob increases the reduction —
heavier, stair-stepped decimation; off at the bottom (the same mapping as Delay's Crush, slot 13).

**SRR 2** (slot 4) — a second, identical reducer stage running in series right after SRR 1, for a
second layer of decimation; same off-at-the-bottom mapping as SRR 1.

**XOR** (slot 5) — an 8-bit XOR mask applied to the (quantized) sample, producing bit-flip
glitching. 0 = no flip.

From roughly 0.3 to 0.7 on the knob, the mask strips about 16 dB out of everything below 1 kHz while
leaving the top octaves unchanged; overall level barely moves, and the effect is most audible when
followed by a filter. The knob is also mirror-symmetric: a setting and its opposite differ by a
polarity flip, inaudible at full wet and audible at partial Wet/Dry, where the sign sums against the
dry signal.

**Bit depth** (slot 6) — how many of the sample's low bits the digital reorganizer scrambles.
0 = untouched; higher values add progressively harsher low-bit digital noise. The knob is mapped
onto the bit counts that actually do something, so the first audible step arrives just off the
floor.

**Fuzz** (slot 7) — blends between the sine-folded wet path (bottom of travel, the default) and a
tanh-style saturator (top of travel) inside the waveshaper stage. What the blend sounds like depends
on Gain (slot 1): at Gain's default the drive stage passes the signal unchanged and neither leg adds
harmonics, so Fuzz barely changes the tone. With Gain raised, the folder at the bottom of the knob
turns nearly all of the energy into harmonics, while the saturator at the top keeps more of the
fundamental and fewer high harmonics, so the top of the knob reads cleaner than the bottom.

The blend is floored: the held-back path sits about −22 dB at either
extreme, and the two meet at −3 dB (a 50/50 blend) at the center of travel. At the default the
saturator is the held-back path.

Fuzz sets how much of the folder reaches the output; Feedback, Fold and Symmetry all work inside
that folder, and their audible reach shrinks as Fuzz rises. On a 220 Hz tone at full wet, sweeping
Symmetry end to end moves the output about 25 dB less at Fuzz's top than at Fuzz's bottom, and
Feedback and Fold are reduced the same way. See Fold, below, for what still changes there even at
Fuzz's top.

**Phase** (slot 8) — a first-order allpass filter on the wet signal, applied *before* the Wet/Dry
crossfade above. At Wet/Dry 0 this has no audible effect at all, since dry passes through unfiltered
regardless of this knob's position.

An allpass does not change level directly; what you hear from this knob is how the rotated wet
signal sums against the dry one, so its audible range depends on the material: at a partial Wet/Dry
on a bass note, the top of the travel lifts the sum by a couple of dB, while on a mid note with the
shaper driven hard, no position changes the tone measurably. The knob is mapped through the
allpass's own corner frequency, so equal turns move the audible band by comparable amounts across
the whole travel.

**Anti-alias brightness** (`Anti-alias`, slot 9) — crossfades between a clean, heavily
oversampled shaper path and a grittier one. The top of the travel — the default — is all grit,
with the clean path multiplied out of the mix entirely; the bottom is the clean path.

Turning it down removes the metallic ring that hard shaping puts on higher notes: inharmonic
partials whose pitch shifts with each semitone rather than transposing with the note, so a line
played up the keyboard changes character note to note. Measured at a 1.5 kHz tone, the clean end is
about 23 dB cleaner than the grit end.

It cleans up to roughly A6; above about 2 kHz, the harmonics that would need cleaning have already
passed the oversampled domain's own ceiling, so no filter in this path reaches them there. It has no
audible effect on a bass note, since nothing folds down there to remove. The in-band level moves a
little across the sweep: the fundamental drops about 2.5 dB from the clean end to the grit end.

At the page's own defaults, the crossfade holds its level through the middle of the travel, with the
deepest point of the sweep sitting about 0.6 dB under the quieter of the two ends; this figure is
specific to those default settings.

**Feedback** (slot 10) — the amount of the folder's own output fed back into its own input,
one sample later. At 0 (the default) the folder is a plain sine fold with no feedback. Turning it up
makes the fold resonate; the coefficient stays below the point where that resonance turns into
self-sustaining oscillation across the whole travel, so a struck note's resonance dies away once the
note does. The margin shrinks toward the top of the travel, so the ring after a note stops takes
noticeably longer to die out there than lower on the knob.

The loop wraps the folder alone, so Fuzz sets how much of it is audible: turning Fuzz up holds the
folder back behind the saturator, and Feedback's reach goes with it.

**Fold** (slot 11) — divisor inside the sine-fold stage. The divisor falls from 16× to 1× as the
knob is turned up, so more of the signal's swing wraps through the fold each cycle and fold density
rises with the knob. Every position folds; the bottom of the travel folds least.

At Fuzz's maximum the folder sits about 22 dB under the saturator, so Fold is quieter there: on a
220 Hz tone at full wet with Gain and Shape at their page defaults, every position above the bottom
of Fold's travel still changes the sound.

**Tone** (slot 12) — a low-pass filter at the end of the Drive chain, on the driven signal that
Wet/Dry mixes against the dry. Fully open at the top of travel (the default), and progressively darker as
it is turned down, to roughly an 800 Hz cutoff at the bottom.

**Symmetry** (slot 13) — shifts the folder's own input by a phase offset, bipolar around a centred
default: the middle of the travel is no offset, and the two halves skew opposite sides of the wave
to fold first. It is loudest with Fuzz low, where the folder carries most of the sound; at Fuzz's
top the same end-to-end sweep moves the output about 25 dB less.

At any Symmetry setting, silence in produces silence out. On a held or picked note, skewing which
half of the wave folds first creates a DC offset. At the page's default settings the offset stays
under two hundredths of full scale at either end of the knob's travel; at some other combinations of
Gain, Shape and Fold it grows to around three-quarters of full scale.

### "Feedback" across the instrument

Five controls carry the name Feedback, across three pages. Three of them set how much of a stage's
own output returns to that same stage's input; the other two shape Delay's repeats, the first one
included, so both are heard even with Delay's Feedback at 0:

- **Filter page, Comb feedback** — sets how much of the comb delay line's output returns to the
  comb delay line's own input.
- **Drive page, Feedback** — sets how much of the wavefolder's output returns to the wavefolder's
  own input, one sample later.
- **Delay page, Feedback** — sets how much of each repeat returns to the delay line's own input.
- **Delay page, Feedback drive** — sets how hard Delay's repeats are driven: above its center, how
  much every repeat you hear is saturated, and throughout, the gain into the loop's own saturator, up
  to the point where Feedback times that gain reaches 0.98, and past that, how sharply it bends.
- **Delay page, Feedback tone** — sets the cutoff of the low-pass every repeat passes, and with it how
  much treble each repeat keeps.

Reverb's tank runs on one feedback coefficient, and two controls set it: Decay places it between
0.1 and 0.98, and Hold moves it from wherever Decay left it toward 1, always stopping short.

---

## Filter page

Drive feeds Filter 1, then the comb, then Filter 2. Each state-variable filter has its own
linear dry-to-filtered mix. A limiter after Filter 2 contains the page's peaks before the signal
continues to Delay and Reverb. Resonance can raise level, especially when the stages reinforce.

The VCO pitch controls and Balance determine one shared tracking reference: the Balance-weighted
mean of the three pitches in semitones. Middle C (261.6 Hz, note 60) is the reference for the frequency
ranges below. Moving Balance can move this reference as well as changing the oscillator mix.

**Cutoff 1** (slot 0) — Filter 1's cutoff, 20 Hz–20 kHz exponentially before key tracking.
Defaults fully open at 20 kHz.

**Res 1** (slot 1) — resonance, Q 0.5–5.5. Raising it emphasizes the cutoff and makes the filter ring.
There is no level compensation for the resonance gain.

**Morph 1** (slot 2) — sweeps continuously from low-pass through band-pass to high-pass. Defaults to
low-pass.

**Keytrk 1** (slot 3) — how the cutoff follows the shared VCO pitch reference: −100% at the bottom,
0% at the centre default, +100% at the top. At +100%, an octave rise in that reference doubles the
cutoff; at −100%, it halves it. The filter's sample-rate limit still applies.

**Mix 1** (slot 4) — dry-to-filtered mix for Filter 1. At 0 the signal passes dry; at 1 it passes entirely
through Filter 1. The mix is linear, and differences in phase can reduce level in the middle.
Defaults to fully filtered.

**Comb delay** (slot 5) — a pure delay ahead of the comb, 1–100 ms. Shifts the comb's attack without
changing its tuning. The available delay is bounded by the buffer at the current sample rate. The time
glides to a new setting over about 20 ms, so turning or modulating it bends the pitch rather than clicking.

**Comb tune** (slot 6) — the comb's ringing pitch, 100 Hz–10 kHz at the middle-C reference. It follows
the shared VCO pitch reference one octave per octave. Tuning beyond the delay buffer's range stops
at the nearest available delay.

**Comb FB** (slot 7) — feedback, zero at the exact centre and up to ±0.95 toward either end.
Moving away from the centre lengthens the ringing; the two signs place the comb's peaks differently.

**Comb LP** (slot 8) — low-pass cutoff inside the feedback loop. Turning down darkens and damps the
repeats; turning up opens it to 20 kHz. Its lower end follows four times the tracked tune frequency,
bounded at 20 kHz.

**Comb drive** (slot 9) — gain into the comb's saturator, 0.25×–4×, unity at the centre default.
Higher values saturate the ringing more strongly. Below unity the comb can ring louder; the page's
output limiter contains its peaks.

**Cutoff 2** (slot 10) — Filter 2's peak or notch frequency, 20 Hz–20 kHz exponentially. Defaults to
20 kHz and does not follow the shared tracking reference.

**Res 2** (slot 11) — resonance, Q 0.5–5.5. Raising it narrows the peak or notch and increases the
peak's ringing. There is no resonance gain compensation.

**Morph 2** (slot 12) — sweeps continuously from a resonant peak to a notch at Cutoff 2. The middle
retains both the low and high passbands. Away from the centre frequency, gain also changes from
about −3 dB at the peak end to 0 dB at the notch end. Defaults to notch.

**Mix 2** (slot 13) — linear dry-to-filtered mix around Filter 2: 0 passes the comb output, 1 passes it
entirely through Filter 2. Phase differences can reduce level between the endpoints. Defaults fully
filtered. The open low-pass and high-frequency notch defaults can still soften upper harmonics.

---

## Delay page

A stereo delay effect, positioned after Filter and before Reverb in the audio chain.

**Wet/dry** (slot 0) — how much of the delay's wet output continues on toward Reverb. The dry signal
never drops below 30% of its own level, the same floor Reverb's own Wet/dry shares. At 0, with Send
also at its default-closed 0, the delay line is never fed and this stage is transparent.

**Send** (slot 1) — how much signal is sent into the delay line at all. At 0, this stage produces
no output — an exact bypass.

**Delay time** (slot 2) — base delay length, roughly 1 ms–2 s, exponential.

**Feedback** (slot 3) — how much of each repeat feeds back for another pass, clamped below 100%
(98% max) so repeats always eventually die out even at maximum.

**Spread** (slot 4) — sets which side of the delay is heard later, and by how much. At noon, the
default, both sides read the delay line at the Delay time, and left and right are identical. Turning it
left delays the right side; turning it right delays the left. The delay grows steadily from nothing at
noon to 0.35 of the Delay time at either end. A small turn moves the image toward the side that sounds
first, so a turn left moves it left and a turn right moves it right; further out, at Delay times long
enough, the two sides become separate echoes, first on one side, then the other. That time offset is
all Spread does: the later side's repeats come back at its longer spacing, and no level in the feedback
path changes. Near the top of Delay time (slot 2) the offset is reduced automatically so the later
side's read stays within the 2 s maximum; at the longest Delay time there is no room left, and both
sides read at 2 s.

**Freeze** (slot 5) — makes the repeats last longer and longer. At 0 the loop runs at the ordinary
Feedback (slot 3) level. Raising it lets more of each repeat feed back; at the top a held sound takes
about half a minute to fade to half its level, and what you play goes in only faintly, so it slowly takes the
held sound's place. What you play goes in at full level for the first three quarters of the travel. Toward
the top, Feedback drive, Feedback tone, Crush and Reverse still change how the held sound sounds, but stop
building up from one repeat to the next, and Shift (slot 6) and Harmony (slot 11) fade out, so it keeps its
pitch. The knob never freezes the delay for good. The Freeze button does: while it is down, the delay holds
exactly what it had caught and takes in nothing new, wherever this knob is set.

**Shift** (slot 6) — how much of each repeat is raised in pitch. At 0, the default, the repeats keep
their pitch. At the top every repeat is raised by the ratio Harmony (slot 11) sets, and because the
raised repeat feeds back, the next one is raised again: with Feedback up, the repeats climb. In
between you hear both, at a steady level. Half way up, with Feedback above about 0.7, the repeats fade
sooner than the Feedback knob alone would have them; that keeps them from building on each other and
never dying away. Raised repeats arrive up to 50 ms late. High notes pick up
an inharmonic grit, stronger in the web app and on Android than in the Mac app and plugin.

**Reverse blend** (`Reverse`, slot 7) — blends in a second, backward-travelling read of the same delay
line against the ordinary forward-reading tap. At 0 only the forward tap is heard; raising it mixes in
increasing amounts of reversed playback. At maximum the first repeat is fully reversed, and because
every pass reverses again, the repeats then alternate: reversed, forward, reversed. The backward read
works in chunks one delay time long, at every Delay time up to the 2 s maximum: each chunk is the most
recent stretch of audio in the delay line, one delay time long, played backward, and the next chunk
fades in over the last 5 ms of the one before (over its last half, for chunks under 10 ms), so the join
does not click. Left and right start each chunk at the same moment; when Spread (slot 4) delays one
side, that side's chunk is taken from audio that much older, so in the reversed playback most sounds
reach it that much earlier than the other side, the opposite of the forward repeats; a sound near the
edge of a chunk can instead land in that side's next chunk. With Spread at noon both sides play the
same audio, however Spread was set before.

**Diffusion** (slot 8) — smears each repeat through a cascade of three short allpass sections applied
once per repeat, after the feedback write and before the output limiter. At 0 this is an exact bypass;
raising it progressively blurs the sharp attack of each repeat into a smoother, more diffuse tail, up
to its maximum setting. Reverb's Density (slot 7) runs the same three-section allpass cascade,
ahead of its tank rather than on an already-repeating signal: Diffusion smooths what this page's own
repeats have already produced, Density smooths what reaches the tank in the first place.

**Feedback drive** (`FB drive`, slot 9) — how hard the repeats are driven. Below the center default it
is a gain under 1 (down to 0.25× at the bottom) on each repeat going back into the delay line, so repeats
fade sooner and stay cleaner. Above the center it saturates every repeat you hear, the first one
included, so the repeats get louder and grittier at any Feedback setting. It also raises the gain going
back into the line (up to 4×), which makes the repeats last longer, until Feedback times that gain
reaches 0.98, the most Feedback alone allows. Any travel left past that point, which happens only with
Feedback above about 0.25, bends the loop's saturator toward a hard clip instead, at most halfway
there. With Freeze at 0, the repeats always die away once you stop playing.

**Feedback tone** (`FB tone`, slot 10) — a low-pass filter on the repeats. Every repeat passes it, the
first included, so it is heard at any Feedback setting, and each pass round the loop filters again, so
successive repeats get progressively darker. Turning it down also makes the repeats quieter, because the
filter removes their treble and nothing makes up for it. Fully open at the top of travel (the default), to roughly
an 800 Hz cutoff at the bottom — the same range as the Drive page's Tone.

**Harmony** (slot 11) — the interval Shift (slot 6) raises each repeat by. It does nothing while Shift
is at 0. The knob is continuous, and these ratios sit at equal steps along it:

| Knob | 0 | 1/6 | 1/3 | centre | 2/3 | 5/6 | top |
|---|---|---|---|---|---|---|---|
| Ratio | 1 | 9/8 | 5/4 | 11/8 | 3/2 | 13/8 | 7/4 |
| Roughly | no change | whole tone | major third | between a fourth and a tritone | fifth | between a minor and a major sixth | flat minor seventh |

The default is the centre, 11/8, the eleventh harmonic. At the bottom nothing climbs, but Shift still
adds a copy up to 50 ms late, heard as a close double or a comb. High and middle notes land close to
the ratio. Low notes drift from it at any Delay time: a bass note can miss by most of a semitone at
the centre, and by more than one at the top. Below about 100 ms of Delay time every note is pulled.

**Ping-pong** (`PONG`, slot 12) — bounces the repeats between the two sides. At 0, the default, each
side's repeats stay on that side. Raising it feeds less of the incoming sound to the right side and
sends the left side's repeats there instead. At the top the incoming sound goes in on the left only: the
first repeat sounds on the left, the second on the right, the third on the left, and so on. The second
repeat reaches the right even with Feedback at 0, and a held sound comes out equally loud on both
sides.

**Crush** (slot 13) — a sample-rate reducer on the repeats. Every repeat passes it, the first included,
so it is heard at any Feedback setting, and each pass round the loop crushes again. Off at its default
of 0; the dry signal is never crushed.

---

## Reverb page

The signal reaches this page last, after Audio/Envelope, Drive, Filter, and Delay have all already
processed it.

**Wet/dry** (slot 0) — reverb mix. The dry signal never drops below 30% of its own level, even at
maximum, so it always remains audible. At 0, with Send also at its default-closed 0, the tank is
never fed and this stage is transparent.

**Send** (slot 1) — how much signal is sent into the reverb tank at all. At 0, the tank receives
nothing and this stage produces no output — an exact bypass, the same job Delay's own Send does.

**Room size** (slot 2) — sets both of the tank's internal delay-line lengths; larger room means
longer, more spacious-sounding reflections.

**Decay** (slot 3) — feedback amount inside the tank — tail length. Longer tails at higher
settings.

**Pre-delay** (slot 4) — time before the input reaches the tank at all, separating a clean dry
transient from the onset of the reverb tail. Roughly 0.02 ms up to about 85 ms at 48 kHz, the
ceiling being as much as the pre-delay line can hold; the top of the travel is far enough out to
hear the dry hit and its tail as two separate events.

**Damping** (slot 5) — a low-pass on the tank's output. Turning it up darkens the tail; turning
it down brightens it, up to roughly a 1.7 kHz cutoff at the bottom of travel. The dark end is
floored at about 150 Hz, so the tail keeps some top even at maximum.

Turning Damping up also makes the tail quieter: a low-pass filter removes energy above its corner,
so how much level is lost depends on the material. Across the full travel it costs about 10 dB on a
broad, bright source and about half a decibel on a low sine. Damping applies no automatic level
compensation; use **Send** to bring the level back up.

Line A and line B each run through their own filter with no shared state between them, so the stereo
spread Stereo width (slot 6) sets holds at every Damping setting. Damping changes the tail's tone and
level; it does not change the stereo width.

**Stereo width** (slot 6) — spread between the tank's two internal taps in the final left/right
output.

**Density** (slot 7) — decorrelates the signal before it reaches the tank, through a cascade of
three short allpass sections applied to the pre-delay tap. At 0 this is an exact bypass; raising
it progressively softens the attack of the tank's own reflections. Delay's Diffusion (slot 8) runs the
identical cascade on its own wet tap, after each repeat rather than before the tank; Density runs it
ahead of the tank instead, on the signal before the reflections start.

Raising Density trades smoothness for coloration: the early reflections lose their clean, sparse
spacing and start to sound like short, quick repeats rather than a smooth wash. Most of that change
happens early in the travel — turning the knob through roughly its first quarter already makes the
coloration clearly audible, and the rest of the travel adds progressively less on top of it.

**Mod** (slot 8) — depth of a slow sinusoidal wow on the tank's read taps, for chorus-y
movement in the tail, at a fixed rate (0.35 Hz). 0 = no movement.

**Hold** (slot 9) — pushes the tank's internal feedback coefficient close to self-oscillation,
extending the tail's sustain. At 0 it adds nothing beyond ordinary Decay.

**Tank drive** (slot 10) — pre-gain (0.25×–4×, unity at the center default) into the tank's own
feedback saturator, for more obvious saturation on the tail as it is raised.

**Grit** (slot 11) — routes the tank's feedback taps through the same bit-scramble/XOR digital
reorganizer the Drive page uses, adding digital grit to the tail. Off at 0.

**Tilt** (slot 12) — a bipolar tone control on the reverb tail, crossfading between a
darker (lowpass-emphasized) tail and a brighter (highpass-emphasized) tail around a fixed ~1 kHz
corner. The dry sound keeps its tone. No change at the center default.

**Tuned** (slot 13) — a static offset on the tank's delay-line lengths, up to ±300 samples
around whatever Room size set, tuning the tank's own resonance by hand. Zero offset at the center
default.

---

## LooP page

The LooP page records the instrument into four loops and plays them back in time with it. Open it with
the **L∞P** button beside Record (beside Freeze in the plugin). Press L∞P again to return to the page you came from (with Random Hold off; while it is on, L∞P randomizes the LooP page). The page arrows
never visit it. Loops keep playing, recording and following the tempo whichever page is on screen.

The page has four columns, one per loop. Top to bottom each column holds **Loop**, **Speed**,
**Crispy** and **Pull**, labelled with the loop's number: LOOP 1, SPEED1, CRISPY1, PULL1, and so on.
Every knob is yellow.

### Recording a loop

Press a Loop knob to start a take. The transport must be running, or Freeze on: with the transport
stopped and Freeze off, the press is refused with the same "Press Play before recording." notice Record
shows. During Freeze a take works just as it does while playing, counting beats at the tempo in force. Press it again to close the
take. The loop always lasts a whole number of beats, at least one, counted at the tempo you hear, which a
leading loop may have bent (see Pull, below): a late press drops what came after the nearest beat, and
an early press keeps recording until that beat. A take that is never closed
closes itself at 15 seconds, on the most whole beats that fit. At 120 BPM, closing a take after 2.1 or
1.9 seconds both give a 2-second, 4-beat loop.

While recording, the knob shows a red dot. Once recorded, it shows the loop's waveform, a moving white
playhead, and, while Crispy is up, the grain being played.

Pressing the Loop knob of a recorded loop silences it at once and starts a new take that replaces it.

**Clearing.** Press a Loop knob twice within 0.3 seconds to empty that loop, whatever it was doing. This
works with a mouse double click, a double tap, or a double push on a controller. The first press still
acts at once, as a single press does.

**V and +.** Where other pages have the page arrows, the LooP page has two buttons, **V** and **+**. With
V chosen, the default, a take holds the instrument alone. With + chosen, it holds the instrument and the
other three loops as you hear them, so you can bounce loops into one another. A take never holds its
own loop. The choice applies to takes started after it. A controller's Page Previous and Page Next
press V and + on this page.

### Loop: volume

Turning a Loop knob sets how loud its loop plays, from silent fully left to the level it was recorded at
fully right, the default. It takes no modulation and never changes the recording, its beats or the
tempo. However loud the four loops and the instrument are together, the app's output never goes above
the loudest the instrument can play alone.

### Speed: rate and direction

Speed plays the loop at ×1 at the centre (the default) and up to ×4 fully right. Turned left it slows
the loop, stops it in a band around a quarter of the knob's travel, then plays it in reverse, ×1 at an
eighth of the travel and ×4 fully left. Nothing jumps along the way. Two red bars on the knob mark the
stop band's edges, and on a MIDI Fighter Twister a Speed encoder's light turns red while it is in the
band.

A stopped loop is silent and does not lead the tempo, so parking a leading loop in the band hands the
tempo back to the BPM slider.

Modulation skips the band. With the knob outside it, a modulation sweep passes through the stop
without lingering. With the knob inside it, the loop stays stopped whatever modulation does. Playback
faster than ×1 is filtered so it does not alias.

### Crispy: grains

At zero, the loop plays whole. Turned up, it plays the loop as short overlapping grains. Each step
halves the grain length, from half the loop down to a 128th of it. Each grain starts from its own place
in the loop, moved on a little each pass and scrambled by the same scramble Crispy and Crunchy use on
the other pages. At low settings grains stay near their places; at full they come from anywhere. Grain
loudness is scrambled the same way, varying more as Crispy rises, and never goes above the Loop knob's
volume. A grain that reaches the end of the recording slows through a stop and finishes in the other
direction. LooP's Crispy affects only its own loop, and no other Crispy, nor Crunchy, affects it.

### Pull: follow or lead the tempo

At the centre, the default, a loop and the tempo ignore each other.

**Turned right, the loop follows.** Its playback rate moves towards the one that fits its beats to the
current tempo, with Speed still multiplying it. A loop that would need more than ×4 to keep up halves
its rate as many times as it takes to fit, so it stays on the beat at half time, quarter time or slower.

**Turned left, the loop leads.** The tempo moves towards the one at which the loop, at its current
Speed, lasts exactly its beats. The envelopes, the stepped random sources, Swing and the MIDI clock
the app sends all follow the bent tempo. The BPM slider keeps its own value, and its text adds the
loops' tempo, for example "120 BPM, loops 150". Several leading loops share the tempo, each weighted by
how far its Pull is turned. The tempo stays between 30 and 300 BPM. When no loop leads any more, the
clock eases back, never running backwards, until its beats line up again in pairs with the BPM slider's
own clock, so Swing's long and short beats stay where they were. Pressing Play always starts the clock on
the BPM slider's beat.

An empty loop neither leads nor follows, and Crispy never changes the tempo. When the tempo comes from
outside, from incoming MIDI clock or from the DAW in the plugin, loops can still follow but cannot lead.

### Transport, patches and the plugin

Stop closes any take on the whole beats it has, discarding a take shorter than one beat, silences every
loop and holds the playheads; Play resumes them. Freeze keeps
loops playing and lets them record, and a take already recording when you press Freeze carries on. Loop audio is not saved in patches; the LooP knobs are. In the plugin, each LooP knob is
a host parameter you can automate, and the session saves them.

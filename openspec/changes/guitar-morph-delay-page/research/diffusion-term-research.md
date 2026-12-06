# What "Diffusion" means on delays (Sonnet research, 2026-12-05)

Verdict: on every delay with a control named Diffusion/Diffuse whose docs define it, it is an
all-pass (reverb-style) smear that blurs transients and thickens echo density. No product uses it
for a low-pass. Low-pass/tone is always a separately named control (HighCut, Filter, Tone, Damping).

| product | control | meaning per docs | placement | separate tone control | source |
|---|---|---|---|---|---|
| Valhalla Delay | Diffusion: Amount + Size | cascaded all-passes; Amount = coefficients (softer attack, longer decay); Size = network length as % of delay time | part of delay path | LowCut/HighCut, high-cut in feedback path | valhalladsp.com/2019/06/13/valhalladelay-the-diffusion-section/ (403 to fetch; via search summaries) |
| Soundtoys EchoBoy | Diffusion | smear/density, repeats less distinct each pass | implied per repeat | Highcut/Lowcut | manualsdir.com/manuals/742023/soundtoys-echoboy.html?page=51 |
| FabFilter Timeless 3 | Diffuse | blurs delayed + feedbacked audio; reverb-like at high amounts | buffer/feedback | Filters section, in loop | fabfilter.com/help/timeless/using/effects |
| Softube Echoes | Diffusion | "diffusion all-pass filters in the feedback loop" | in loop | Tone (tilt), Low/High Cut on wet | softube.com/user-manuals/echoes |
| Minimal Audio Cluster Delay | Diffusion | reverb-like diffusion blurring the line in time | Input/Feedback/Output selectable | Highpass/Lowpass Cutoff | manual.minimal.audio/core-effects-manual/effects/cluster-delay |
| Strymon TimeLine | Smear | softens attacks, keeps full frequency response | not stated | Filter | strymon.net/product/timeline/ |
| ChowMatrix | (diffusion) | multi-stage all-pass smear — secondhand snippet only | — | — | ccrma.stanford.edu/~jatin/chowdsp/Products/ChowMatrixManual.pdf |

No diffusion control: Ableton Echo (Filter HP/LP), Red Panda Particle (LP in feedback), Cocoa Delay.
Unconfirmed: Eventide H9, Arturia Delay Eternity, Chase Bliss, Comeback Kid, Colour Copy, Volante, El Capistan.
Most detail is from fetch-tool summaries; the one verbatim quote is Softube's.

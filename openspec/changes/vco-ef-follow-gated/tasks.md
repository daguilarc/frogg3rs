## 1. Followers

- [x] 1.1 Test first, red on main: with a short VCO1 envelope (no attack, short decay, no sustain,
  no release), VCO1 EF falls below 0.05 between pulses and rises above 0.2 on them. Main measured
  0.81–0.83 throughout.
- [x] 1.2 Feed the VCO envelope followers each VCO's gated voice.
- [x] 1.3 MANUAL.md states what the EF sources follow. Check: two reader questions per changed
  sentence, answered by a context that wrote none of it.
- [x] 1.4 `make -k test`, `make test-browser-host-rate`, `openspec validate --strict`.

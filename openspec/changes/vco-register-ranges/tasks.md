## 1. Ranges

- [x] 1.1 Tests first, red against the shared range: each VCO's knob maps to 27.5 Hz at 0 and to
  1760, 880, 440 Hz at 1, exponentially, and the running oscillator advances at that rate; the
  registered defaults sound at 110, 220, 330 Hz; the VCO Audio modulation sources play in the same ranges; key tracking reads each VCO through its own range.
- [x] 1.2 Give each VCO its own top; move the defaults' knob positions to keep 110/220/330 Hz.
- [x] 1.3 MANUAL.md and QUICK_DICT.md state each VCO's range. Check: two reader questions per
  changed sentence, answered by a context that wrote none of it.
- [ ] 1.4 `make -k test`, `make test-browser-host-rate`, `openspec validate --strict`.

## ADDED Requirements

### Requirement: A new instance has state however large its starting patch is
The state the plugin prepares while it is being created SHALL hold the complete starting patch whatever its size, so that a host asking for state before the first refresh never receives none.

#### Scenario: A starting patch larger than 256 KB
- **WHEN** the starting patch needs more than 256 KB to build
- **THEN** the state the host reads holds every parameter
- Check: `app/vst/FroggersVstHostTests.cpp`, `starting_state_larger_than_256_kb_is_not_empty`.

## MODIFIED Requirements

### Requirement: Sixteen-slot encoder grid with in-place modulation swap
The surface SHALL render the active page as a sixteen-slot encoder grid indexed `0..15`, with the local Crispy control at slot index 14 and global Crunchy at slot index 15 in every page, and empty cells wherever the page has no parameter. Entering a modulation view SHALL replace the grid contents in place with the modulation detail cells, occupying the same region; it SHALL NOT open a separate window or push a new page. In this requirement "page" and "bank" mean the six pages and their banks; the LooP page has its own layout, defined by `froggers-loop-page`.

#### Scenario: Empty cells render as empty
- **WHEN** the active page uses fewer than fourteen parameter slots
- **THEN** the unused cells render as empty
- **THEN** Crispy and Crunchy still occupy slot indices 14 and 15

#### Scenario: Drill-in swaps in place
- **WHEN** the operator opens a parameter's modulation view
- **THEN** the modulation detail cells occupy the same grid region
- **THEN** the surrounding scope band and chrome remain in place

#### Scenario: Return restores the parameter grid
- **WHEN** the operator activates Target/Back from any modulation level
- **THEN** the page's parameter grid is restored in the same region

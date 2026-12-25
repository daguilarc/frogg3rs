#pragma once

// synth_froggers::FroggersUiSurface -- the app's surface layout
// (spec `specs/froggers-app-surface-layout/spec.md`), built on Sheaf's
// portable layout engine (`PortableUILayout.hpp`/`PortableUIMetrics.hpp`)
// rather than hand-rolled pixel arithmetic.
//
// Topology: sheaf supplies the class idioms but this app owns its own
// topology. This surface is declared as ONE grid -- encoders and chrome
// alike are grid citizens with cell positions, not a scope/grid region plus
// a separately auto-flowed chrome band. `FroggersCellMap` below is the
// topology, expressed as data (a 6-row-by-6-column table); the mechanism --
// how a cell becomes real geometry -- is the Sheaf idiom
// Braid 4's own app uses for its grids (`apps/braid-4/Braid4UiModel.hpp`'s
// `EmitBraid4CellGrid`/`Braid4CellLayout`): a `Column` of `Row`s, weighted
// `Extent::Weight(n)` cells (n>1 expresses a span), and Draw nodes whose
// commands are built from the RESOLVED bounds a `DrawFactory` receives, not
// from pixel math this file computes ahead of time. `EmitBraid4CellGrid`
// itself lives in an app-specific Sheaf header this app must not include
// (cross-app coupling into another app's file) -- this file writes its own
// equivalent, same convention `FroggersParseSize`/`FroggersParseFloat` below
// already follow for Braid4UiModel.hpp's parse-helper pattern.
//
// `StandardAppLayout` (`PortableUIStandardLayout.hpp`) is NOT used: it is
// Braid4's OWN topology (an empty second-visualizer slot does not collapse,
// see `StandardAppLayout::Emit` in
// External/Sheaf/projects/synth/include/synth/PortableUIStandardLayout.hpp), not a neutral scaffold, and this
// app's topology is its own, not Braid4's.
//
// Window size: the surface still resolves against
// `context->config->uiWidth/uiHeight` (a fixed, compiled-in size) rather
// than a live window extent -- making the layout track the ACTUAL window
// requires an upstream shell change (`RuntimeMainComponent::BuildTree()`
// composes the sidebar from `App::Config().uiWidth`, not a live extent, so a
// resizable surface here would desync from it). Everything internal to this
// surface is nonetheless fully declarative, so adopting a live extent later
// is a change to `FroggersPageLayout::RootBounds()`'s source, not a
// redesign.
//
// Bounds note: `synth::ui::Builder`'s Button/Slider/Toggle/
// ComboBox/TextField/StatusText node kinds take no explicit `Bounds` --
// placement comes entirely from each node's own `LayoutOptions` (`main`/
// `cross` extents), resolved by the engine against whatever region its
// container was given. Every region this surface renders -- the scope
// panel, the encoder grid, Play/Stop's plates -- is an in-flow cell with a
// declared `LayoutOptions`; the transport plates' own fixed
// `Extent::Px(28)` size (see `kTransportPlateSize`) is a
// `LayoutOptions`-expressed size too, not an `explicitBounds` out-of-flow
// declaration.
//
// Crunchy has no dedicated chrome slider: it duplicates bank slot 15, so it
// is reachable only via the encoder grid's slot 15, addressed exactly like
// any other bank parameter (Crunchy is unreachable while a modulation view
// is open, since slot 15 is then Target/Back). Crunchy (slot 15) is GLOBAL
// -- one shared `Parameter` aliased into all six banks
// (`FroggersParameters.hpp`'s `FroggersParameterModel::Init`) carrying its own
// fixed Yellow rather than the bank colour, and excluded from randomize
// dispatch (`FroggersModulation.hpp`'s `RandomizeAll`); an encoder press on it
// does what one on any other slot does. That colour already
// flows through `Parameter::UIState.color` into
// `EncoderDrawStateFromParameter` with no special-casing needed here -- this
// file's one encoder-cell code path renders slot 14 (Crispy, per-bank
// colour) and slot 15 (Crunchy, fixed Yellow) identically; the colour
// difference is data, not branching.
//
// Threading note: see FroggersAppCore.hpp's own header comment for the full
// reasoning. Every control this surface dispatches -- encoder drag, scene
// select/blend, transport Start/Stop, the eight presses (encoder press, page
// select and its two carousel arrows, Randomize All/Page, Reset All/Page)
// and the BPM slider -- is pushed onto `context_->uiBus` as a
// `synth::MessageIn`, applied on the audio thread in the order pushed by the
// same drain that applies every other message. The eight presses carry the
// app's own `FroggersCommand` number as `MessageIn::AppCommand`; the BPM
// slider carries `MessageIn::SetTempoBpmNormalized`.

#include "FroggersAppCore.hpp"

#include "synth/EncoderDraw.hpp"
#include "synth/MasterClock.hpp"
#include "synth/ParameterModulation.hpp"
#include "synth/PortableUI.hpp"
#include "synth/PortableUIBuilders.hpp"
#include "synth/PortableUIMetrics.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace synth_froggers {

namespace FroggersNodeIds {

inline constexpr const char* kRoot = "froggers.root";
// The single outer split Row (left block | right block, per FroggersCellMap
// below) and the two blocks themselves.
inline constexpr const char* kLayoutRoot = "froggers.layout.root";
inline constexpr const char* kLeftBlock = "froggers.layout.left";
inline constexpr const char* kRightBlock = "froggers.layout.right";
// The chrome block's two inner columns, emitted only in narrow mode
// (AppendLeftBlock below): the kLeftRows stack, and the column of
// Randomize/Reset buttons that sits beside it. In wide mode kLeftBlock is
// itself that stack and neither id exists.
inline constexpr const char* kLeftStack = "froggers.layout.left.stack";
inline constexpr const char* kLeftButtons = "froggers.layout.left.buttons";
// Wraps kLeftButtons and kSidebarSlot below (narrow only) so the pair can
// sit beside kLeftStack as one Row child while kLeftButtons itself keeps
// its own "ends at the last button" box -- see
// FroggersUiSurface::AppendNarrowButtonColumn()'s own comment.
inline constexpr const char* kLeftButtonsGroup = "froggers.layout.left.buttons.group";
// An empty node reserving the room below the Randomize/Reset buttons
// (narrow only), named by FroggersUiSurface::SidebarSlot() so the runtime
// places Sheaf's own sidebar there.
inline constexpr const char* kSidebarSlot = "froggers.layout.left.sidebar";

inline constexpr const char* kPlay = "froggers.transport.play";
inline constexpr const char* kStop = "froggers.transport.stop";
// The Freeze transport BUTTON's own node id -- distinct from the Freeze
// ENCODER (Delay bank slot 5, FroggersParameters.hpp), which has no id here
// because encoder cells are addressed by grid index
// (FroggersNodeIds::Encoder), not by name.
inline constexpr const char* kFreeze = "froggers.transport.freeze";
// The Record transport BUTTON's own node id -- fourth child of the
// transport row, beside Play/Stop/Freeze.
inline constexpr const char* kRecord = "froggers.transport.record";
// The label after the Record plate carrying Record's refusal text while it
// applies -- see FroggersUiSurface's transportNotice_ member.
inline constexpr const char* kTransportNotice = "froggers.transport.notice";
// The "FREEZE" text label that sits beside kFreeze -- emitted ONLY when this
// surface is attached in plugin-host mode
// (FroggersUiSurface::SetPluginHostMode(true), see that method's own
// comment); never emitted in the default/standalone/browser mode this file
// otherwise renders. Naming convention: sibling label id under the SAME
// dotted namespace as the control it labels
// (froggers.transport.freeze -> froggers.transport.freeze.label), mirroring
// the "<control>.label" form.
inline constexpr const char* kFreezeLabel = "froggers.transport.freeze.label";
// The plugin's own input-channel selection control -- a single Button, its
// own label TEXT the currently selected option (e.g. "IN: NONE"), that
// cycles to the next option on tap. Emitted ONLY in plugin-host mode (same
// gate as kFreezeLabel above), in the row space Play/Stop/Record no longer
// occupy there -- there is no standalone equivalent: the standalone's own
// input-device selector lives on Sheaf's audio runtime page, which this
// file does not render (see this file's header comment, "Where it lives is
// the only real difference from the standalone").
inline constexpr const char* kInputSelect = "froggers.transport.input";
// The LooP button beside Record, or beside Freeze where Record is absent
// (openspec/specs/froggers-loop-page).
inline constexpr const char* kLoopButton = "froggers.transport.loop";
// Row 3 of the left block (FroggersCellMap): Play | Stop | Freeze | Record.
inline constexpr const char* kTransportRow = "froggers.layout.left.transport";
// The transport cell, the plates row over the notice line.
inline constexpr const char* kTransportStack = "froggers.layout.left.transport.stack";
// Row 4 of the left block: Scene 1 | Scene 2.
inline constexpr const char* kScenesRow = "froggers.layout.left.scenes";

inline constexpr const char* kRandomizeAll = "froggers.randomize.all";
inline constexpr const char* kRandomizePage = "froggers.randomize.page";
inline constexpr const char* kRandomHold = "froggers.randomize.hold";
inline constexpr const char* kResetAll = "froggers.reset.all";
inline constexpr const char* kResetPage = "froggers.reset.page";
// Row 7 of the right block: Randomize Page | Randomize All | Random Hold.
inline constexpr const char* kRandomizeRow = "froggers.layout.right.randomize";
// Row 8, directly below Randomize: Reset Page | Reset All.
inline constexpr const char* kResetRow = "froggers.layout.right.reset";
// Row 1 of the right block: the six page-select tabs.
// The string value is a stored wire identifier (a node id a saved layout
// or test can reference) and does not follow the symbol's "Page" name.
inline constexpr const char* kPageTabsRow = "froggers.layout.right.banks";
// A dedicated header ROW, inserted between the page tabs row and the first
// encoder row -- see AppendModulationHeaderRow()'s own comment for why a
// separate row carries the drill-level indicator, and
// FroggersCellMap::RightKind::Header for its place in the topology table.
inline constexpr const char* kModulationHeader = "froggers.layout.right.header";
// Children of kModulationHeader at level 0 (the arrow pair) and level > 0
// (the title, now a distinct child rather than the row's own leaf content --
// see AppendModulationHeaderRow()'s own comment for the full child-structure
// switch).
// Both string values are stored wire identifiers -- a saved controller
// row's action string -- and do not follow the symbols' "Page" name.
inline constexpr const char* kPagePrevArrow = "froggers.bank.prev";
inline constexpr const char* kPageNextArrow = "froggers.bank.next";
inline constexpr const char* kModulationHeaderTitle = "froggers.layout.right.header.title";

inline constexpr const char* kSceneBlend = "froggers.scene.blend";
// Rows 5 to 7 of the left block: the Scene blend, BPM and Swing sliders. Each
// names itself in its own readout, beside the number.
inline constexpr const char* kSceneBlendGroup = "froggers.scene.blend.group";

inline constexpr const char* kBpm = "froggers.bpm";
inline constexpr const char* kBpmGroup = "froggers.bpm.group";

inline constexpr const char* kSwing = "froggers.swing";
inline constexpr const char* kSwingGroup = "froggers.swing.group";

inline constexpr const char* kVcoScope = "froggers.scope.vco";

// The string value is a stored wire identifier (a node id a saved layout
// or test can reference) and does not follow the function's "Page" name.
inline std::string PageButton(std::size_t bankIx) {
    return "froggers.bank." + std::to_string(bankIx);
}

// V and +, where the page arrows are on the other pages (R39).
inline constexpr const char* kLoopTakesV = "froggers.loop.takes.v";
inline constexpr const char* kLoopTakesPlus = "froggers.loop.takes.plus";
inline std::string SceneButton(std::size_t sceneIx) {
    return "froggers.scene." + std::to_string(sceneIx);
}

inline std::string Encoder(std::size_t ix) {
    return "froggers.encoder." + std::to_string(ix);
}

// One Row per 4-wide slice of the 16-slot encoder grid (rows 2-5 of the
// right block, FroggersCellMap): row 0 = slots 0-3, row 1 = slots 4-7,
// etc.
inline std::string EncoderRow(std::size_t row) {
    return "froggers.layout.right.row." + std::to_string(row);
}

}  // namespace FroggersNodeIds

namespace FroggersActions {

inline constexpr const char* kPlay = "froggers.transport.play";
inline constexpr const char* kStop = "froggers.transport.stop";
inline constexpr const char* kFreeze = "froggers.transport.freeze";
inline constexpr const char* kRecord = "froggers.transport.record";
inline constexpr const char* kRandomizeAll = "froggers.randomize.all";
inline constexpr const char* kRandomizePage = "froggers.randomize.page";
inline constexpr const char* kRandomHold = "froggers.randomize.hold";
inline constexpr const char* kResetAll = "froggers.reset.all";
inline constexpr const char* kResetPage = "froggers.reset.page";
// The string value is a stored wire identifier -- a saved controller row's
// action string -- and does not follow the symbol's "Page" name.
inline constexpr const char* kPageSelect = "froggers.bank.select";
// The secondary arrow-pair navigation beside direct page selection above --
// routed through the same single selection authority (HandleAction, not this
// file's own concern here). Both string values below are stored wire
// identifiers and do not follow the symbols' "Page" name.
inline constexpr const char* kPagePrevious = "froggers.bank.previous";
inline constexpr const char* kPageNext = "froggers.bank.next";
// Selects the LooP page; it is not one of the six and the arrows do not
// visit it.
inline constexpr const char* kLoopPage = "froggers.loop.page";
inline constexpr const char* kSceneSelect = "froggers.scene.select";
inline constexpr const char* kSceneBlend = "froggers.scene.blend";
inline constexpr const char* kBpm = "froggers.bpm";
// Sets Swing to its value, a percentage.
inline constexpr const char* kSwing = "froggers.swing";
// Moves Swing by its value, a signed count of encoder detents at
// kFroggersSwingPerDetent each.
inline constexpr const char* kSwingTurn = "froggers.swing.turn";
inline constexpr const char* kEncoderPress = "froggers.encoder.press";
inline constexpr const char* kEncoderDrag = "froggers.encoder.drag";
// Cycles the plugin's input-channel selection to the next option in the
// surface's own currently-rendered list (None -> Mod -> Pass ->
// None). See FroggersNodeIds::kInputSelect above and HandleAction's own
// branch for the exact cycle/callback mechanics.
inline constexpr const char* kInputSelect = "froggers.transport.input";
// The Audio page's "Use input as" selector (FroggersApp::AudioPageSection):
// its value is the chosen option id, "none", "mod" or "pass".
inline constexpr const char* kInputMode = "froggers.audio.input_mode";
// Dispatched by a browser shell to report its own viewport width in CSS
// px, not something this surface measures itself -- the value this
// surface's SelfSizedSurface implementation resolves its own root against
// (FroggersPageLayout::RootBounds()/FroggersUiSurface::BuildTree()). A
// width greater than zero and no more than
// FroggersPageLayout::kNarrowMaxWidth selects the narrow topology: the
// chrome and grid blocks stack in a Column instead of sitting side by side
// in a Row, and the Randomize/Reset buttons move beside the sliders in the
// chrome block rather than below the encoder grid. Zero (never reported)
// or a width above the narrow limit keeps the wide, side-by-side layout.
inline constexpr const char* kViewportWidth = "froggers.viewport.width";
// Browser-only device identity; width alone must not alter desktop spacing.
inline constexpr const char* kViewportMobileWeb = "froggers.viewport.mobile-web";

}  // namespace FroggersActions

// The BPM slider's range, shared with the MIDI catalog.
inline constexpr float kFroggersBpmMin = 30.0f;
inline constexpr float kFroggersBpmMax = 300.0f;

// The surface's own extent and design tokens. Nothing here computes a pixel
// `Bounds` for the scope/grid regions by hand -- placement comes from the
// declarative `LayoutOptions` each node carries (Bounds note above). Some
// tokens below feed layout directly (kMargin/kGap, the outer grid's own
// padding/gap); others (kScopeWidth/kScopeHeight) are consumed only by
// FroggersSurfaceTests.cpp's ratio guard, which checks the RESOLVED layout
// against them -- they remain this file's one definition of the scope's
// target proportions rather than a duplicate literal in the test.
struct FroggersPageLayout {
    static constexpr float kDefaultWidth = 900.0f;
    // A plain literal, matching `FroggersAppCore::Config().uiHeight` (see
    // that file's own comment): the window's initial height, kept in
    // hand-sync with this value, not a derived cross-check.
    //
    // Tall enough that the encoder ring does not shrink: the label band adds
    // space below each encoder rather than taking it from the ring, exactly
    // `FroggersEncoderGridLayout::kLabelBandHeight` (20px) times the 4
    // encoder rows (+80px total) -- see that struct's own comment for the
    // exact-by-construction row-height arithmetic this pays for (page
    // tabs/randomize/reset stay one row height; each encoder row alone
    // carries the extra kLabelBandHeight). `FroggersAppCore::Config()`'s own
    // `config.uiHeight` is the SAME number, hand-synced (see that file's own
    // comment on why it cannot be derived FROM this one) -- kept in sync
    // here, not verified by any cross-check test: such a test can pass even
    // when both sides are already wrong.
    static constexpr float kDefaultHeight = 712.0f;

    // The outer split Row's own padding (inset from the window edge) and the
    // gap between the left/right blocks and between each block's own stacked
    // rows.
    static constexpr float kMargin = 16.0f;
    static constexpr float kGap = 14.0f;

    // The scope reads as a wide landscape strip, not a tall portrait column
    // -- width comfortably exceeds height. The scope's cell is
    // weight-resolved against whatever window the surface builds against,
    // not sized from these pixels directly -- but FroggersSurfaceTests.cpp's
    // ratio guard checks the resolved cell against this exact baseline, so
    // these stay this file's one definition site for the target proportions
    // rather than a second copy in the test.
    static constexpr float kScopeWidth = 340.0f;
    static constexpr float kScopeHeight = 64.0f;

    // The ONE declared width for every labelled slider in the left block.
    // Scene blend and BPM would otherwise disagree: a Column sizes its
    // slider's CROSS axis (horizontal) so an undeclared width fills the
    // block, while a Row sizes its MAIN axis (horizontal) so an undeclared
    // width splits with the label instead -- two different default widths
    // for the same-looking control. Declaring one width here, read once in
    // AppendNamedSlider(), makes width a property of the control rather
    // than a side effect of which container emits it.
    //
    // Deliberately a FRACTION, not a pixel count. `Extent::Fraction(f)`
    // resolves as `contentExtent * f` (ResolveCrossExtent,
    // External/Sheaf/projects/synth/include/synth/PortableUILayout.hpp's `ResolveCrossExtent`,
    // Fraction case, with `ClampExtent` applying Min/Max), so this tracks the left block's real
    // resolved width and keeps working if that ever changes. A pixel width
    // would have to be re-tuned for each.
    //
    // Sliders are equal to each other BY CONSTRUCTION because this is the
    // single definition site, read once in AppendNamedSlider(). Do not add
    // a second per-control width: two values kept in agreement by hand is the
    // same defect `uiHeight`'s hand-sync with `kDefaultHeight` (above)
    // already carries.
    static constexpr float kSliderWidthFraction = 0.8f;

    // The narrow layout's own upper bound: a browser shell reports its
    // width in CSS px through FroggersActions::kViewportWidth, and any
    // width in (0, kNarrowMaxWidth] selects the narrow, stacked topology
    // (RootBounds()/FroggersUiSurface::BuildTree() below); zero (never
    // reported) or a width above this keeps the desktop, side-by-side one.
    static constexpr float kNarrowMaxWidth = 720.0f;

    // The narrow topology stacks the chrome block above the grid block,
    // both spanning the reported width, unlike the desktop split, which
    // sits them side by side sharing the CONFIGURED width. The four
    // constants below carry today's chrome/grid proportions forward into
    // that stack, so the stacked blocks read exactly as dense as the
    // side-by-side ones already do at this app's one compiled-in size,
    // rather than a second, independently tuned narrow design.
    //
    // Half of the configured content width, less the one gap between the
    // two blocks -- what an equal, side-by-side split gives each block
    // today.
    static constexpr float kNarrowOldHalfBlockWidth = (kDefaultWidth - 2.0f * kMargin - kGap) / 2.0f;
    // The smallest root width the narrow layout will ever build at: the
    // width whose stacked block (spanning the whole root, less margins) is
    // exactly as wide as that side-by-side half already is. Below this, a
    // reported width would only cram every control narrower than today's
    // side-by-side narrow split already allows.
    static constexpr float kNarrowMinWidth = kNarrowOldHalfBlockWidth + 2.0f * kMargin;
    // The configured content height, in full -- the grid block's own
    // height in the side-by-side split (it fills the row).
    static constexpr float kNarrowOldContentHeight = kDefaultHeight - 2.0f * kMargin;
    // The grid block's width:height ratio in that side-by-side split. The
    // stacked grid block's height, at whatever width is actually reported,
    // is this app's one derivation of "keeping today's narrow aspect
    // ratio" (ComputeNarrowBlockHeights() below).
    static constexpr float kNarrowGridAspectRatio = kNarrowOldHalfBlockWidth / kNarrowOldContentHeight;
    // The chrome block's height in the stack: what its right-hand column needs,
    // the five Randomize/Reset buttons and their gaps over the runtime
    // sidebar's 200 px. The left-hand rows have fixed heights
    // (FroggersUiSurface::LeftRowHeight()) and the scope takes the rest.
    static constexpr float kNarrowChromeHeight = 5.0f * 28.0f + 5.0f * kGap + 200.0f;
    // The narrow stack's spacing: between the chrome block's rows and between
    // the two blocks, and between the transport plates and Record's notice.
    static constexpr float kNarrowRowGap = 6.0f;
    static constexpr float kNarrowNoticeGap = 2.0f;

    // The chrome and grid blocks' own heights in the narrow, stacked
    // layout, derived from the reported (clamped) root width -- the ONE
    // definition both RootBounds() (the total root height) and
    // FroggersUiSurface::AppendLeftBlock()/AppendRightBlock() (each
    // block's own declared height) read, so the three can never
    // independently disagree about how tall a block at a given width is.
    struct NarrowBlockHeights {
        float chrome;
        float grid;
    };
    static constexpr float kModulationHeaderRowHeight = 26.0f;
    static float IntrinsicHeight(synth::ui::NodeKind kind) {
        synth::ui::Node node;
        node.kind = kind;
        return synth::ui::metrics::IntrinsicFor(node).height;
    }
    static NarrowBlockHeights ComputeNarrowBlockHeights(float rootWidth);

    // The one definition of the surface's root. `reportedWidth` is what a
    // browser shell reports through FroggersActions::kViewportWidth (0,
    // the default, means "nothing reported" -- the desktop case). Both
    // FroggersUiSurface::RootBounds() (the SelfSizedSurface interface) and
    // FroggersUiSurface::BuildTree() call this, so the bounds the runtime
    // validates the built tree against and the bounds BuildTree() actually
    // resolves against can never independently disagree.
    static synth::ui::Bounds RootBounds(const synth::AppContext* context, float reportedWidth = 0.0f) {
        if (!(reportedWidth > 0.0f) || reportedWidth > kNarrowMaxWidth) {
            const float width = context != nullptr && context->config != nullptr
                                     ? static_cast<float>(context->config->uiWidth)
                                     : kDefaultWidth;
            const float height = context != nullptr && context->config != nullptr
                                      ? static_cast<float>(context->config->uiHeight)
                                      : kDefaultHeight;
            return {0.0f, 0.0f, width, height};
        }
        const float rootWidth = std::max(reportedWidth, kNarrowMinWidth);
        const NarrowBlockHeights heights = ComputeNarrowBlockHeights(rootWidth);
        const float rootHeight = 2.0f * kMargin + heights.chrome + kNarrowRowGap + heights.grid;
        return {0.0f, 0.0f, rootWidth, rootHeight};
    }
};

// The 16-slot grid topology, slots 0-15 laid out 4x4 -- `kColumns`/`kRows`/
// `kEncoderCount` are the slot topology (static_assert-tied to
// `kFroggersSlotsPerBank`). Cells are in-flow grid cells the layout engine
// sizes (see AppendEncoderRow() below); the row/column mapping (`ix /
// kColumns`, `ix % kColumns`) is the loop shape AppendEncoderRow() below
// walks.
struct FroggersEncoderGridLayout {
    static constexpr std::size_t kColumns = 4;
    static constexpr std::size_t kRows = 4;
    static constexpr std::size_t kEncoderCount = kColumns * kRows;
    // The gap between encoder cells within a row and between encoder rows --
    // its own distinct structural role vs. `FroggersPageLayout::kGap`, which
    // separates the left/right blocks and each block's own top-level rows.
    static constexpr float kGap = 8.0f;

    // The measured value (`BuildFroggersTreeAtDefaultSize()`'s resolved
    // Encoder(0) bounds, cross-checked against `AllocateExtents`' documented
    // formula -- kRightBlock content height 600px at the pre-existing
    // 900x632 window, minus the modulation header's fixed 26px and 7
    // inter-row gaps of 14 (98), leaves 476, split 7 ways across PageTabs +
    // the 4 EncoderRows + Randomize + Reset, all Weight(1.0) at the time of
    // measurement: 476/7 = 68.0 exactly).
    //
    // VERIFIED (not eyeballed): measured directly against a built tree and
    // matches the analytic formula above bit-for-bit, so the ring math below
    // is built on a confirmed figure rather than an assumed one.
    static constexpr float kUnchangedRowHeight = 68.0f;

    // The label band strictly BELOW the ring, ~20px -- added space, not
    // space taken from the ring.
    static constexpr float kLabelBandHeight = 20.0f;

    // Each encoder row's own resolved height: the
    // ring-bearing portion (unchanged) plus the new label band. Deliberately
    // the SUM of the two constants above, never a separately hand-typed
    // literal -- AppendEncoderRow passes this as an `Extent::Weight` value
    // (not a later multiply) specifically so `AllocateExtents`
    // (`AllocateExtents`, External/Sheaf/projects/synth/include/synth/PortableUILayout.hpp)'s `remaining * weight / totalWeight`
    // resolves EXACTLY (bit-for-bit, no float rounding) at the default
    // window: `kDefaultHeight` above is chosen so that `remaining` there
    // exactly equals the total weight (PageTabs/Randomize/Reset at
    // kUnchangedRowHeight=68 each + 4 EncoderRows at kGrownRowHeight=88
    // each = 556), which makes every `remaining * weight / totalWeight`
    // division reduce to the exact input weight (a property of IEEE754
    // correctly-rounded division over exactly-representable integer
    // operands, not an approximation) -- see AppendEncoderCell's own
    // comment for how this feeds the ring's byte-identical sub-extent.
    static constexpr float kGrownRowHeight = kUnchangedRowHeight + kLabelBandHeight;
};

// Compact only the unused tab-row slack; leave chrome and encoder heights
// at their original narrow-layout sizes. Root and tree share this result.
inline FroggersPageLayout::NarrowBlockHeights FroggersPageLayout::ComputeNarrowBlockHeights(float rootWidth) {
    // The page-tabs row takes its compact height (R42), so the grid block
    // gives up the rest of the weighted row it used to have.
    const float originalGrid = (rootWidth - 2.0f * kMargin) / kNarrowGridAspectRatio;
    const float available = originalGrid - 5.0f * kGap - kModulationHeaderRowHeight;
    const float tabs = available * FroggersEncoderGridLayout::kUnchangedRowHeight /
        (FroggersEncoderGridLayout::kUnchangedRowHeight +
         FroggersEncoderGridLayout::kRows * FroggersEncoderGridLayout::kGrownRowHeight);
    return {kNarrowChromeHeight, originalGrid - (tabs - IntrinsicHeight(synth::ui::NodeKind::Button))};
}

static_assert(FroggersEncoderGridLayout::kEncoderCount == kFroggersSlotsPerBank,
              "the grid must render exactly the 16 physical encoder slots FroggersParameterModel wires up");

// The operator-approved topology, kept as PURE DATA -- no builder calls, no
// layout math -- separate from the emission code that interprets it
// (AppendLeftBlock()/AppendRightBlock() below). This stays the one
// definition site for "what goes where", including which block the five
// Randomize/Reset buttons land in at a narrow viewport (kRightRows below
// skips the Randomize/Reset rows there, and AppendLeftBlock's own narrow
// branch places the same five buttons beside the sliders instead) -- the
// narrow ROOT geometry itself (block heights, the stacked Column) is
// FroggersPageLayout's concern (kNarrowMaxWidth/kNarrowMinWidth/
// ComputeNarrowBlockHeights), since it also has to agree with
// RootBounds().
//
// The left and right columns are two INDEPENDENT stacked Columns (siblings
// under the outer split Row, AppendLeftBlock()/AppendRightBlock()), not one
// shared grid: each has its own row count and its own gap total, so a given
// row index does not land at the same y-coordinate in both (the left
// column's 6 rows split kLeftRows' weights across 5 gaps; the right column's,
// since the header row was added, splits 6 weight-units plus one
// fixed-height row across 6 gaps). The two tables below are listed side by
// side for readability, not
// because their rows align pixel-for-pixel.
//
//   LEFT (L1-L2, 6 rows, weights in kLeftRows):
//   1 | Scope (weight 1.4)
//   2 | Play | Stop
//   3 | Scene 1 | Scene 2 (weight 0.5)
//   4 | Scene blend
//   5 | BPM
//   6 | Swing
//   Rows 4 to 6 are the same shape on purpose: every slider names itself
//   in its readout, at one declared width -- see AppendNamedSlider() for
//   why.
//
//   RIGHT (E1-E4, 7 rows -- the header row added row 2, all others renumbered
//   down by one from the table before it existed):
//   1 | Page tabs x6 (span E1-E4)
//   2 | Modulation header (span E1-E4, fixed height, empty at drill level 0)
//   3 | slot 0 | slot 1 | slot 2 | slot 3
//   4 | slot 4 | slot 5 | slot 6 | slot 7
//   5 | slot 8 | slot 9 | slot 10 | slot 11
//   6 | slot 12 | slot 13 | slot 14 CRIS | slot 15 CRNC
//   7 | Randomize page | Randomize all | Random hold (a third each)
//   8 | Reset page (span 2) | Reset all (span 2)
//
//   NARROW (a phone, where FroggersUiSurface itself -- a
//   synth::ui::SelfSizedSurface, see FroggersPageLayout::RootBounds() --
//   stacks the two blocks vertically instead of placing them side by
//   side): each block spans the full reported width, rows 7 and 8 above
//   are not emitted, and their five buttons become a second column inside
//   the LEFT block, beside the Scope/Transport/Scenes/blend/BPM/Swing stack,
//   with an empty slot (FroggersNodeIds::kSidebarSlot, named by
//   FroggersUiSurface::SidebarSlot()) reserving the room below them for
//   Sheaf's own runtime sidebar:
//   L | Scope        | Randomize page
//     | Play | Stop  | Randomize all
//     | Scene 1 | 2  | Random hold
//     | Scene blend  | Reset page
//     | BPM          | Reset all
struct FroggersCellMap {
    enum class LeftKind { Scope, Transport, Scenes, SceneBlend, Bpm, Swing };
    enum class RightKind { PageTabs, Header, EncoderRow, Randomize, Reset };

    struct LeftRow {
        LeftKind kind;
        // Vertical share of the left column, in the units of kLeftRows.
        float rowWeight;
    };
    struct RightRow {
        RightKind kind;
        // Meaningful only for RightKind::EncoderRow: the first of the 4
        // consecutive encoder slot indices this row renders.
        std::size_t firstEncoderIndex;
    };
    struct ButtonCell {
        const char* id;
        const char* label;
        const char* action;
    };

    // The Transport row needs 64 px when Record's notice shows, so at the
    // 640x480 probe size, where the rows share 378 px, the weights can sum to
    // at most 5.9 times its own. The Scenes row takes half a unit because its
    // buttons are 28 px tall at any size.
    static constexpr std::array<LeftRow, 6> kLeftRows = {{
        {LeftKind::Scope, 1.4f},
        {LeftKind::Transport, 1.0f},
        {LeftKind::Scenes, 0.5f},
        {LeftKind::SceneBlend, 1.0f},
        {LeftKind::Bpm, 1.0f},
        {LeftKind::Swing, 1.0f},
    }};

    // Extent 7 -> 8 for the Reset row. This is a FIXED-extent
    // std::array, so appending a row means changing the count too, not just
    // adding an initializer.
    static constexpr std::array<RightRow, 8> kRightRows = {{
        {RightKind::PageTabs, 0},
        {RightKind::Header, 0},
        {RightKind::EncoderRow, 0},
        {RightKind::EncoderRow, 4},
        {RightKind::EncoderRow, 8},
        {RightKind::EncoderRow, 12},
        {RightKind::Randomize, 0},
        {RightKind::Reset, 0},
    }};

    // The five Randomize/Reset buttons, in operator order. ONE definition
    // site for their identity, because two layouts emit them: the wide
    // layout as a row of three and a row of two below the encoder grid, the
    // narrow layout as one column beside the sliders
    // (AppendNarrowButtonColumn).
    static constexpr std::size_t kRandomizeButtonCount = 3;
    static constexpr std::array<ButtonCell, 5> kRandomizeResetButtons = {{
        {FroggersNodeIds::kRandomizePage, "Randomize Page", FroggersActions::kRandomizePage},
        {FroggersNodeIds::kRandomizeAll, "Randomize All", FroggersActions::kRandomizeAll},
        {FroggersNodeIds::kRandomHold, "Random Hold", FroggersActions::kRandomHold},
        {FroggersNodeIds::kResetPage, "Reset Page", FroggersActions::kResetPage},
        {FroggersNodeIds::kResetAll, "Reset All", FroggersActions::kResetAll},
    }};

    // The outer split Row's weights at a WIDE viewport (L1+L2 = 2 units,
    // E1-E4 = 4 units, matching the table's 6-column width exactly). At a
    // narrow viewport the outer split is a Column, not a Row, and each
    // block's own height comes from
    // FroggersPageLayout::ComputeNarrowBlockHeights() instead of a weight
    // pair here -- see that function's own comment.
    static constexpr float kLeftBlockWeight = 2.0f;
    static constexpr float kRightBlockWeight = 4.0f;
};

// Play/Stop as coloured icons: Play is a green triangle, Stop a red square,
// each on the same neutral chrome plate. Built from exactly Sheaf's existing
// portable primitives (verified present and painted in both the JUCE and
// browser backends): `DrawCommand::FillRoundedRect` for the plate,
// `DrawCommand::FillPolygon` for the Play triangle, `DrawCommand::Fill(Bounds,
// Color)` for the Stop square. Commands are authored against the
// node-LOCAL (0,0,width,height) box (PortableUI.hpp's coordinate contract),
// which the layout engine resolves from this node's own
// `Extent::Px(kTransportPlateSize)` declaration -- the DrawFactory signature
// `vector<DrawCommand>(Bounds)` receives a 28x28 box, so this inset-fraction
// arithmetic works regardless of how that box was produced.
//
// The icon is inset to a fixed FRACTION of the plate rather than a fixed
// pixel amount so it scales with the square and lands at ~55-60% of the
// plate with even padding on all sides, and the plate uses a muted chrome
// colour (RGB 57/106/127) instead of stark white so it sits in the dark
// instrument face instead of glaring out of it.
inline constexpr synth::Color kTransportPlateColor = synth::Color::Rgb(57, 106, 127);
// Record's own glyph/armed-plate colour -- a dark red, distinct from Stop's
// plain synth::Color::Red square sharing this same row.
inline constexpr synth::Color kRecordColor = synth::Color::Rgb(139, 0, 0);
inline constexpr float kTransportIconFraction = 0.575f;  // ~55-60% of the plate
inline constexpr float kTransportPlateSize = 28.0f;      // the transport plate's fixed size, both axes

// Six builders below (Play/Stop/Freeze/Record/PagePrevArrow/PageNextArrow)
// each opened with the identical rounded-rect plate plus inset-box
// arithmetic. Factored to one shared helper -- the plate `DrawCommand` and
// the inset `Bounds` every caller derives its own glyph geometry from.
// Byte-identical output is preserved: the inset `Bounds` computed here is
// LITERALLY the same expression BuildStopDrawCommands/BuildRecordDrawCommands
// already built inline (`square`/`circleBounds` below), and the four
// polygon-glyph builders derive left/top directly from `inset.x`/`inset.y`
// (again the same expression, `bounds.x + insetX` / `bounds.y + insetY`) --
// only right/bottom move from `bounds.x + bounds.width - insetX` to
// `inset.x + inset.width`, algebraically identical and, per this file's own
// test suite (FroggersSurfaceTests.cpp's `PointsClose`/`BoundsClose`, 0.01-0.02f
// tolerance, never bit-exact), not something any test distinguishes.
struct PlateAndInsetBox {
    synth::ui::DrawCommand plate;
    synth::ui::Bounds inset;
};

inline PlateAndInsetBox BuildPlateAndInsetBox(synth::ui::Bounds bounds, synth::Color plateColor) {
    constexpr float kCornerRadius = 4.0f;
    const float insetX = bounds.width * (1.0f - kTransportIconFraction) * 0.5f;
    const float insetY = bounds.height * (1.0f - kTransportIconFraction) * 0.5f;
    return PlateAndInsetBox{
        synth::ui::DrawCommand::FillRoundedRect(bounds, kCornerRadius, plateColor),
        synth::ui::Bounds{
            bounds.x + insetX,
            bounds.y + insetY,
            std::max(0.0f, bounds.width - insetX * 2.0f),
            std::max(0.0f, bounds.height - insetY * 2.0f),
        },
    };
}

// `running` swaps the plate and glyph colours outright while the transport
// runs -- the same genuine colour EXCHANGE BuildFreezeDrawCommands' own
// `latched` and BuildRecordDrawCommands' own `armed` make, not a brightness
// bump, so the plate says whether the instrument is playing.
inline std::vector<synth::ui::DrawCommand> BuildPlayDrawCommands(synth::ui::Bounds bounds, bool running) {
    const synth::Color plateColor = running ? synth::Color::Green : kTransportPlateColor;
    const synth::Color glyphColor = running ? kTransportPlateColor : synth::Color::Green;
    std::vector<synth::ui::DrawCommand> commands;
    const PlateAndInsetBox plate = BuildPlateAndInsetBox(bounds, plateColor);
    commands.push_back(plate.plate);
    const float left = plate.inset.x;
    const float right = plate.inset.x + plate.inset.width;
    const float top = plate.inset.y;
    const float bottom = plate.inset.y + plate.inset.height;
    commands.push_back(synth::ui::DrawCommand::FillPolygon(
        {
            synth::ui::Point{left, top},
            synth::ui::Point{left, bottom},
            synth::ui::Point{right, (top + bottom) * 0.5f},
        },
        glyphColor));
    return commands;
}

inline std::vector<synth::ui::DrawCommand> BuildStopDrawCommands(synth::ui::Bounds bounds) {
    std::vector<synth::ui::DrawCommand> commands;
    const PlateAndInsetBox plate = BuildPlateAndInsetBox(bounds, kTransportPlateColor);
    commands.push_back(plate.plate);
    commands.push_back(synth::ui::DrawCommand::Fill(plate.inset, synth::Color::Red));
    return commands;
}

// Freeze, third transport plate beside Play/Stop -- same plate-plus-glyph idiom as
// BuildPlayDrawCommands/BuildStopDrawCommands above (rounded-rect plate,
// inset glyph at kTransportIconFraction). BuildPlayDrawCommands takes a
// `running` flag with the same swap-on-true shape as this function's own
// `latched`; BuildStopDrawCommands alone takes no state flag -- Stop has no
// held state, a stopped transport being Play's own idle state. A diamond
// glyph, visually distinct from Play's triangle and Stop's square.
//
// WHY A Draw NODE AND NOT A Button: `StateColourFor` renders
// `ControlStyle::selected` as `brighter(0.14f)` on
// the background and `TextColourForNode` (External/Sheaf/projects/synth/juce/PortableJuceBackend.hpp)
// branches on `enabled` only -- text colour never changes on selection, so a
// genuine colour INVERSION is not available from the library's own
// selected-state handling. A Draw node emits its own commands, so the
// inversion below is free and needs no upstream change.
//
// When `latched` is true the plate and glyph colours SWAP outright (a real
// exchange, not a brightness bump) -- this is the whole reason Freeze is a
// Draw node rather than a Button relying on `selected`.
inline std::vector<synth::ui::DrawCommand> BuildFreezeDrawCommands(synth::ui::Bounds bounds, bool latched) {
    const synth::Color plateColor = latched ? synth::Color::Cyan : kTransportPlateColor;
    const synth::Color glyphColor = latched ? kTransportPlateColor : synth::Color::Cyan;
    std::vector<synth::ui::DrawCommand> commands;
    const PlateAndInsetBox plate = BuildPlateAndInsetBox(bounds, plateColor);
    commands.push_back(plate.plate);
    const float left = plate.inset.x;
    const float right = plate.inset.x + plate.inset.width;
    const float top = plate.inset.y;
    const float bottom = plate.inset.y + plate.inset.height;
    const float midX = (left + right) * 0.5f;
    const float midY = (top + bottom) * 0.5f;
    commands.push_back(synth::ui::DrawCommand::FillPolygon(
        {
            synth::ui::Point{midX, top},
            synth::ui::Point{right, midY},
            synth::ui::Point{midX, bottom},
            synth::ui::Point{left, midY},
        },
        glyphColor));
    return commands;
}

// Record, fourth transport plate beside Play/Stop/Freeze -- same
// plate-plus-glyph idiom as BuildFreezeDrawCommands
// above (rounded-rect plate, inset glyph at kTransportIconFraction, a
// genuine colour EXCHANGE while armed, not a brightness tweak -- see that
// function's own comment for why a Draw node is what makes the exchange
// free). A filled circle glyph (DrawCommand::FillEllipse over a square inset
// box, same inset box BuildStopDrawCommands already computes for its
// square), visually distinct from Play's triangle, Stop's square, and
// Freeze's diamond. Dark red normally; armed swaps plate and glyph outright,
// same as Freeze's own cyan/plate-colour exchange.
// The LooP button: Crunchy's yellow, with the two o's replaced by the typed
// character ∞ (R1, R21). Filled while the LooP page is shown.
inline std::vector<synth::ui::DrawCommand> BuildLoopButtonDrawCommands(synth::ui::Bounds bounds, bool shown) {
    const synth::Color yellow = synth::Color::Yellow;
    std::vector<synth::ui::DrawCommand> commands;
    const synth::ui::Bounds plate{0.0f, 0.0f, bounds.width, bounds.height};
    commands.push_back(synth::ui::DrawCommand::FillRoundedRect(
        plate, bounds.height * 0.15f, shown ? synth::ScaleAlpha(yellow, 0.55f) : synth::ScaleAlpha(yellow, 0.22f)));
    commands.push_back(synth::ui::DrawCommand::StrokeRoundedRect(plate, bounds.height * 0.15f, yellow, 1.5f));
    commands.push_back(synth::ui::DrawCommand::Text(
        plate, "L\u221EP", synth::ui::TextStyle{bounds.height * 0.6f, shown ? synth::Color::White : yellow,
                                             synth::ui::TextAlign::Center}));
    return commands;
}

// V and + on the LooP page (R39): solid yellow when chosen, outlined when
// not, so the choice reads on every host.
inline std::vector<synth::ui::DrawCommand> BuildLoopTakesDrawCommands(synth::ui::Bounds bounds, const char* text,
                                                                      bool chosen) {
    const synth::Color yellow = synth::Color::Yellow;
    std::vector<synth::ui::DrawCommand> commands;
    const synth::ui::Bounds plate{0.0f, 0.0f, bounds.width, bounds.height};
    commands.push_back(synth::ui::DrawCommand::FillRoundedRect(
        plate, bounds.height * 0.2f, chosen ? yellow : synth::ScaleAlpha(yellow, 0.12f)));
    commands.push_back(synth::ui::DrawCommand::StrokeRoundedRect(plate, bounds.height * 0.2f, yellow, 1.5f));
    commands.push_back(synth::ui::DrawCommand::Text(
        plate, text, synth::ui::TextStyle{bounds.height * 0.7f, chosen ? synth::kSurfaceBackground : yellow,
                                          synth::ui::TextAlign::Center}));
    return commands;
}

inline std::vector<synth::ui::DrawCommand> BuildRecordDrawCommands(synth::ui::Bounds bounds, bool armed) {
    const synth::Color plateColor = armed ? kRecordColor : kTransportPlateColor;
    const synth::Color glyphColor = armed ? kTransportPlateColor : kRecordColor;
    std::vector<synth::ui::DrawCommand> commands;
    const PlateAndInsetBox plate = BuildPlateAndInsetBox(bounds, plateColor);
    commands.push_back(plate.plate);
    commands.push_back(synth::ui::DrawCommand::FillEllipse(plate.inset, glyphColor));
    return commands;
}

// The page-carousel back/forward arrow pair, AppendModulationHeaderRow's
// level-0 children. Same
// plate-plus-glyph idiom as the four builders above (rounded-rect plate,
// glyph inset at `kTransportIconFraction`) -- but plain triangles with no
// state to invert (no latched/armed toggle, unlike Freeze/Record), so no
// second colour-swapped variant is needed. The plate colour is
// `kTransportPlateColor`, the SAME neutral chrome colour every transport
// plate above uses; the glyph is `synth::Color::White`, matching the header
// band's own title text colour (`kModulationHeaderTextStyle`,
// AppendModulationHeaderRow's own comment) rather than any one transport
// plate's glyph colour -- Play/Stop/Freeze/Record's glyph colours
// (Green/Red/Cyan/dark-red) each encode that control's own state semantics,
// which this plain nav pair does not carry.
//
// The forward glyph (BuildPageNextArrowDrawCommands) is the exact same
// apex-right triangle shape as BuildPlayDrawCommands' own glyph above,
// reused verbatim; the back glyph (BuildPagePrevArrowDrawCommands) mirrors
// it (apex left, base right).
inline std::vector<synth::ui::DrawCommand> BuildPagePrevArrowDrawCommands(synth::ui::Bounds bounds) {
    std::vector<synth::ui::DrawCommand> commands;
    const PlateAndInsetBox plate = BuildPlateAndInsetBox(bounds, kTransportPlateColor);
    commands.push_back(plate.plate);
    const float left = plate.inset.x;
    const float right = plate.inset.x + plate.inset.width;
    const float top = plate.inset.y;
    const float bottom = plate.inset.y + plate.inset.height;
    commands.push_back(synth::ui::DrawCommand::FillPolygon(
        {
            synth::ui::Point{right, top},
            synth::ui::Point{right, bottom},
            synth::ui::Point{left, (top + bottom) * 0.5f},
        },
        synth::Color::White));
    return commands;
}

inline std::vector<synth::ui::DrawCommand> BuildPageNextArrowDrawCommands(synth::ui::Bounds bounds) {
    std::vector<synth::ui::DrawCommand> commands;
    const PlateAndInsetBox plate = BuildPlateAndInsetBox(bounds, kTransportPlateColor);
    commands.push_back(plate.plate);
    const float left = plate.inset.x;
    const float right = plate.inset.x + plate.inset.width;
    const float top = plate.inset.y;
    const float bottom = plate.inset.y + plate.inset.height;
    commands.push_back(synth::ui::DrawCommand::FillPolygon(
        {
            synth::ui::Point{left, top},
            synth::ui::Point{left, bottom},
            synth::ui::Point{right, (top + bottom) * 0.5f},
        },
        synth::Color::White));
    return commands;
}

// Small parse helpers (own implementation, following Braid4UiModel.hpp's
// ParseSize/ParseFloat *pattern* -- this ports the pattern, not the
// implementation: Braid4UiModel.hpp itself belongs to Sheaf's braid-4 app
// under External/Sheaf).
// FroggersTransportIsRunning() and FroggersExternallyClocked() live in
// FroggersAppCore.hpp (ArmRecording() needs the former too); this file
// reads the transport state and clock-slaving state through them only.
inline std::size_t FroggersParseSize(const std::string& value, std::size_t fallback) {
    if (value.empty()) {
        return fallback;
    }
    try {
        std::size_t consumed = 0;
        const unsigned long parsed = std::stoul(value, &consumed, 10);
        return consumed == value.size() ? static_cast<std::size_t>(parsed) : fallback;
    } catch (...) {
        return fallback;
    }
}

inline float FroggersParseFloat(const std::string& value, float fallback) {
    if (value.empty()) {
        return fallback;
    }
    try {
        std::size_t consumed = 0;
        const float parsed = std::stof(value, &consumed);
        return consumed == value.size() ? parsed : fallback;
    } catch (...) {
        return fallback;
    }
}

// Encoder drag actions carry both the grid position and the delta, encoded
// as "position:delta" (no separate slotIx field -- unlike Braid4, this app
// has exactly one BankSlot, always slot 0).
inline std::string FormatFroggersEncoderDrag(std::size_t position, float delta) {
    return std::to_string(position) + ":" + std::to_string(delta);
}

inline bool ParseFroggersEncoderDrag(const std::string& value, std::size_t& position, float& delta) {
    const std::size_t separator = value.find(':');
    if (separator == std::string::npos) {
        return false;
    }
    const std::size_t parsedPosition =
        FroggersParseSize(value.substr(0, separator), std::numeric_limits<std::size_t>::max());
    const float parsedDelta =
        FroggersParseFloat(value.substr(separator + 1), std::numeric_limits<float>::quiet_NaN());
    if (parsedPosition == std::numeric_limits<std::size_t>::max() || !std::isfinite(parsedDelta)) {
        return false;
    }
    position = parsedPosition;
    delta = parsedDelta;
    return true;
}

inline std::string FormatFroggersBpm(double bpm) {
    std::ostringstream oss;
    oss.precision(1);
    oss << std::fixed << bpm;
    return oss.str();
}

// The label actually RENDERED in each encoder cell, kept deliberately
// SEPARATE from `FroggersParamSpec::name`/`shortName`
// (FroggersParameters.hpp): the approved rendering here wins for RENDERING
// ONLY -- the seven marked shortenings below (e.g. "Comb feedback" -> "Comb
// FB") must not rename the REGISTERED parameter, whose `name`/`shortName`
// stay load-bearing for ParameterManager's own name space and other
// consumers. Indexed [bankIx][slot] for slots 0-13, in
// `FroggersBankLayouts()`'s own bank order (FroggersBankId::Audio=0 ...
// Reverb=5); the Envelope row (index 1) uses its canonical short forms
// verbatim (short names are acceptable there), every other row is the
// readable long name except the seven marked shortenings, called out per
// row below. Slots 14/15 (Crispy/Crunchy) are handled by
// `FroggersApprovedGlobalLabel` below, not this table -- they are not
// per-bank `FroggersParamSpec` entries (Crispy is six separate per-bank
// Parameter objects that all render the same word; Crunchy is one shared
// Parameter across all six banks).
inline const std::array<std::array<const char*, kFroggersParamsPerBank>, kFroggersPageCount>&
FroggersApprovedLabels() {
    static const std::array<std::array<const char*, kFroggersParamsPerBank>, kFroggersPageCount> labels{{
        {{"VCO1", "VCO2", "VCO3", "Shape 1", "Shape 2", "Shape 3", "Ph.mod 1", "Ph.mod 2", "Ph.mod 3",
          "Ringmod 1", "Ringmod 2", "Ringmod 3", "Balance Y", "Balance X"}},
        // Envelope -- canonical short forms, not a truncation: the short
        // form IS the name here.
        {{"A1", "D1", "S1", "R1", "A2", "D2", "S2", "R2", "A3", "D3", "S3", "R3", "Curve", "Grace"}},
        // Filter -- slot 5 shortened ("Comb feedback" -> "Comb FB").
        {{"Cutoff 1", "Res 1", "Morph 1", "Keytrk 1", "Mix 1", "Comb delay", "Comb tune", "Comb FB", "Comb LP", "Comb drive", "Cutoff 2", "Res 2", "Morph 2", "Mix 2"}},
        // Drive -- slot 9 shortened ("Anti-alias brightness" -> "Anti-alias").
        // Slots 10 and 13 render their full registered names ("Feedback",
        // "Symmetry") verbatim, same as every other unshortened slot on
        // this row.
        {{"Wet/Dry", "Gain", "Shape", "SRR 1", "SRR 2", "XOR", "Bit depth", "Fuzz", "Phase",
          "Anti-alias", "Feedback", "Fold", "Tone", "Symmetry"}},
        // Delay -- slot 7 ("Reverse blend" -> "Reverse"), slot 9
        // ("Feedback drive" -> "FB drive"), slot 10 ("Feedback tone" ->
        // "FB tone"), slot 12 ("Ping-pong" -> "PONG", the owner's label).
        {{"Wet/dry", "Send", "Delay time", "Feedback", "Spread", "Freeze", "Shift",
          "Reverse", "Diffusion", "FB drive", "FB tone", "Harmony", "PONG", "Crush"}},
        // Reverb -- no shortenings.
        {{"Wet/dry", "Send", "Room size", "Decay", "Pre-delay", "Damping", "Stereo width",
          "Density", "Mod", "Hold", "Tank drive", "Grit", "Tilt", "Tuned"}},
    }};
    return labels;
}

// labels.md's "Global" row: one rendered word regardless of which bank's
// local Crispy this is (all six read the same word; Crunchy is the one
// shared Parameter). Deliberately independent of Crunchy's registered
// `shortName` ("Crnchy", FroggersParameters.hpp) -- labels.md wins for
// RENDERING, per this table's own header comment.
inline const char* FroggersApprovedGlobalLabel(std::size_t slot) {
    return slot == kFroggersCrispySlot ? "Crispy" : "Crunchy";
}

// The single-row 14-segment label grid's column count, sized to hold the
// longest approved label. Verified (not assumed) by FroggersSurfaceTests.cpp's
// own
// `every_approved_label_fits_the_single_row_grid`: the longest of all 86
// entries in `FroggersApprovedLabels()`/`FroggersApprovedGlobalLabel` is
// "Stereo width" (Delay slot 4 and Reverb slot 6), 12 characters including
// the space.
inline constexpr int kApprovedLabelGridColumns = 12;

// Builds the single-row 14-segment label block for one encoder cell's label
// band -- ONE function, called from AppendEncoderCell's own Draw lambda AND
// directly from FroggersSurfaceTests.cpp's verbatim/non-intersection guards,
// so those tests compare against the exact commands production emits, not a
// second hand-written copy of this centering/padding arithmetic. `label` is
// uppercased here (the display is uppercase-only) and centered by
// left-padding with spaces to `columns` -- `BuildFourteenSegmentCommands`
// (EncoderDraw.hpp) already
// left-aligns and pads the TRAILING side with spaces on its own, so
// centering only needs the leading pad computed here.
inline std::vector<synth::ui::DrawCommand> BuildEncoderLabelRowCommands(std::string_view label,
                                                                        synth::ui::Bounds rowBounds,
                                                                        synth::Color onColor,
                                                                        synth::Color offColor, int columns) {
    std::string upper;
    upper.reserve(label.size());
    for (char c : label) {
        upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    const int len = std::min(columns, static_cast<int>(upper.size()));
    const int leadingSpaces = (columns - len) / 2;
    const std::string padded = std::string(static_cast<std::size_t>(leadingSpaces), ' ') + upper.substr(0, static_cast<std::size_t>(len));
    return synth::ui::BuildFourteenSegmentCommands(padded, rowBounds, onColor, offColor, columns);
}

class FroggersUiSurface final : public synth::ui::Surface, public synth::ui::SelfSizedSurface {
public:
    void Attach(synth::AppContext* context, FroggersAppCore* app) {
        context_ = context;
        app_ = app;
    }

    // A runtime host-capability flag, defaulted false -- the desktop and
    // browser hosts never call this, so their rendered tree is unaffected by
    // it. The plugin host (the VST editor) calls SetPluginHostMode(true)
    // before/at attach time so
    // AppendTransportRow() below thins Play | Stop | Freeze | Record down to
    // Freeze | "FREEZE" label, and so HandleAction's kPlay, kStop and
    // kRecord branches below do nothing -- the plugin spec's binding
    // requirement (Play/Stop/Record are meaningless when the DAW is
    // transport authority; only Freeze survives as a plugin-reachable
    // control). With this flag set, only the host's own playhead starts and
    // stops the transport, through the public StartTransport()/
    // StopTransport() below, never through a controller's Play/Stop.
    //
    // Deliberately a plain runtime setter on the surface instance, NOT a
    // new FroggersCellMap::LeftKind row-table entry (contrast the CELL
    // MAP's own convention, kLeftRows above, ~line 442): kLeftRows is ONE
    // compile-time static array shared by every host that constructs this
    // class -- baking a per-host variant into that table would make the
    // STANDALONE host's row shape depend on a flag it never touches, when
    // what actually varies here is which CHILDREN one already-declared row
    // (Transport) emits, not which rows exist at all. This follows the same
    // "read live state fresh every rebuild" idiom AppendTransportRow
    // already uses for app_->FreezeLatched() (this class rebuilds its
    // tree every frame) -- pluginHostMode_ is just another per-rebuild-read
    // runtime flag, owned by the surface instance rather than by app_
    // (it is a HOST fact, not an application-state fact, so it does not
    // belong on FroggersAppCore either).
    void SetPluginHostMode(bool pluginHostMode) { pluginHostMode_ = pluginHostMode; }
    bool PluginHostMode() const { return pluginHostMode_; }

    // Starts the transport: disarms the Freeze latch, pushes the same
    // MessageIn::Start every Play press pushes, and records the
    // desired-running intent -- the one definition of "start the transport"
    // HandleAction's kPlay branch and the Freeze release branch below both
    // call, so the two can never drift apart in what starting means. Public
    // so a plugin host's own transport-edge trigger
    // (FroggersPluginProcessor::timerCallback()) and its smoke-test seam
    // (TestStartTransport()) can start the transport directly, bypassing
    // HandleAction's kPlay gate below -- the host's own playhead is not a
    // controller row, and pluginHostMode_ must never block it.
    void StartTransport() {
        LatchThenTransport(false, synth::MessageIn::Start(NowMicros()), true);
        transportNotice_.clear();
    }

    // Stops the transport: the same LatchThenTransport call HandleAction's
    // kStop branch below makes -- the one definition of "stop the
    // transport" for that branch, a plugin host's own transport-edge
    // trigger, and its smoke-test seam (TestStopTransport()), for the same
    // bypass reason StartTransport() above documents.
    void StopTransport() { LatchThenTransport(false, synth::MessageIn::Stop(NowMicros()), false); }

    // The plugin's own input-channel selection control -- another
    // host-only fact owned directly by the
    // surface instance, same reasoning as pluginHostMode_ above (a host
    // fact, this file has no concept of a JUCE audio bus to derive it from
    // itself). `labels[0]` is always "None"; the plugin
    // (FroggersPluginProcessor::ComputeInputOptionLabels(), ONLY writer of
    // this list) derives the rest from its own live bus and calls this
    // whenever that bus's shape might have changed -- construction, a host
    // layout change, or a restored session. `selection` is an index into
    // `labels`, clamped into range here (never trusted from the caller):
    // this is the ONLY entry point that can move inputSelection_ WITHOUT
    // going through the operator's own tap (HandleAction's kInputSelect
    // branch below, the ONLY other writer), so a plugin-side re-validation
    // (a layout change that removed the selected channel) always lands here
    // too, not a second path.
    void SetInputOptions(std::vector<std::string> labels, int selection) {
        inputOptionLabels_ = std::move(labels);
        const int count = static_cast<int>(inputOptionLabels_.size());
        inputSelection_ = (count > 0 && selection >= 0 && selection < count) ? selection : 0;
    }

    // Message-thread only (same contract as every other write path in this
    // class): registers the callback HandleAction's kInputSelect branch
    // invokes with the NEXT index it just cycled to, whenever the operator
    // taps the control. The plugin is the one that decides whether that
    // index is actually valid and what it means for consent -- see this
    // callback's registration site (FroggersPluginProcessor's constructor)
    // for why re-validation belongs there, not here.
    void SetInputSelectionChangedCallback(std::function<void(int)> callback) {
        inputSelectionChangedCallback_ = std::move(callback);
    }

    // Message-thread only: registers the callback HandleAction's kInputMode
    // branch invokes with the option id the Audio page's selector chose.
    // FroggersApp owns what it means (FroggersApp::Init).
    void SetInputModeSelectedCallback(std::function<void(std::string_view)> callback) {
        inputModeSelectedCallback_ = std::move(callback);
    }

    synth::ui::NodeTree BuildTree() override {
        // A Loop knob press is refused on the audio thread when the transport
        // is stopped; it shows the notice Record shows.
        if (app_ != nullptr && app_->TakeLoopRefusal()) transportNotice_ = app_->RecordRefusalText();
        const synth::ui::Bounds root = FroggersPageLayout::RootBounds(context_, viewportWidth_);
        const bool narrow = IsNarrowViewport();
        const FroggersPageLayout::NarrowBlockHeights heights =
            narrow ? FroggersPageLayout::ComputeNarrowBlockHeights(root.width)
                   : FroggersPageLayout::NarrowBlockHeights{0.0f, 0.0f};

        synth::ui::Builder builder;
        builder.Root(FroggersNodeIds::kRoot, root);
        // The on-canvas "Frogg3rs Synth" title label is removed --
        // `config.appName` (FroggersAppCore.hpp's `Config`) and
        // `FroggersManifest().displayName` (FroggersRegistration.hpp's `FroggersManifest`)
        // already cover launcher/window-title naming. The freed space is
        // left for a future logo,
        // deferred pending upstream `DrawCommand::Image`.

        // ONE outer split -- left (chrome) block beside right (grid) block
        // at a wide viewport (a Row, matching the CELL MAP's 2-of-6 vs
        // 4-of-6 column split), the chrome block ABOVE the grid block at a
        // narrow one (a Column, FroggersPageLayout::RootBounds()'s own
        // comment) -- same two children either way, AppendLeftBlock()/
        // AppendRightBlock() below read `narrow` to declare their own
        // height along whichever axis is now the container's main one.
        // Outer padding/gap are this file's own design tokens
        // (FroggersPageLayout), not upstream defaults.
        synth::ui::LayoutOptions outerLayout;
        outerLayout.main = synth::ui::Extent::Weight(1.0f);
        outerLayout.cross = synth::ui::Extent::Weight(1.0f);
        outerLayout.padding = FroggersPageLayout::kMargin;
        outerLayout.gap = narrow ? FroggersPageLayout::kNarrowRowGap : FroggersPageLayout::kGap;
        const synth::ui::Builder::Children appendBlocks = [this, narrow, heights](synth::ui::Builder& b) {
            AppendLeftBlock(b, narrow, heights.chrome);
            AppendRightBlock(b, narrow, heights.grid);
        };
        if (narrow) {
            builder.Column(FroggersNodeIds::kLayoutRoot, outerLayout, appendBlocks);
        } else {
            builder.Row(FroggersNodeIds::kLayoutRoot, outerLayout, appendBlocks);
        }

        return builder.Build(root);
    }

    void SetActionHandler(ActionHandler handler) override {
        outerHandler_ = std::move(handler);
    }

    void DispatchAction(const synth::ui::Action& action) override {
        HandleAction(action);
        if (outerHandler_) {
            outerHandler_(action);
        }
    }

    // -- synth::ui::SelfSizedSurface ------------------------------------
    // Both overrides below and BuildTree() above call the SAME
    // FroggersPageLayout definitions (RootBounds()/ComputeNarrowBlockHeights()),
    // so the bounds the runtime validates the built tree against, the
    // bounds BuildTree() actually resolves against, and the slot this
    // reports can never independently disagree about the current
    // viewport.

    synth::ui::Bounds RootBounds() const override {
        return FroggersPageLayout::RootBounds(context_, viewportWidth_);
    }

    std::optional<synth::ui::NodeId> SidebarSlot() const override {
        if (!IsNarrowViewport()) {
            return std::nullopt;
        }
        return synth::ui::NodeId(FroggersNodeIds::kSidebarSlot);
    }

private:
    // Zero (the default) or a width above FroggersPageLayout::kNarrowMaxWidth
    // is the desktop layout; see FroggersActions::kViewportWidth's own
    // comment.
    bool IsNarrowViewport() const {
        return viewportWidth_ > 0.0f && viewportWidth_ <= FroggersPageLayout::kNarrowMaxWidth;
    }

    // Display-only offset for the scene-blend slider: the Scene 1/Scene 2
    // buttons read 1/2 (AppendScenesRow() above, DO NOT CHANGE), while
    // Sheaf's own `SceneState.blend` -- clamped 0..1 inside Sheaf -- must
    // stay 0..1. Rather than relabel the buttons to 0/1, the slider PRESENTS
    // 1.0-2.0 so it agrees with the buttons; the underlying message still
    // carries 0..1. Both call sites (AppendSceneBlendGroup()'s
    // `b.Slider(...)` below and HandleAction()'s `kSceneBlend` branch) apply
    // the SAME offset, so it is this one named constant rather than two bare
    // `1.0f`s that would have to be kept in agreement by hand.
    static constexpr float kSceneBlendDisplayOffset = 1.0f;

    // -- Left block (FroggersCellMap, columns L1-L2) ------------------

    // `narrow` and `narrowHeight` come from BuildTree()'s own single call to
    // FroggersPageLayout::ComputeNarrowBlockHeights() -- this method reads
    // no viewport state of its own, so it can never resolve a height that
    // disagrees with the root BuildTree() just declared.
    void AppendLeftBlock(synth::ui::Builder& builder, bool narrow, float narrowHeight) const {
        synth::ui::LayoutOptions blockLayout;
        // Wide: a share of the outer Row's width, like every other row's
        // Weight(1) cross fills the Row's full height. Narrow: the outer
        // container is now a Column, so `main` is this block's own height
        // -- a fixed px height derived from the reported width (see
        // FroggersPageLayout::ComputeNarrowBlockHeights()'s own comment),
        // not a share of anything -- while `cross` (now the Column's
        // width) fills it, spanning the root less its margins.
        blockLayout.main = narrow ? synth::ui::Extent::Px(narrowHeight)
                                   : synth::ui::Extent::Weight(FroggersCellMap::kLeftBlockWeight);
        blockLayout.cross = synth::ui::Extent::Weight(1.0f);
        blockLayout.padding = 0.0f;
        blockLayout.gap = FroggersPageLayout::kGap;
        if (!narrow) {
            builder.Column(FroggersNodeIds::kLeftBlock, blockLayout, [this, narrow](synth::ui::Builder& b) {
                AppendLeftRows(b, narrow);
            });
            return;
        }
        // Narrow: the block is a Row of two Columns instead of one Column.
        // The kLeftRows stack keeps its own shape and takes the width left
        // over; the Randomize/Reset buttons take the rest, filling what
        // would otherwise be empty viewport beside this block at a phone
        // width.
        builder.Row(FroggersNodeIds::kLeftBlock, blockLayout, [this](synth::ui::Builder& b) {
            synth::ui::LayoutOptions stackLayout;
            stackLayout.main = synth::ui::Extent::Weight(1.0f);
            stackLayout.cross = synth::ui::Extent::Weight(1.0f);
            stackLayout.padding = 0.0f;
            stackLayout.gap = FroggersPageLayout::kNarrowRowGap;
            b.Column(FroggersNodeIds::kLeftStack, stackLayout, [this](synth::ui::Builder& c) {
                AppendLeftRows(c, /*narrow=*/true);
            });
            AppendNarrowButtonColumn(b);
        });
    }

    // The kLeftRows stack, emitted into whichever Column carries it: the
    // chrome block itself when wide, the block's left-hand inner column
    // when narrow.
    void AppendLeftRows(synth::ui::Builder& builder, bool narrow) const {
        for (const FroggersCellMap::LeftRow& row : FroggersCellMap::kLeftRows) {
            AppendLeftRow(builder, row.kind, LeftRowHeight(row, narrow));
        }
    }

    // Wide, the rows share the column by weight. Narrow, each row is exactly
    // as tall as what it holds and the scope takes the rest, so no row has
    // empty space under it. The transport row always has room for Record's
    // notice, so the notice appearing moves nothing.
    static synth::ui::Extent LeftRowHeight(const FroggersCellMap::LeftRow& row, bool narrow) {
        using Layout = FroggersPageLayout;
        if (!narrow) {
            return synth::ui::Extent::Weight(row.rowWeight);
        }
        switch (row.kind) {
            case FroggersCellMap::LeftKind::Scope:
                break;
            case FroggersCellMap::LeftKind::Transport:
                return synth::ui::Extent::Px(kTransportPlateSize + Layout::kNarrowNoticeGap +
                                             Layout::IntrinsicHeight(synth::ui::NodeKind::Label));
            case FroggersCellMap::LeftKind::Scenes:
                return synth::ui::Extent::Px(Layout::IntrinsicHeight(synth::ui::NodeKind::Button));
            case FroggersCellMap::LeftKind::SceneBlend:
            case FroggersCellMap::LeftKind::Bpm:
            case FroggersCellMap::LeftKind::Swing:
                return synth::ui::Extent::Px(Layout::IntrinsicHeight(synth::ui::NodeKind::Slider));
        }
        return synth::ui::Extent::Weight(1.0f);
    }

    // The narrow chrome block's second column: the same five buttons the
    // wide layout puts in two rows below the encoder grid
    // (FroggersCellMap::kRandomizeResetButtons, the one definition site of
    // their identity), stacked instead beside the oscilloscope and the
    // sliders.
    //
    // Both axes Intrinsic, which is what "sized to the label" means here.
    // Inside a Column the MAIN axis is the height and the CROSS axis is the
    // width (PortableUILayout.hpp's `MainAxisFor`: Vertical for anything
    // that is not a Row), so it is `cross` that has to be Intrinsic for a
    // short label to produce a narrow button -- `main` alone would size the
    // height and leave the width untouched. A Button's intrinsic width is
    // its label width with a 72px floor (PortableUIMetrics.hpp's
    // `IntrinsicFor`), so five of them cost one label's width here, not a
    // share of the block.
    //
    // kLeftButtons alone would end its own box at the last button (its
    // `cross` stays Intrinsic below, unchanged) -- exactly what
    // SidebarSlot() needs NOT to happen to the space below it. Rather than
    // stretch kLeftButtons itself (which would just as wrongly stretch the
    // gap BETWEEN buttons, since a Column's main-axis Weight child shares
    // the axis those buttons are stacked on), a wrapping Column
    // (kLeftButtonsGroup) carries the "fill the block's full height" role
    // instead: it holds kLeftButtons exactly as before, then the empty
    // slot (kSidebarSlot, named by SidebarSlot()) as a Weight(1) sibling
    // that takes whatever height kLeftButtons does not.
    void AppendNarrowButtonColumn(synth::ui::Builder& builder) const {
        synth::ui::LayoutOptions groupLayout;
        // Intrinsic along the parent Row's main axis: the group is exactly
        // as wide as its widest button (kLeftButtons' own intrinsic width,
        // below), leaving everything else to the stack -- the slot's own
        // Weight(1) cross contributes nothing to THIS estimate (a Draw leaf
        // has no intrinsic size), so it never widens the group past that.
        groupLayout.main = synth::ui::Extent::Intrinsic();
        // Weighted on the cross axis: unlike kLeftButtons, the GROUP fills
        // the block's full height, so the slot inside it has the block's
        // remaining height (below the buttons) to occupy.
        groupLayout.cross = synth::ui::Extent::Weight(1.0f);
        groupLayout.padding = 0.0f;
        groupLayout.gap = FroggersPageLayout::kGap;
        builder.Column(FroggersNodeIds::kLeftButtonsGroup, groupLayout, [this](synth::ui::Builder& group) {
            synth::ui::LayoutOptions columnLayout;
            columnLayout.main = synth::ui::Extent::Intrinsic();
            // Intrinsic on the cross axis too, so the column's own box ENDS
            // where its last button ends rather than running to the bottom
            // of the group -- the empty slot below (kSidebarSlot) is what
            // fills the rest, not this column stretching into it. The
            // parent here is now kLeftButtonsGroup (a Column), so this
            // Column's own MAIN axis (height) is ALSO the group's main
            // axis -- and a container's intrinsic extent sums its children
            // plus gaps only along its main axis (PortableUILayout.hpp's
            // IntrinsicForNode). Those two axes coinciding is why this
            // resolves to the five buttons plus four gaps.
            columnLayout.cross = synth::ui::Extent::Intrinsic();
            columnLayout.padding = 0.0f;
            columnLayout.gap = FroggersPageLayout::kGap;
            group.Column(FroggersNodeIds::kLeftButtons, columnLayout, [this](synth::ui::Builder& b) {
                for (const FroggersCellMap::ButtonCell& button : FroggersCellMap::kRandomizeResetButtons) {
                    AppendCellButton(b, button, synth::ui::Extent::Intrinsic());
                }
            });

            // The reserved slot: an always-empty Draw node (never drawn,
            // never reachable -- Sheaf's own runtime composes its actual
            // sidebar into this space, see RuntimeMainComponent.hpp's own
            // ComputeCompositePosition/SidebarSlot handling), filling
            // whatever height kLeftButtons above did not and the group's
            // full width.
            synth::ui::LayoutOptions slotLayout;
            slotLayout.main = synth::ui::Extent::Weight(1.0f);
            slotLayout.cross = synth::ui::Extent::Weight(1.0f);
            group.Draw(FroggersNodeIds::kSidebarSlot, slotLayout,
                       [](synth::ui::Bounds) -> std::vector<synth::ui::DrawCommand> { return {}; });
        });
    }

    void AppendLeftRow(synth::ui::Builder& builder, FroggersCellMap::LeftKind kind, synth::ui::Extent height) const {
        switch (kind) {
            case FroggersCellMap::LeftKind::Scope:
                AppendScopeCell(builder, height);
                return;
            case FroggersCellMap::LeftKind::Transport:
                AppendTransportRow(builder, height);
                return;
            case FroggersCellMap::LeftKind::Scenes:
                AppendScenesRow(builder, height);
                return;
            case FroggersCellMap::LeftKind::SceneBlend:
                AppendSceneBlendGroup(builder, height);
                return;
            case FroggersCellMap::LeftKind::Bpm:
                AppendBpmGroup(builder, height);
                return;
            case FroggersCellMap::LeftKind::Swing:
                AppendSwingGroup(builder, height);
                return;
        }
    }

    // The VCO scope panel. Its bounds are not known until the layout
    // resolves (it is now an in-flow, weight-sized cell, not a
    // hand-computed pixel rectangle), so the DrawFactory form is used
    // exactly like Braid4UI.hpp's own encoder-visualizer-underlay pattern:
    // the factory receives the RESOLVED extent and sets it on the
    // visualizer at that point.
    //
    // This node carries no drill-level indicator. The scope's cell sits in
    // the CELL MAP's LEFT block (columns L1-L2) -- physically
    // separate from the 16-slot grid, which lives in the RIGHT block
    // (columns E1-E4) and is the only thing that changes content when
    // drill-in changes. A gap (FroggersPageLayout::kGap) separates the two
    // blocks; they never meet, so a header painted on this node would
    // not sit next to the grid it would be describing. Computed (not
    // eyeballed): FroggersSurfaceTests.cpp's
    // modulation_header_sits_below_page_row_and_above_parameter_cells,
    // scope_and_grid_regions_do_not_overlap_at_target_window_size, and
    // scope_sits_in_a_left_column_with_the_grid_to_its_right all check these
    // resolved bounds directly.
    //
    // The drill-level indicator is not on the Target/Back encoder cell
    // either (AppendEncoderCell): a badge there would conflate two separate
    // facts -- the current drill depth, and "this cell exits one level" --
    // into one label attached to a control whose job is only the second one.
    //
    // The indicator is instead a dedicated header ROW
    // (FroggersNodeIds::kModulationHeader, AppendModulationHeaderRow()
    // below) spanning the right block's full width, between the page tabs
    // row and the first row of parameter cells -- not attached to any button
    // or cell. This node (kVcoScope) and the Target/Back encoder cell both
    // keep no copy of this text: the drill level renders in exactly one
    // place.
    void AppendScopeCell(synth::ui::Builder& builder, synth::ui::Extent height) const {
        synth::ui::LayoutOptions layout;
        layout.main = height;
        layout.cross = synth::ui::Extent::Weight(1.0f);
        // The cell is always emitted (matching Braid4UI.hpp's own scope-cell
        // idiom, `EmitScopeCell`): only the DATA depends on `app_`, not
        // whether the node exists, so a bare-context resolve (no app
        // attached -- FroggersSurfaceTests.cpp's layout-only tests) still
        // sees a real `kVcoScope` cell with a real resolved extent, just
        // empty draw commands.
        FroggersAppCore* app = app_;
        builder.Draw(FroggersNodeIds::kVcoScope, layout,
                     [app](synth::ui::Bounds extent) -> std::vector<synth::ui::DrawCommand> {
                         if (app == nullptr) {
                             return {};
                         }
                         synth::ui::Visualizer& vcoScope = app->VcoScopeVisualizer();
                         vcoScope.SetBounds(extent);
                         return vcoScope.Draw();
                     });
    }

    // Row 3: Play | Stop, rendered as `Draw` nodes so each plate can paint
    // its own coloured icon. `kTransportPlateSize` is a fixed `Extent::Px`
    // size on both axes, so the plates stay a 28x28 square regardless of the
    // row's resolved width.
    // "IN: <current option, upper-cased>" -- same all-caps
    // convention kFreezeLabel's "FREEZE" already uses beside it. Falls back
    // to inputOptionLabels_[0] ("None") if inputSelection_ is somehow out
    // of range (it never should be -- SetInputOptions()/HandleAction's own
    // kInputSelect branch both clamp it -- this is a display-only guard
    // against reading past the vector, not a second validation path).
    std::string InputSelectButtonLabel() const {
        const std::size_t index = (inputSelection_ >= 0 && static_cast<std::size_t>(inputSelection_) < inputOptionLabels_.size())
                                       ? static_cast<std::size_t>(inputSelection_)
                                       : std::size_t{0};
        std::string label = "IN: ";
        for (char c : inputOptionLabels_[index]) {
            label.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
        }
        return label;
    }

    void AppendTransportRow(synth::ui::Builder& builder, synth::ui::Extent height) const {
        // The transport cell is a Column: the plates Row on top, sized to
        // its own fixed plate height (Px(kTransportPlateSize)) rather than
        // filling the cell, with Record's refusal notice appended below it
        // as a second child only when non-empty -- see
        // FroggersNodeIds::kTransportStack's own comment. The cell's own
        // layout (main = height) sits on this outer stack, not on
        // the plates Row.
        synth::ui::LayoutOptions stackLayout;
        stackLayout.main = height;
        stackLayout.cross = synth::ui::Extent::Weight(1.0f);
        stackLayout.padding = 0.0f;
        stackLayout.gap = IsNarrowViewport() ? FroggersPageLayout::kNarrowNoticeGap : FroggersPageLayout::kGap;

        // The plates Row's own layout inside the stack -- sized to the
        // fixed plate height rather than the cell's full weighted share,
        // now that the stack above carries that share.
        synth::ui::LayoutOptions rowLayout;
        rowLayout.main = synth::ui::Extent::Px(kTransportPlateSize);
        rowLayout.cross = synth::ui::Extent::Weight(1.0f);
        rowLayout.padding = 0.0f;
        rowLayout.gap = FroggersPageLayout::kGap;
        // The Freeze plate's draw factory needs to read `app_`'s
        // CURRENT latch state on every rebuild (the tree rebuilds every
        // frame, this file's header comment) -- captured into a local first,
        // same idiom AppendScopeCell above uses for kVcoScope, so the
        // now-const-context row-builder lambda below can capture it too.
        FroggersAppCore* app = app_;
        // The Play plate's draw factory reads the live transport state the
        // same way -- captured for the same reason.
        const synth::AppContext* context = context_;
        // Captured by value into the row-builder lambda, same reason `app`
        // is -- read fresh every rebuild, but this one never
        // actually changes mid-session (a host does not switch modes after
        // attaching), so it is really just "the value this render pass
        // uses," not a live cross-thread read like app_->FreezeLatched().
        const bool pluginHostMode = pluginHostMode_;
        // The input-select Button's own rendered text -- computed
        // fresh every rebuild (this file's header comment: the tree
        // rebuilds every frame) from inputOptionLabels_/inputSelection_,
        // the same "read live state fresh, capture the read INTO the
        // lambda by value" idiom `app`/`pluginHostMode` just above already
        // use, since the row-builder lambda below is not a member function
        // and cannot read `this` implicitly.
        const std::string inputSelectLabel = InputSelectButtonLabel();
        // Read fresh into the column-builder lambda every rebuild, same
        // idiom as inputSelectLabel just above -- read by the COLUMN lambda
        // now (not the row lambda), since the notice Label moved out to
        // become the stack's own second child, a sibling of the plates Row
        // rather than a child inside it.
        const std::string transportNotice = transportNotice_;
        // The LooP button, filled while its page is shown.
        const bool loopShown = LoopPageShown();
        const auto appendLoopButton = [loopShown](synth::ui::Builder& b) {
            synth::ui::ControlStyle loopStyle{};
            loopStyle.action = synth::ui::Action::Named(FroggersActions::kLoopPage);
            // It takes the room left after the plates, so the row fits the
            // smallest window.
            loopStyle.layout.main = synth::ui::Extent::Weight(1.0f);
            loopStyle.layout.cross = synth::ui::Extent::Px(kTransportPlateSize);
            b.Draw(
                FroggersNodeIds::kLoopButton,
                [loopShown](synth::ui::Bounds bounds) { return BuildLoopButtonDrawCommands(bounds, loopShown); },
                loopStyle);
        };

        builder.Column(FroggersNodeIds::kTransportStack, stackLayout,
                       [app, context, pluginHostMode, inputSelectLabel, transportNotice, rowLayout, appendLoopButton](synth::ui::Builder& col) {
          col.Row(FroggersNodeIds::kTransportRow, rowLayout,
                    [app, context, pluginHostMode, inputSelectLabel, appendLoopButton](synth::ui::Builder& b) {
            // In plugin mode, Play, Stop, and Record are not rendered; the
            // Freeze button stays and gains a "FREEZE" text label beside it
            // in the freed row space. pluginHostMode_ defaults false, so
            // this branch is never taken by the standalone/desktop/browser
            // hosts -- they always render the full Play/Stop/Freeze/Record
            // sequence below.
            if (!pluginHostMode) {
                synth::ui::ControlStyle playStyle{};
                playStyle.action = synth::ui::Action::Named(FroggersActions::kPlay);
                playStyle.layout.main = synth::ui::Extent::Px(kTransportPlateSize);
                playStyle.layout.cross = synth::ui::Extent::Px(kTransportPlateSize);
                // A capturing lambda wrapping BuildPlayDrawCommands (it
                // takes a `running` bool the DrawFactory signature --
                // Bounds only -- has no room for), same idiom the Freeze
                // lambda just below uses for its own `latched` bool. Reads
                // FroggersTransportIsRunning() fresh on every call rather
                // than a value cached at click time, so the plate follows
                // the transport on the very next rebuild, whichever route
                // started or stopped it.
                b.Draw(
                    FroggersNodeIds::kPlay,
                    [context](synth::ui::Bounds bounds) {
                        return BuildPlayDrawCommands(bounds, FroggersTransportIsRunning(context));
                    },
                    playStyle);

                synth::ui::ControlStyle stopStyle{};
                stopStyle.action = synth::ui::Action::Named(FroggersActions::kStop);
                stopStyle.layout.main = synth::ui::Extent::Px(kTransportPlateSize);
                stopStyle.layout.cross = synth::ui::Extent::Px(kTransportPlateSize);
                b.Draw(FroggersNodeIds::kStop, BuildStopDrawCommands, stopStyle);
            }

            // Freeze, same 28px plate idiom as Play/Stop -- present in BOTH
            // modes (the Freeze button stays even when Play/Stop/Record are
            // hidden). A capturing
            // lambda wrapping BuildFreezeDrawCommands (it takes a `latched`
            // bool the DrawFactory signature -- Bounds only -- has no room
            // for), same style the encoder-cell `b.Draw(encoderId, [state,
            // ...](Bounds){...}, ...)` call (AppendEncoderCell) already uses
            // for its own per-frame captured state. Reads
            // `app->FreezeLatched()` fresh on every call rather than a value
            // cached at click time, so a click updates the drawn colours on
            // the very next rebuild.
            synth::ui::ControlStyle freezeStyle{};
            freezeStyle.action = synth::ui::Action::Named(FroggersActions::kFreeze);
            freezeStyle.layout.main = synth::ui::Extent::Px(kTransportPlateSize);
            freezeStyle.layout.cross = synth::ui::Extent::Px(kTransportPlateSize);
            b.Draw(
                FroggersNodeIds::kFreeze,
                [app](synth::ui::Bounds bounds) {
                    return BuildFreezeDrawCommands(bounds, app != nullptr && app->FreezeLatched());
                },
                freezeStyle);

            if (pluginHostMode) {
                // The "FREEZE" text label, beside the Freeze plate, in the
                // row space Play/Stop/Record no longer occupy.
                b.Label(FroggersNodeIds::kFreezeLabel, "FREEZE", synth::ui::ControlStyle{});
                appendLoopButton(b);

                // The input-channel selection control: a plain Button (not
                // a Draw plate, unlike Freeze/
                // Record -- it needs no latched/armed colour inversion,
                // just its own current-selection TEXT, which a Button's
                // `label` already carries) whose tap cycles to the surface's
                // next option (HandleAction's kInputSelect branch, below).
                // Intrinsic width -- unlike the fixed 28px transport plates,
                // its label's length varies with the option text ("IN:
                // NONE" vs "IN: SUM").
                synth::ui::ControlStyle inputSelectStyle{};
                inputSelectStyle.layout.cross = synth::ui::Extent::Intrinsic();
                b.Button(FroggersNodeIds::kInputSelect, inputSelectLabel,
                         synth::ui::Action::Named(FroggersActions::kInputSelect), inputSelectStyle);
            } else {
                // Record, fourth child, same 28px plate idiom and same
                // "read live state fresh every rebuild" lambda shape as
                // Freeze just above -- app->RecordArmed() rather than
                // app->FreezeLatched(). Not rendered in plugin-host mode.
                synth::ui::ControlStyle recordStyle{};
                recordStyle.action = synth::ui::Action::Named(FroggersActions::kRecord);
                recordStyle.layout.main = synth::ui::Extent::Px(kTransportPlateSize);
                recordStyle.layout.cross = synth::ui::Extent::Px(kTransportPlateSize);
                b.Draw(
                    FroggersNodeIds::kRecord,
                    [app](synth::ui::Bounds bounds) {
                        return BuildRecordDrawCommands(bounds, app != nullptr && app->RecordArmed());
                    },
                    recordStyle);
                appendLoopButton(b);
            }
          });

          // Record's refusal text, shown below the plates row until a
          // recording arms or Play is pressed -- same hand-rolled Label
          // idiom kFreezeLabel above uses, now the stack's own second
          // child (a sibling of the plates Row) rather than a child
          // inside it.
          if (!transportNotice.empty()) {
              col.Label(FroggersNodeIds::kTransportNotice, transportNotice, synth::ui::ControlStyle{});
          }
        });
    }

    // Row 4: Scene 1 | Scene 2, each taking half the row (Weight(1), an
    // intrinsic cross size so the button does not stretch to the row's full
    // resolved height).
    //
    // "Scene 1"/"Scene 2" are a TOGGLE between the scene-blend extremes, not
    // a re-assignment of which stored scene occupies the less-weighted
    // endpoint -- see HandleAction() below for the full trace.
    void AppendScenesRow(synth::ui::Builder& builder, synth::ui::Extent height) const {
        synth::ui::LayoutOptions rowLayout;
        rowLayout.main = height;
        rowLayout.cross = synth::ui::Extent::Weight(1.0f);
        rowLayout.padding = 0.0f;
        rowLayout.gap = FroggersPageLayout::kGap;
        builder.Row(FroggersNodeIds::kScenesRow, rowLayout, [](synth::ui::Builder& b) {
            for (std::size_t sceneIx = 0; sceneIx < 2; ++sceneIx) {
                synth::ui::ControlStyle style{};
                style.layout.main = synth::ui::Extent::Weight(1.0f);
                style.layout.cross = synth::ui::Extent::Intrinsic();
                b.Button(FroggersNodeIds::SceneButton(sceneIx), "Scene " + std::to_string(sceneIx + 1),
                         synth::ui::Action::WithValue(FroggersActions::kSceneSelect, std::to_string(sceneIx)),
                         style);
            }
        });
    }

    // Rows 5 to 7 (Scene blend, BPM, Swing) share this one emitter: one
    // container kind (`Column`) and one declared slider width, so the three
    // sliders cannot drift apart. Each slider's readout carries its name after
    // the number ("120 BPM"), so no separate label node exists.
    //
    // `emitControl` receives the shared slider style, so the width is read
    // from its single definition site exactly once, here, while each caller
    // keeps its own control logic -- BPM has a read-only StatusText state
    // this row must not flatten away.
    void AppendNamedSlider(
        synth::ui::Builder& builder,
        synth::ui::Extent height,
        const char* groupId,
        const std::function<void(synth::ui::Builder&, const synth::ui::ControlStyle&)>& emitControl) const {
        synth::ui::LayoutOptions groupLayout;
        groupLayout.main = height;
        groupLayout.cross = synth::ui::Extent::Weight(1.0f);
        groupLayout.padding = 0.0f;

        // In a Column the CROSS axis is the horizontal one, so this is where
        // the shared width lands. See kSliderWidthFraction's own comment for
        // why it is a fraction rather than a pixel count.
        synth::ui::ControlStyle sliderStyle;
        sliderStyle.layout.cross = synth::ui::Extent::Fraction(FroggersPageLayout::kSliderWidthFraction);

        builder.Column(groupId, groupLayout, [&emitControl, &sliderStyle](synth::ui::Builder& b) {
            emitControl(b, sliderStyle);
        });
    }

    void AppendSceneBlendGroup(synth::ui::Builder& builder, synth::ui::Extent height) const {
        const float sceneBlend = context_ != nullptr && context_->uiState != nullptr
                                      ? context_->uiState->sceneBlend.load(std::memory_order_relaxed)
                                      : 0.0f;
        AppendNamedSlider(
            builder, height, FroggersNodeIds::kSceneBlendGroup,
            [sceneBlend](synth::ui::Builder& b, const synth::ui::ControlStyle& sliderStyle) {
                // Presented value/range are the blend shifted by
                // kSceneBlendDisplayOffset (this class's own display-only
                // constant, see its declaration above) so the slider reads
                // 1.0-2.0 to match the Scene 1/Scene 2 buttons; the message
                // this produces still carries 0..1 -- see HandleAction()'s
                // `kSceneBlend` branch, which subtracts the same offset back
                // out.
                b.Slider(FroggersNodeIds::kSceneBlend, "Scene blend", sceneBlend + kSceneBlendDisplayOffset,
                         kSceneBlendDisplayOffset, 1.0f + kSceneBlendDisplayOffset, 0.001f,
                         synth::ui::Action::Named(FroggersActions::kSceneBlend), sliderStyle, " Scene blend");
            });
    }

    // Row 6: the BPM slider, a read-only StatusText while slaved to external
    // MIDI clock.
    void AppendBpmGroup(synth::ui::Builder& builder, synth::ui::Extent height) const {
        AppendNamedSlider(builder, height, FroggersNodeIds::kBpmGroup,
                             [this](synth::ui::Builder& b, const synth::ui::ControlStyle& sliderStyle) {
                                 AppendBpmControl(b, sliderStyle);
                             });
    }

    // Row 7: the Swing slider. Editable whatever sets the tempo: an outside
    // clock says when beats fall, and Swing still delays the second of each
    // pair.
    void AppendSwingGroup(synth::ui::Builder& builder, synth::ui::Extent height) const {
        const float percent = app_ != nullptr ? app_->SwingPercent() : kFroggersSwingMin;
        AppendNamedSlider(
            builder, height, FroggersNodeIds::kSwingGroup,
            [percent](synth::ui::Builder& b, const synth::ui::ControlStyle& sliderStyle) {
                b.Slider(FroggersNodeIds::kSwing, "Swing", percent, kFroggersSwingMin, kFroggersSwingMax,
                         kFroggersSwingPerDetent, synth::ui::Action::Named(FroggersActions::kSwing), sliderStyle,
                         "% SWING");
            });
    }

    // Read-only/inert (a StatusText) while slaved to external MIDI clock, an
    // interactive Slider otherwise (see `MasterClock::TempoBpm`/`QuarterNotesPerSample`,
    // External/Sheaf/projects/synth/include/synth/MasterClock.hpp, and the no-op guard in
    // `MasterClock::SetTempoBpm` and the estimate `MasterClock::HandleExternalClock` writes,
    // both in External/Sheaf/projects/synth/src/MasterClock.cpp). Both states
    // display TempoBpm(); its container is this row's own group
    // (AppendBpmGroup() above).
    void AppendBpmControl(synth::ui::Builder& builder, const synth::ui::ControlStyle& sliderStyle) const {
        const double tempoBpm = context_ != nullptr && context_->clockDiagnostics != nullptr
                                     ? context_->clockDiagnostics->Snapshot().currentBpm
                                     : synth::MasterClock::kDefaultTempoBpm;
        const bool externallyClocked = FroggersExternallyClocked(context_);
        if (externallyClocked) {
            // Takes the same declared width as the interactive slider it
            // replaces, so the row does not change shape when the clock is
            // slaved.
            builder.StatusText(FroggersNodeIds::kBpm, "BPM " + FormatFroggersBpm(tempoBpm) + " (external clock)",
                               sliderStyle);
            return;
        }
        // The control genuinely IS labelled "BPM" -- the
        // transport-state-dependent "(no effect while stopped)" annotation
        // was never requested and is not to be reintroduced without asking
        // first.
        constexpr const char* kLabel = "BPM";
        // While loops lead, the slider keeps its own value and its text also
        // shows the tempo they set (froggers-loop-page, Pull).
        const float loopTempo = app_ != nullptr ? app_->LoopTempoBpm() : 0.0f;
        const std::string suffix =
            loopTempo > 0.0f ? " BPM, loops " + FormatFroggersBpm(static_cast<double>(loopTempo)) : std::string(" BPM");
        builder.Slider(FroggersNodeIds::kBpm, kLabel, static_cast<float>(tempoBpm), kFroggersBpmMin,
                       kFroggersBpmMax, 1.0f, synth::ui::Action::Named(FroggersActions::kBpm), sliderStyle,
                       suffix);
    }

    // -- Right block (FroggersCellMap, columns E1-E4) -----------------

    // `narrow`/`narrowHeight`: see AppendLeftBlock()'s own comment.
    void AppendRightBlock(synth::ui::Builder& builder, bool narrow, float narrowHeight) const {
        synth::ui::LayoutOptions blockLayout;
        blockLayout.main = narrow ? synth::ui::Extent::Px(narrowHeight)
                                   : synth::ui::Extent::Weight(FroggersCellMap::kRightBlockWeight);
        blockLayout.cross = synth::ui::Extent::Weight(1.0f);
        blockLayout.padding = 0.0f;
        blockLayout.gap = FroggersPageLayout::kGap;
        builder.Column(FroggersNodeIds::kRightBlock, blockLayout, [this, narrow](synth::ui::Builder& b) {
            for (const FroggersCellMap::RightRow& row : FroggersCellMap::kRightRows) {
                AppendRightRow(b, row, narrow);
            }
        });
    }

    void AppendRightRow(synth::ui::Builder& builder, const FroggersCellMap::RightRow& row, bool narrow) const {
        switch (row.kind) {
            case FroggersCellMap::RightKind::PageTabs:
                AppendPageTabsRow(builder);
                return;
            case FroggersCellMap::RightKind::Header:
                AppendModulationHeaderRow(builder);
                return;
            case FroggersCellMap::RightKind::EncoderRow:
                AppendEncoderRow(builder, row.firstEncoderIndex);
                return;
            // Narrow moves these two rows into the chrome block
            // (AppendNarrowButtonColumn), so the encoder column emits
            // neither and the five buttons exist exactly once at every
            // width. Skipping them here rather than selecting a second row
            // table keeps kRightRows the one description of this column.
            case FroggersCellMap::RightKind::Randomize:
                if (narrow) {
                    return;
                }
                AppendButtonRow(builder, FroggersNodeIds::kRandomizeRow,
                                std::span(FroggersCellMap::kRandomizeResetButtons)
                                    .first<FroggersCellMap::kRandomizeButtonCount>());
                return;
            case FroggersCellMap::RightKind::Reset:
                if (narrow) {
                    return;
                }
                AppendButtonRow(builder, FroggersNodeIds::kResetRow,
                                std::span(FroggersCellMap::kRandomizeResetButtons)
                                    .subspan<FroggersCellMap::kRandomizeButtonCount>());
                return;
        }
    }

    // Row 1: the six page-select tabs, LOOPED from `FroggersBankLayouts()`
    // (single source of truth for bank identity/order,
    // app/FroggersParameters.hpp), not a second hand-written list.
    //
    // Plain `Button` nodes with the action supplied directly, so a single
    // click switches pages. `node.selected` for the active page comes from
    // `ControlStyle::selected`.
    void AppendPageTabsRow(synth::ui::Builder& builder) const {
        synth::ui::LayoutOptions rowLayout;
        // `kUnchangedRowHeight` (68, not the encoder rows' 88) --
        // paired with AppendEncoderRow's own change above so this row
        // stays pixel-identical to today at the default window while the
        // 4 encoder rows alone grow by kLabelBandHeight. See
        // FroggersEncoderGridLayout's own comment for the exact-division
        // property this relies on.
        // Compact at every window size, so the band under the tabs is one
        // ordinary gap (R42).
        rowLayout.main = synth::ui::Extent::Px(FroggersPageLayout::IntrinsicHeight(synth::ui::NodeKind::Button));
        rowLayout.cross = synth::ui::Extent::Weight(1.0f);
        rowLayout.padding = 0.0f;
        rowLayout.gap = FroggersPageLayout::kGap;
        const auto& layouts = FroggersBankLayouts();
        builder.Row(FroggersNodeIds::kPageTabsRow, rowLayout, [this, &layouts](synth::ui::Builder& b) {
            for (std::size_t position = 0; position < kFroggersPageCount; ++position) {
                const auto bankIx = FroggersBankAtDisplayPosition(position);
                synth::ui::ControlStyle style{};
                style.selected = PageSelected(bankIx);
                // On a phone an equal share is narrower than "Envelope", which
                // then paints over its own border, so each button's share
                // follows its name there. Wider layouts have room for every name.
                style.layout.main = synth::ui::Extent::Weight(
                    IsNarrowViewport() ? synth::ui::metrics::TextWidth(layouts[bankIx].name, synth::ui::TextStyle{}) : 1.0f);
                style.layout.cross = synth::ui::Extent::Intrinsic();
                b.Button(FroggersNodeIds::PageButton(bankIx), layouts[bankIx].name,
                         synth::ui::Action::WithValue(FroggersActions::kPageSelect, std::to_string(bankIx)), style);
            }
        });
    }

    // Row 2: a dedicated fixed-height header row (Extent::Px, the same
    // sizing idiom the transport plates use for kTransportPlateSize) between
    // the page tabs row and the first row of parameter cells, spanning the
    // right block's full width -- not attached to any button or cell.
    //
    // Inserting one more FIXED-size sibling changes no row/column WEIGHT
    // value: every pre-existing Weight(1.0) right-block row stays
    // Weight(1.0), and kLeftBlockWeight/kRightBlockWeight/
    // kSliderWidthFraction are untouched. It leaves less remaining space for
    // the six weighted rows to divide (`AllocateExtents`,
    // External/Sheaf/projects/synth/include/synth/PortableUILayout.hpp: `remaining =
    // contentExtent - totalGaps - nonWeighted`, then split by
    // weight) -- an arithmetic CONSEQUENCE of the insertion, not a declared
    // change. At the current 900x712 window: kRightBlock content is 680px
    // tall; 8 rows cost 7 gaps of 14 (98) plus this row's fixed 26px,
    // leaving 556 -- exactly the total weight (3 unchanged rows at 68 + 4
    // encoder rows at 88), so every row resolves to its declared height
    // bit-exactly. Nothing moves horizontally, no row is reordered, and the
    // encoder grid's own 4-column-per-row internal structure (ids, order,
    // weights) is untouched. Verified in FroggersSurfaceTests.cpp's
    // modulation_header_sits_below_page_row_and_above_parameter_cells, which
    // computes the resolved bounds rather than asserting this comment's
    // arithmetic.
    //
    // CONTENT: "Modulation Level <N>" (N = FroggersModulationDrillIn::
    // Level() via app_->DrillLevel(), never a hardcoded per-level string),
    // drawn ONLY while drilled in (level > 0) -- an empty Draw at level 0.
    // The row's own SPACE is always reserved (constant Px height regardless
    // of drill state): the same "always emit the node, sometimes with empty
    // commands, so sibling geometry never jumps" idiom AppendEncoderCell
    // already uses for a hidden slot in the modulation view (see that
    // method's own comment) -- entering/exiting a drilldown never reflows
    // the page tabs or the parameter grid by even one pixel; only this
    // row's own content changes.
    static constexpr float kModulationHeaderRowHeight = FroggersPageLayout::kModulationHeaderRowHeight;
    static constexpr synth::Color kModulationHeaderBandColor = synth::Color::Rgb(32, 38, 44);
    // Centered: a full-width title bar reads as a header when its text is
    // centered, rather than as a label squeezed into a corner.
    static constexpr synth::ui::TextStyle kModulationHeaderTextStyle{
        20.0f, synth::Color::Rgb(255, 255, 255), synth::ui::TextAlign::Center};

    // The row's OUTER geometry (id kModulationHeader,
    // Px(kModulationHeaderRowHeight) main / Weight(1) cross) is identical in
    // both drill states -- only the CHILDREN switch. Level 0 emits a
    // centered back/forward arrow pair; level > 0 emits the single
    // full-width title child (kModulationHeaderTitle) carrying the fill+text
    // commands for "Modulation Level <N>".
    void AppendModulationHeaderRow(synth::ui::Builder& builder) const {
        synth::ui::LayoutOptions layout;
        layout.main = synth::ui::Extent::Px(kModulationHeaderRowHeight);
        layout.cross = synth::ui::Extent::Weight(1.0f);
        // Container defaults (padding=12/gap=8, PortableUILayout.hpp's
        // kSpacing) would eat most of a 26px-tall band and misplace the
        // arrow pair -- explicit zero padding, same idiom AppendTransportRow
        // already uses for its own fixed-height row (`rowLayout.padding =
        // 0.0f`, above); the row's own `gap` is the pair's documented
        // separation (FroggersPageLayout::kGap).
        layout.padding = 0.0f;
        layout.gap = FroggersPageLayout::kGap;
        const std::size_t drillLevel = app_ != nullptr ? app_->DrillLevel() : 0;
        const bool loopShown = LoopPageShown();
        const bool takesHearLoops = app_ != nullptr && app_->Loops().TakesHearLoops();
        builder.Row(FroggersNodeIds::kModulationHeader, layout, [drillLevel, loopShown, takesHearLoops](synth::ui::Builder& b) {
            if (drillLevel == 0 && loopShown) {
                // The LooP page: V and + where the arrows are, pressing the
                // same two actions, so a controller's page-previous and
                // page-next mappings press them here (R39).
                synth::ui::LayoutOptions spacer;
                spacer.main = synth::ui::Extent::Weight(1.0f);
                const auto empty = [](synth::ui::Bounds) -> std::vector<synth::ui::DrawCommand> { return {}; };
                b.Draw(std::string(FroggersNodeIds::kModulationHeader) + ".spacer.left", spacer, empty);
                for (const bool plus : {false, true}) {
                    const bool chosen = plus == takesHearLoops;
                    synth::ui::ControlStyle style{};
                    style.selected = chosen;
                    style.action = synth::ui::Action::Named(plus ? FroggersActions::kPageNext : FroggersActions::kPagePrevious);
                    style.layout.main = synth::ui::Extent::Px(kModulationHeaderRowHeight * 1.5f);
                    style.layout.cross = synth::ui::Extent::Px(kModulationHeaderRowHeight);
                    const char* text = plus ? "+" : "V";
                    b.Draw(plus ? FroggersNodeIds::kLoopTakesPlus : FroggersNodeIds::kLoopTakesV,
                           [text, chosen](synth::ui::Bounds bounds) { return BuildLoopTakesDrawCommands(bounds, text, chosen); },
                           style);
                }
                b.Draw(std::string(FroggersNodeIds::kModulationHeader) + ".spacer.right", spacer, empty);
                return;
            }
            if (drillLevel == 0) {
                // [spacer Weight(1)][prev Px][next Px][spacer Weight(1)]:
                // two equal-weight spacers centre the fixed-size pair
                // regardless of the band's resolved width -- the row's own
                // uniform `gap` (set above) applies symmetrically on every
                // side of the pair, so the pair's midpoint lands on the
                // band's midpoint by construction (verified by
                // page_carousel_arrows_are_centered_in_the_modulation_header_band_at_top_level,
                // FroggersSurfaceTests.cpp). Spacers are empty Draw nodes --
                // the same "always emit the node, sometimes with empty
                // commands" idiom AppendEncoderCell already uses for a
                // hidden grid slot -- with ad hoc suffixed ids, the same
                // convention `encoderId + ".visualizer"` already uses
                // elsewhere in this file rather than new named constants.
                synth::ui::LayoutOptions spacerLayout;
                spacerLayout.main = synth::ui::Extent::Weight(1.0f);
                const auto emptyDraw = [](synth::ui::Bounds) -> std::vector<synth::ui::DrawCommand> {
                    return {};
                };
                b.Draw(std::string(FroggersNodeIds::kModulationHeader) + ".spacer.left", spacerLayout, emptyDraw);

                synth::ui::ControlStyle prevStyle{};
                prevStyle.action = synth::ui::Action::Named(FroggersActions::kPagePrevious);
                prevStyle.layout.main = synth::ui::Extent::Px(kModulationHeaderRowHeight);
                prevStyle.layout.cross = synth::ui::Extent::Px(kModulationHeaderRowHeight);
                b.Draw(FroggersNodeIds::kPagePrevArrow, BuildPagePrevArrowDrawCommands, prevStyle);

                synth::ui::ControlStyle nextStyle{};
                nextStyle.action = synth::ui::Action::Named(FroggersActions::kPageNext);
                nextStyle.layout.main = synth::ui::Extent::Px(kModulationHeaderRowHeight);
                nextStyle.layout.cross = synth::ui::Extent::Px(kModulationHeaderRowHeight);
                b.Draw(FroggersNodeIds::kPageNextArrow, BuildPageNextArrowDrawCommands, nextStyle);

                b.Draw(std::string(FroggersNodeIds::kModulationHeader) + ".spacer.right", spacerLayout, emptyDraw);
                return;
            }

            synth::ui::LayoutOptions titleLayout;
            titleLayout.main = synth::ui::Extent::Weight(1.0f);
            b.Draw(FroggersNodeIds::kModulationHeaderTitle, titleLayout,
                   [drillLevel](synth::ui::Bounds extent) -> std::vector<synth::ui::DrawCommand> {
                       std::vector<synth::ui::DrawCommand> commands;
                       commands.push_back(synth::ui::DrawCommand::Fill(
                           synth::ui::Bounds{0.0f, 0.0f, extent.width, extent.height},
                           kModulationHeaderBandColor));
                       commands.push_back(synth::ui::DrawCommand::Text(
                           synth::ui::Bounds{0.0f, 0.0f, extent.width, extent.height},
                           "Modulation Level " + std::to_string(drillLevel), kModulationHeaderTextStyle));
                       return commands;
                   });
        });
    }

    // Rows 3-6: the 16-slot grid, 4 slots per row -- LOOPED over
    // `FroggersEncoderGridLayout::kColumns`, using the row/col mapping
    // `firstEncoderIndex / kColumns` (in spirit: `ix / kColumns`/
    // `ix % kColumns`).
    void AppendEncoderRow(synth::ui::Builder& builder, std::size_t firstEncoderIndex) const {
        const std::size_t row = firstEncoderIndex / FroggersEncoderGridLayout::kColumns;
        synth::ui::LayoutOptions rowLayout;
        // `kGrownRowHeight` (88, not the sibling rows' 68) -- see
        // that constant's own comment for why a weight VALUE equal to the
        // target px height, alongside `AppendPageTabsRow`/
        // `AppendButtonRow`'s matching change below, resolves this
        // row's height EXACTLY at the default window, growing only the
        // encoder rows and leaving page tabs/Randomize/Reset pixel-
        // identical to today.
        rowLayout.main = synth::ui::Extent::Weight(FroggersEncoderGridLayout::kGrownRowHeight);
        rowLayout.cross = synth::ui::Extent::Weight(1.0f);
        rowLayout.padding = 0.0f;
        rowLayout.gap = FroggersEncoderGridLayout::kGap;
        builder.Row(FroggersNodeIds::EncoderRow(row), rowLayout, [this, firstEncoderIndex](synth::ui::Builder& b) {
            for (std::size_t column = 0; column < FroggersEncoderGridLayout::kColumns; ++column) {
                AppendEncoderCell(b, firstEncoderIndex + column);
            }
        });
    }

    // One encoder cell. Reads the SAME
    // `context_->uiState->slots[0]` snapshot whether it currently holds the
    // parameter grid or a drilled-in modulation-detail grid (Bank::
    // OpenModulationView/Deselect swap `visible_`'s contents; this surface
    // has no branch of its own for "which grid" -- see the drill-in note
    // below) -- and it is the ONLY place this surface reads a
    // `Parameter::UIState`.
    //
    // IMPORTANT: this loop must NOT
    // re-derive slot->parameter from `FroggersBankLayouts()`/
    // `PageParameter()`/`Crispy()`/`Crunchy()` -- those are
    // construction-time accessors that do not reflect modulation drill-in
    // substitution. `context_->uiState->slots[0].cells[ix]` already reflects
    // `Bank::VisibleParameter(ix)` (BankSlot::PopulateUIState publishes
    // exactly that), so this file already satisfies that requirement and did
    // not need to change to do so.
    //
    // A disconnected cell still holds its place in the grid (Braid4UI.hpp's
    // own EmitEncoderCell idiom): in this weight-resolved grid, omitting the
    // node entirely would let its siblings' weights redistribute and shift
    // position, silently RESEQUENCING the remaining cells on every drill-in
    // change. Always emitting the node keeps the grid geometry stable and is
    // the established Sheaf idiom this surface's own header comment points
    // at `Braid4UI::EmitEncoderCell`
    // (External/Sheaf/projects/synth/apps/braid-4/Braid4UI.hpp).
    // What that node draws is a separate question: a disconnected cell draws
    // a dimmed, disabled encoder (below) rather than nothing, so an
    // unavailable source reads as present-but-inert instead of a blank gap
    // in the grid. It stays unreachable either way -- no press/drag action,
    // no visualizer underlay -- while a disconnected source has no signal to
    // press, drag, or underlay.
    //
    // This cell carries no drill-level text. The drill-level indicator is a
    // dedicated header ROW spanning the grid's width, between the page tabs
    // row and the first parameter row -- see AppendModulationHeaderRow() and
    // FroggersNodeIds::kModulationHeader -- not a badge on this cell (its
    // job is only to go back a level; see AppendScopeCell's own comment
    // above for why the indicator lives in neither place). Verified:
    // FroggersSurfaceTests.cpp's
    // modulation_header_sits_below_page_row_and_above_parameter_cells
    // asserts nothing reading "BACK" is drawn anywhere in the tree.

    void AppendEncoderCell(synth::ui::Builder& builder, std::size_t ix) const {
        const bool showingModulationView =
            context_ != nullptr && context_->uiState != nullptr && context_->uiState->slotCapacity > 0 &&
            context_->uiState->slots[0].showingModulationView.load(std::memory_order_relaxed);

        synth::ui::EncoderDrawState state{};
        synth::ui::Visualizer* visualizer = nullptr;
        if (context_ != nullptr && context_->uiState != nullptr && context_->uiState->slotCapacity > 0) {
            const synth::BankSlot::UIState& slotState = context_->uiState->slots[0];
            if (ix < slotState.cellCapacity) {
                // `EncoderDrawStateFromParameter` reads only
                // `Parameter::UIState.values[]` (the post-fuego,
                // post-modulation published display center) -- never
                // `.rawKnobValue`.
                state = synth::ui::EncoderDrawStateFromParameter(slotState.cells[ix]);
                visualizer = slotState.cells[ix].visualizer.load(std::memory_order_relaxed);
            }
        }
        // Two separate flags: what this cell draws, and what it can be
        // reached by (press/drag/underlay) -- a disconnected cell draws a
        // dimmed disabled encoder rather than nothing, so the two need
        // independent names. `unreachableWhileDisconnected` covers
        // reachability: a disconnected source has no signal, so it stays
        // unreachable and underlay-free whether or not it is being drilled
        // into. `disabledCell` names the drawing decision -- true for every
        // disconnected cell, in or out of the modulation view, since
        // `BuildEncoderDrawCommands` itself early-returns `{}` for
        // `!connected` (External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp) and this app
        // overrides that with a dimmed render instead.
        const bool unreachableWhileDisconnected = showingModulationView && !state.connected;
        const bool disabledCell = !state.connected;
        state.hasVisualizerUnderlay =
            !unreachableWhileDisconnected && visualizer != nullptr && visualizer->Visible();

        // No frame is drawn: the parameter card's frame outline and the
        // encoder's own modulation ring are both emitted by ONE Sheaf
        // function, BuildEncoderDrawCommands
        // (External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp), from geometry this app does not
        // own: the ring's radius is `baseRadius = min(bounds.width,
        // bounds.height) * 0.43f` (inside `BuildEncoderDrawCommands`,
        // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp) while the frame is
        // `bounds` inset by a fixed 1px with a 6px corner radius
        // (also inside `BuildEncoderDrawCommands`,
        // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp) -- two different linear functions of the
        // SAME cell bounds this app supplies, so at this app's actual cell
        // size they collide (measured: ring outer edge 38.057px from centre
        // vs. frame inner edge 36.257px, a 1.80px overlap). The two edges'
        // slopes (0.43 vs. 0.5) mean a SMALLER cell only widens this
        // collision, never closes it, so shrinking the bounds this app
        // passes into BuildEncoderDrawCommands is not a usable fix. The one
        // app-facing lever is `EncoderDrawState::wantsFrame`
        // (External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp, defaults true) -- the same field Sheaf's own
        // MiniAppUI.hpp sets per-visualizer (External/Sheaf/projects/synth/apps/miniapp/MiniAppUI.hpp).
        // Set once, unconditionally, for every encoder cell -- this is the
        // surface's one call site into BuildEncoderDrawCommands (below) --
        // not per-bank or per-cell.
        state.wantsFrame = false;

        const std::string encoderId = FroggersNodeIds::Encoder(ix);
        if (!unreachableWhileDisconnected && visualizer != nullptr && visualizer->Visible()) {
            // Bump/comb transfer-function underlays and
            // modulation-source underlays render here automatically. The
            // underlay is deferred to the resolved bounds of its SIBLING
            // encoder cell via `overlayOf`
            // (External/Sheaf/projects/synth/include/synth/PortableUILayout.hpp) -- the same mechanism Braid4UI.hpp's own
            // EmitEncoderCell uses, needed here because the cell's own
            // bounds are not known until the layout resolves.
            synth::ui::LayoutOptions underlayLayout;
            underlayLayout.overlayOf = encoderId;
            builder.Draw(encoderId + ".visualizer", underlayLayout, [visualizer](synth::ui::Bounds extent) {
                visualizer->SetBounds(extent);
                return visualizer->Draw();
            });
        }

        // The drill-in press dispatches from `ControlStyle::action` (plain
        // click) and the drag from the separate `pointerDragAction` field --
        // no conflict, no post-Build() patch. Neither is set while
        // unreachableWhileDisconnected: a
        // disconnected cell in the modulation view is inert -- it still
        // draws, as a dimmed disabled encoder (below), but has no signal
        // to press, drag, or underlay.
        // `Draw` has no case in `metrics::IntrinsicFor`
        // (External/Sheaf/projects/synth/include/synth/PortableUIMetrics.hpp, `default: {0,0,0,0}`) -- an in-flow
        // Draw node needs an explicit `layout.main` or it resolves to zero
        // size (this file's header comment makes the same point about the
        // transport plates). `Weight(1)` makes the cell fill its equal share
        // of the row, exactly `Braid4CellLayout()`'s own square-cell idiom
        // (`cross` stays the library default `Weight(1)` too, filling the
        // row's height).
        synth::ui::ControlStyle cellStyle{};
        cellStyle.layout.main = synth::ui::Extent::Weight(1.0f);
        if (!unreachableWhileDisconnected) {
            cellStyle.action = synth::ui::Action::WithValue(FroggersActions::kEncoderPress, std::to_string(ix));
            cellStyle.pointerDragAction =
                synth::ui::Action::WithValue(FroggersActions::kEncoderDrag, FormatFroggersEncoderDrag(ix, 0.0f));
        }
        // A SINGLE-ROW 14-segment strip, sized to the longest approved label
        // (`kApprovedLabelGridColumns`), living ENTIRELY in the ~20px of
        // cell height added below the ring
        // (`FroggersEncoderGridLayout::kLabelBandHeight`) -- never inside
        // the ring's own sub-extent, so it structurally cannot intersect
        // the ring's drawn arc. `EncoderDrawState` has no field
        // to change Sheaf's own trailing block, but `BuildEncoderDrawCommands`
        // returns its command vector BY VALUE with that block appended LAST
        // (inside `BuildEncoderDrawCommands`,
        // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp) and `BuildFourteenSegmentCommands` is
        // public/inline -- so this app strips Sheaf's trailing block by its
        // exact, deterministic size and appends its own single-row strip
        // instead.
        const std::size_t bankIx = CurrentPageIndex();
        // On the LooP page at the top level: the Loop row shows its loop's
        // waveform, the grain playing and the moving playhead, and the Speed
        // row shows the stop band's two edges as red bars.
        const bool loopPageTop = bankIx == kFroggersLoopPageIndex && !showingModulationView;
        const std::size_t loopRow = ix / dsp::kLoopColumns;
        std::optional<dsp::LoopBank::View> loopView;
        if (loopPageTop && loopRow == static_cast<std::size_t>(dsp::LoopRow::Loop) && app_ != nullptr) {
            loopView = app_->Loops().ViewOf(ix);
        }
        const bool speedBand = loopPageTop && loopRow == static_cast<std::size_t>(dsp::LoopRow::Speed);
        builder.Draw(
            encoderId,
            [state, disabledCell, bankIx, ix, showingModulationView, loopView, speedBand](synth::ui::Bounds extent) {
                // `extent` is THIS cell's full resolved bounds, now
                // `FroggersEncoderGridLayout::kLabelBandHeight` px TALLER
                // than the ring alone needs (that constant is exactly how
                // much `AppendEncoderRow` grew each encoder row by). Handing
                // `BuildEncoderDrawCommands` the FULL extent would grow the
                // ring too (it derives `baseRadius`/`centerY` from
                // `min(width,height)` of whatever extent it is given,
                // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp) -- so this app instead hands it a
                // SUB-extent, anchored at the cell's own top-left origin
                // (unaffected by growth, since the label band is added
                // BELOW, not above), whose height is `extent.height` minus
                // the label band -- at the default window this resolves to
                // EXACTLY `kUnchangedRowHeight` (68.0px, bit-for-bit: see
                // `FroggersEncoderGridLayout`'s own comment for why the row
                // weights make this an exact division, not an
                // approximation), reproducing today's ring geometry
                // byte-identically. At other window sizes the ring still
                // scales with the window, just `kLabelBandHeight` narrower
                // than the full cell -- the SAME resize behaviour as before
                // the label band was added, offset by a constant. Both the
                // disabled and connected branches below share this same
                // sub-extent -- a disabled cell's ring occupies the same
                // geometry, just dimmer.
                const synth::ui::Bounds ringExtent{
                    0.0f,
                    0.0f,
                    extent.width,
                    std::max(0.0f, extent.height - FroggersEncoderGridLayout::kLabelBandHeight),
                };

                // Sheaf's trailing block size is exactly
                // kSheafLabelCommandsPerChar (15: 14 AppendCharacter
                // segment polygons -- 4 horizontal/G-bar + 6 vertical + 4
                // diagonal, in `AppendCharacter`,
                // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp, every one of which
                // returns a non-empty polygon at any real display size --
                // plus 1 unconditional decimal-point FillEllipse,
                // also in `AppendCharacter`,
                // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp) times kSheafLabelDefaultChars
                // (4, BuildFourteenSegmentCommands's own numChars default,
                // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp, `BuildFourteenSegmentCommands`)
                // = 60 commands, always, whenever
                // `BuildEncoderDrawCommands` is handed a `connected` state
                // -- both branches below force `connected` true (the
                // connected branch already has it; the disabled branch
                // forces it on a copy, see below), so both strip this same
                // trailing block by the same exact, guarded size. Guarded
                // (size >= that) so a cell that somehow emitted fewer
                // commands can never underflow.
                constexpr std::size_t kSheafLabelCommandsPerChar = 15;
                constexpr std::size_t kSheafLabelDefaultChars = 4;
                constexpr std::size_t kSheafLabelCommandCount =
                    kSheafLabelCommandsPerChar * kSheafLabelDefaultChars;

                if (disabledCell) {
                    // A disconnected source is inert and has nothing to
                    // report. Build a dimmed COPY of `state` -- never
                    // mutate the captured original, since it is not
                    // reused after this branch returns -- with `connected`
                    // forced true so `BuildEncoderDrawCommands` draws the
                    // ring instead of early-returning `{}`
                    // (External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp). `AdjustBrightness` is this
                    // app's existing dimming idiom
                    // (FroggersModulation.hpp's `FroggersModulationSlate::RegisterSources` et al.). An unavailable
                    // source cannot be affecting anything, so both
                    // indicator bitmasks AND the colour vectors they index
                    // into are cleared together -- leaving stale colours
                    // published while clearing only the masks would still
                    // satisfy `BuildEncoderDrawCommands`'s own bounds
                    // assert (External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp), but a disabled source
                    // must not still look wired to specific modulators or
                    // gestures.
                    // A disconnected source has no colour to dim. The slate
                    // publishes `Color::Off` for it (Rgb(0,0,0)), and
                    // `AdjustBrightness` darkens toward black, so scaling it
                    // is a no-op and the cell would render identically to a
                    // connected one. The disabled cell therefore carries an
                    // explicit muted grey: the body stroke is drawn from
                    // `baseColor` (EncoderDraw.hpp's own
                    // `ScaleAlpha(state.baseColor, 0.9f)`), so this is what
                    // makes it visible as a control and flat enough to read
                    // as unavailable.
                    // Deliberately NOT `pagestyle::kDisabledText` or
                    // `kDisabledButton` (External/Sheaf/projects/synth/include/synth/RuntimePageStyle.hpp). Those
                    // are the runtime chrome's palette for configuration
                    // pages; the encoder grid is a separate visual system
                    // coloured per modulation source, and this surface
                    // references that palette nowhere else. Reusing one of
                    // them here would couple the grid to the config pages'
                    // colour language to avoid repeating a grey. If the two
                    // ever should agree, that is a palette decision made
                    // once for both, not an include added here.
                    const synth::Color kDisabledCellColor = synth::Color::Rgb(90, 96, 100);
                    synth::ui::EncoderDrawState disabledState = state;
                    disabledState.connected = true;
                    disabledState.baseColor = kDisabledCellColor;
                    disabledState.modulatorsAffectingMask = 0;
                    disabledState.gesturesAffectingMask = 0;
                    disabledState.modulatorColors.clear();
                    disabledState.gestureColors.clear();

                    std::vector<synth::ui::DrawCommand> commands =
                        synth::ui::BuildEncoderDrawCommands(disabledState, ringExtent);
                    // No value readout on a disabled cell: strip Sheaf's
                    // trailing label block by the same exact, guarded size
                    // the connected branch strips below, and append
                    // nothing in its place -- an unavailable source has no
                    // value or label to show.
                    if (commands.size() >= kSheafLabelCommandCount) {
                        commands.resize(commands.size() - kSheafLabelCommandCount);
                    }
                    return commands;
                }

                std::vector<synth::ui::DrawCommand> commands = synth::ui::BuildEncoderDrawCommands(state, ringExtent);
                if (commands.size() >= kSheafLabelCommandCount) {
                    commands.resize(commands.size() - kSheafLabelCommandCount);
                }
                if (loopView) AppendLoopWaveform(commands, ringExtent, *loopView);
                if (speedBand) AppendSpeedStopBand(commands, ringExtent);

                // The label band: everything below the ring's own
                // sub-extent (`ringExtent.height`), i.e. exactly the added
                // `kLabelBandHeight` strip -- by construction this can never
                // reach up into `ringExtent`'s own [0, ringExtent.height)
                // span, which is the whole of what `BuildEncoderDrawCommands`
                // was given to draw into.
                const float bandTop = ringExtent.height;
                const float bandHeight = std::max(0.0f, extent.height - bandTop);
                const float plateWidth = extent.width * 0.94f;
                const float plateLeft = (extent.width - plateWidth) * 0.5f;
                const synth::ui::Bounds rowBounds{plateLeft, bandTop, plateWidth, bandHeight};

                const synth::Color cellColor = state.baseColor;
                const synth::Color onColor = synth::Brighten(cellColor, 0.45f);
                const synth::Color offColor = synth::Color::Rgb(
                    synth::kSurfaceBackground.r + 4, synth::kSurfaceBackground.g + 6,
                    synth::kSurfaceBackground.b + 6);
                // The plate matches the surface background so the label
                // band reads as glyphs sitting directly on the surface,
                // not a separate chip. It stays opaque because visualizer
                // underlays cover the whole cell, label band included.
                const synth::Color plateColor = synth::kSurfaceBackground;
                commands.push_back(synth::ui::DrawCommand::FillRoundedRect(
                    rowBounds, bandHeight * 0.15f, plateColor));

                // labels.md is the authority for what RENDERS here,
                // not `FroggersParamSpec::name`/`shortName`
                // (FroggersApprovedLabels()'s own header comment). Slots
                // 14/15 (Crispy/Crunchy) have no page spec, so they read
                // `FroggersApprovedGlobalLabel` instead. A modulation
                // drill-in view ALSO substitutes a DIFFERENT Parameter into
                // this same physical slot index (Bank::OpenModulationView,
                // External/Sheaf/projects/synth/src/ParameterModulation.cpp -- BankSlot::
                // PopulateUIState's cells[] then reflects that substituted
                // parameter, not the bank's own page layout; this is
                // exactly why this file's own AppendEncoderCell header
                // comment says this loop must NOT re-derive slot->parameter
                // from FroggersBankLayouts()) -- looking the approved list
                // up by (bank,slot) in that case would silently mislabel
                // the substituted control, and that substituted parameter
                // is outside labels.md's 86-entry scope in any case. This
                // one case falls back to the live `state.shortLabel`
                // (EncoderDrawStateFromParameter's own source).
                std::string approvedLabel;
                if (!showingModulationView && bankIx < kFroggersPageCount) {
                    approvedLabel = (ix < kFroggersParamsPerBank) ? FroggersApprovedLabels()[bankIx][ix]
                                                                   : FroggersApprovedGlobalLabel(ix);
                } else {
                    approvedLabel = state.shortLabel;
                }
                std::vector<synth::ui::DrawCommand> rowCommands = BuildEncoderLabelRowCommands(
                    approvedLabel, rowBounds, onColor, offColor, kApprovedLabelGridColumns);
                commands.insert(commands.end(), rowCommands.begin(), rowCommands.end());

                return commands;
            },
            cellStyle);
    }

    // The ring's centre and radius, as Sheaf's BuildEncoderDrawCommands
    // places them (External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp).
    struct RingGeometry {
        float centerX, centerY, radius;
    };
    static RingGeometry RingOf(synth::ui::Bounds extent) {
        constexpr float kInset = 4.0f;
        const float width = std::max(0.0f, extent.width - kInset * 2.0f);
        const float height = std::max(0.0f, extent.height - kInset * 2.0f);
        return {kInset + width * 0.5f, kInset + height * 0.5f - height * 0.03f, std::min(width, height) * 0.43f};
    }

    static void AppendLoopWaveform(std::vector<synth::ui::DrawCommand>& commands, synth::ui::Bounds extent,
                                   const dsp::LoopBank::View& view) {
        if (view.state == dsp::LoopState::Empty) return;
        const RingGeometry ring = RingOf(extent);
        const synth::Color yellow = synth::Color::Yellow;
        const bool recording = view.state == dsp::LoopState::Recording || view.state == dsp::LoopState::Closing;
        const float halfWidth = ring.radius * 0.68f;
        constexpr std::size_t kBars = 32;
        const std::size_t perBar = dsp::LoopBank::kPeaks / kBars;
        for (std::size_t bar = 0; bar < kBars; ++bar) {
            float peak = 0.0f;
            for (std::size_t j = bar * perBar; j < (bar + 1) * perBar; ++j) peak = std::max(peak, view.peaks[j]);
            if (peak <= 0.0f) continue;
            const float x = ring.centerX - halfWidth + 2.0f * halfWidth * (static_cast<float>(bar) + 0.5f) / kBars;
            const float dx = x - ring.centerX;
            const float room = std::sqrt(std::max(0.0f, ring.radius * ring.radius * 0.72f - dx * dx));
            const float h = std::max(1.0f, room * std::min(1.0f, peak));
            commands.push_back(synth::ui::DrawCommand::Line({x, ring.centerY - h}, {x, ring.centerY + h}, yellow,
                                                            std::max(1.0f, ring.radius / 22.0f)));
        }
        if (recording) {
            const float x = ring.centerX - halfWidth + 2.0f * halfWidth * view.taken;
            const float r = ring.radius * 0.13f;
            commands.push_back(synth::ui::DrawCommand::FillEllipse({x - r, ring.centerY - r, 2.0f * r, 2.0f * r},
                                                                   synth::Color::Rgb(229, 53, 43)));
            return;
        }
        const float top = ring.centerY - ring.radius * 0.72f, bottom = ring.centerY + ring.radius * 0.72f;
        const float grainX = ring.centerX - halfWidth + 2.0f * halfWidth * view.grain;
        if (std::fabs(view.grain - view.playhead) > 0.004f) {
            commands.push_back(synth::ui::DrawCommand::Line({grainX, top}, {grainX, bottom},
                                                            synth::ScaleAlpha(yellow, 0.9f), 1.5f));
        }
        // The playhead: white over a dark outline, so it reads against the
        // yellow bars.
        const float x = ring.centerX - halfWidth + 2.0f * halfWidth * view.playhead;
        commands.push_back(synth::ui::DrawCommand::Line({x, top}, {x, bottom}, synth::kSurfaceBackground, 5.0f));
        commands.push_back(synth::ui::DrawCommand::Line({x, top}, {x, bottom}, synth::Color::White, 2.5f));
    }

    static void AppendSpeedStopBand(std::vector<synth::ui::DrawCommand>& commands, synth::ui::Bounds extent) {
        const RingGeometry ring = RingOf(extent);
        for (const float edge : {dsp::kSpeedStopBandLow, dsp::kSpeedStopBandHigh}) {
            const float angle = synth::ui::EncoderGeometry::ValueToIndicatorAngle(edge);
            const float c = std::cos(angle), sn = std::sin(angle);
            commands.push_back(synth::ui::DrawCommand::Line(
                {ring.centerX + ring.radius * 0.74f * c, ring.centerY + ring.radius * 0.74f * sn},
                {ring.centerX + ring.radius * 1.1f * c, ring.centerY + ring.radius * 1.1f * sn},
                synth::Color::Rgb(229, 53, 43), std::max(2.5f, ring.radius / 9.0f)));
        }
    }

    // Whether the LooP page is the one Sheaf publishes as selected.
    bool LoopPageShown() const { return CurrentPageIndex() == kFroggersLoopPageIndex; }

    // One Randomize/Reset button. Random Hold swaps its fill and text colours
    // while it is on; `ControlStyle::selected` would only brighten the fill.
    // Off, it carries no colours and looks like its neighbours: white on the
    // fill both backends give a plain button. The text keeps a plain button's
    // size: 13 as the desktop app paints it, and 14 on a phone, where the size
    // also sets how wide the button is.
    void AppendCellButton(synth::ui::Builder& builder, const FroggersCellMap::ButtonCell& button,
                          synth::ui::Extent width) const {
        synth::ui::ControlStyle style{};
        style.layout.main = width;
        style.layout.cross = synth::ui::Extent::Intrinsic();
        if (button.action == std::string_view(FroggersActions::kRandomHold) && RandomHoldShown()) {
            style.color = synth::Color::White;
            style.textStyle = synth::ui::TextStyle{IsNarrowViewport() ? synth::ui::TextStyle{}.size : 13.0f,
                                                   synth::Color::Rgb(42, 47, 52), synth::ui::TextAlign::Center};
        }
        builder.Button(button.id, button.label, synth::ui::Action::Named(button.action), style);
    }

    // A row of buttons that share its width equally. `kUnchangedRowHeight`,
    // same reasoning as AppendPageTabsRow above.
    void AppendButtonRow(synth::ui::Builder& builder, const char* rowId,
                         std::span<const FroggersCellMap::ButtonCell> buttons) const {
        synth::ui::LayoutOptions rowLayout;
        rowLayout.main = synth::ui::Extent::Weight(FroggersEncoderGridLayout::kUnchangedRowHeight);
        rowLayout.cross = synth::ui::Extent::Weight(1.0f);
        rowLayout.padding = 0.0f;
        rowLayout.gap = FroggersEncoderGridLayout::kGap;
        builder.Row(rowId, rowLayout, [&](synth::ui::Builder& b) {
            for (const FroggersCellMap::ButtonCell& button : buttons) {
                AppendCellButton(b, button, synth::ui::Extent::Weight(1.0f));
            }
        });
    }

    // Read from Sheaf's own published state, so a controller holding it shows
    // here too.
    bool RandomHoldShown() const {
        return context_ != nullptr && context_->uiState != nullptr &&
               context_->uiState->randomHeld.load(std::memory_order_relaxed);
    }

    bool PageSelected(std::size_t bankIx) const {
        if (context_ == nullptr || context_->uiState == nullptr || bankIx >= context_->uiState->bankCapacity) {
            return bankIx == 0;
        }
        return context_->uiState->banks[bankIx].selected.load(std::memory_order_relaxed);
    }

    // Which page (index into FroggersBankLayouts(), same order banks are
    // created in -- FroggersParameters.hpp's Init() loop -- and the same
    // order `uiState->banks[]` is populated in, by bank index against
    // `ParameterManager::PopulateUIState`'s own `banks_` in
    // ParameterModulation.cpp) is currently
    // selected, for AppendEncoderCell's label-source lookup below. Same
    // default (0) PageSelected() above already uses when uiState isn't
    // ready yet.
    std::size_t CurrentPageIndex() const {
        return context_ == nullptr ? 0 : FroggersVisiblePageIndex(*context_);
    }

    void HandleAction(const synth::ui::Action& action) {
        // A UI-only flag, read by BuildTree()/RootBounds()/SidebarSlot()
        // alone -- never app_, and never gated on it: a bare-context
        // surface (no app_ attached, this file's own layout-only test
        // convention, e.g. BuildFroggersTreeAt()) still has to resolve
        // narrow layouts, since the layout is exactly what those tests
        // check.
        if (action.name == FroggersActions::kViewportMobileWeb) {
            viewportMobileWeb_ = action.value == "true";
            if (app_ != nullptr) app_->SetOnPhone(viewportMobileWeb_);
            return;
        }
        if (action.name == FroggersActions::kViewportWidth) {
            viewportWidth_ = FroggersParseFloat(action.value, 0.0f);
            return;
        }
        if (app_ == nullptr) {
            return;
        }

        // Generic, safe over the existing uiBus (see this file's header
        // comment): transport, scene select/blend, encoder drag.
        if (action.name == FroggersActions::kPlay) {
            // In plugin mode only the host's own playhead starts the
            // transport (SetPluginHostMode()'s own comment); a controller's
            // Play does nothing there, the same as the editor drawing no
            // Play button of its own.
            if (pluginHostMode_) {
                return;
            }
            // Play disarms the Freeze latch: a
            // latched Freeze holds the voice gate OPEN unconditionally
            // (FroggersAppCore's `setGate(gateOpen || FreezeLatched())`),
            // so starting the transport with the latch still engaged would
            // run the sequencer while every voice was pinned sustaining,
            // and leave the delay holding what it caught -- Play
            // would not actually return the instrument to playing. See
            // LatchThenTransport's own comment for the happens-before
            // ordering this relies on.
            StartTransport();
            return;
        }
        if (action.name == FroggersActions::kStop) {
            // See kPlay's own comment: in plugin mode only the host's own
            // playhead stops the transport.
            if (pluginHostMode_) {
                return;
            }
            // A later Stop always means stop, regardless of latch state.
            // See LatchThenTransport's own comment for the happens-before
            // ordering this relies on.
            StopTransport();
            return;
        }
        if (action.name == FroggersActions::kFreeze) {
            // Freeze is self-contained: engaging it stops the transport
            // itself ("The Freeze button alone reaches the
            // sustained drone" is the governing requirement), so the drone needs no separate
            // Stop press and a later Stop always means stop (see the kStop
            // branch above).
            //
            // ENGAGE (latch false -> true): same as the kStop branch above,
            // including SetDesiredTransportRunning(false) -- see
            // LatchThenTransport's own comment for why both the ordering
            // and the recorded intent matter here. Records whether the
            // transport was actually running right before it stops, in
            // freezeEngagedWhileTransportRunning_ below, for RELEASE to read.
            //
            // RELEASE (latch true -> false): returns the transport to where
            // it was when Freeze engaged. If it was running,
            // StartTransport() runs -- the same call the kPlay branch above
            // makes, so releasing Freeze is pressing Play. If it was
            // already stopped, this only clears the latch;
            // FroggersAppCore's existing "latch released while already
            // stopped" edge (`latchReleasedWhileStopped`, FroggersAppCore.hpp)
            // is what notices the plain atomic flip and runs the teardown
            // that silences the held drone.
            const bool engaging = !app_->FreezeLatched();
            if (engaging) {
                freezeEngagedWhileTransportRunning_ = FroggersTransportIsRunning(context_);
                LatchThenTransport(true, synth::MessageIn::Stop(NowMicros()), false);
            } else if (freezeEngagedWhileTransportRunning_) {
                StartTransport();
            } else {
                app_->SetFreezeLatched(false);
            }
            return;
        }
        if (action.name == FroggersActions::kRecord) {
            // See kPlay's own comment: in plugin mode a controller's Record
            // does nothing -- there is no capture to arm or export, and the
            // editor draws no Record button of its own either.
            if (pluginHostMode_) {
                return;
            }
            // Unlike Freeze's plain latch flip, Record can REFUSE (transport
            // stopped -- FroggersAppCore::
            // ArmRecording's own comment) and produces a result the host
            // cares about (captured audio to export). A refusal shows as
            // this surface's own transport notice (transportNotice_,
            // cleared once a recording arms or Play is pressed); a
            // finished capture with data is queued as a file export
            // (FroggersAppCore::QueueRecordingExport) for the engine's
            // installed handler to pick up -- a direct message-thread call,
            // same as kFreeze above and unlike the presses below, which
            // travel to the audio thread as a `MessageIn::AppCommand`.
            if (!app_->RecordArmed()) {
                if (!app_->ArmRecording()) {
                    transportNotice_ = app_->RecordRefusalReason();
                } else {
                    transportNotice_.clear();
                }
                return;
            }
            // Stop always finishes the take. The frame count is read inside
            // QueueRecordingExport(), after it has waited out a block still in
            // flight; read here it would miss that block's frames, and a take
            // that captured nothing is thrown away there, not left running.
            app_->StopRecording();
            app_->QueueRecordingExport();
            return;
        }
        if (action.name == FroggersActions::kRandomHold) {
            PushMessage(synth::MessageIn::ToggleRandom(NowMicros()));
            return;
        }
        if (action.name == FroggersActions::kSceneSelect) {
            // Scene 1/Scene 2 now toggle the blend to its extremes rather
            // than reassigning a stored-scene endpoint. Verified:
            // FroggersParameters.hpp wires `manager.SetSceneEndpoints(0, 1)`
            // once at Init() (fixed for this app's lifetime), and
            // Parameter::ComputeRawCenter's blend arithmetic
            // (External/Sheaf/projects/synth/src/ParameterModulation.cpp)
            // is `SceneCenter(leftScene) * (1-blend) + SceneCenter(rightScene)
            // * blend` -- blend 0.0 is pure leftScene (scene index 0), blend
            // 1.0 is pure rightScene (scene index 1). So scene index 0
            // ("Scene 1") -> blend 0.0, scene index 1 ("Scene 2") -> blend
            // 1.0, matching the button's own ordinal exactly.
            const std::size_t sceneIx = FroggersParseSize(action.value, 0);
            const float blend = sceneIx == 0 ? 0.0f : 1.0f;
            PushMessage(synth::MessageIn::SetSceneBlend(NowMicros(), blend));
            return;
        }
        if (action.name == FroggersActions::kSceneBlend) {
            // action.value carries the DISPLAYED 1.0-2.0 reading (see
            // AppendSceneBlendGroup()'s `b.Slider(...)` and
            // kSceneBlendDisplayOffset's own comment above), so the fallback
            // fed to FroggersParseFloat must be in that same displayed
            // domain -- kSceneBlendDisplayOffset (the bottom of the
            // displayed range, i.e. "no offset applied"), not a pre-offset
            // 0.0f. 0.0f would be a displayed-domain value that only happens
            // to land on the right blend (0.0, Scene 1's extreme) after the
            // subtract-and-clamp below coincidentally rescues it;
            // kSceneBlendDisplayOffset is the value that is actually correct
            // in the domain being parsed, not merely one that clamps to the
            // same place. Subtract the offset back out and clamp to [0,1]:
            // the message must still carry Sheaf's own 0..1 blend, and a
            // slider edge value (or a malformed action) must never push an
            // out-of-range blend.
            const float displayed = FroggersParseFloat(action.value, kSceneBlendDisplayOffset);
            const float blend = std::clamp(displayed - kSceneBlendDisplayOffset, 0.0f, 1.0f);
            PushMessage(synth::MessageIn::SetSceneBlend(NowMicros(), blend));
            return;
        }
        if (action.name == FroggersActions::kInputMode) {
            if (inputModeSelectedCallback_) {
                inputModeSelectedCallback_(action.value);
            }
            return;
        }
        if (action.name == FroggersActions::kInputSelect) {
            // Cycles to the next option in the list this surface was last
            // handed (SetInputOptions(), above) -- None -> Mod -> Pass ->
            // None. Applied to inputSelection_ directly (a live
            // render-state write, the same "surface owns this fact, the
            // plugin listens for changes" split pluginHostMode_ established
            // above) and handed to the plugin's callback so IT can
            // re-validate against the actual bus and decide consent --
            // this method never decides connectedness itself.
            const int count = static_cast<int>(inputOptionLabels_.size());
            if (count > 0) {
                const int next = (inputSelection_ + 1) % count;
                inputSelection_ = next;
                if (inputSelectionChangedCallback_) {
                    inputSelectionChangedCallback_(next);
                }
            }
            return;
        }
        if (action.name == FroggersActions::kEncoderDrag) {
            std::size_t position = 0;
            float delta = 0.0f;
            if (!ParseFroggersEncoderDrag(action.value, position, delta) || std::fabs(delta) < 0.0001f) {
                return;
            }
            PushMessage(synth::MessageIn::ParamIncDec(NowMicros(), /*slotIx=*/0, position, delta));
            return;
        }

        // The eight presses that travel as synth::MessageIn::AppCommand --
        // encoder press (drill-in cap), page select and its two carousel
        // arrows, Randomize All/Page, Reset All/Page -- mapped from their
        // action name to the app's own command number through one table.
        // The arrows do not resolve their own target or gate on
        // DrillLevel() here: FroggersAppCore::ApplyAppCommand does both, from
        // its own current page, on the audio thread. FroggersParseSize on an
        // action with no value (every command but encoder press and page
        // select) returns its 0 fallback, which every one of those commands
        // ignores, so one parse serves all eight.
        static constexpr struct {
            const char* actionName;
            FroggersCommand command;
        } kAppCommandTable[] = {
            {FroggersActions::kEncoderPress, FroggersCommand::kEncoderPress},
            {FroggersActions::kPageSelect, FroggersCommand::kPageSelect},
            {FroggersActions::kPagePrevious, FroggersCommand::kPagePrevious},
            {FroggersActions::kPageNext, FroggersCommand::kPageNext},
            {FroggersActions::kRandomizeAll, FroggersCommand::kRandomizeAll},
            {FroggersActions::kRandomizePage, FroggersCommand::kRandomizePage},
            {FroggersActions::kResetAll, FroggersCommand::kResetAll},
            {FroggersActions::kResetPage, FroggersCommand::kResetPage},
            {FroggersActions::kLoopPage, FroggersCommand::kLoopPage},
        };
        for (const auto& entry : kAppCommandTable) {
            if (action.name == entry.actionName) {
                PushMessage(synth::MessageIn::AppCommand(
                    NowMicros(),
                    FroggersCommandNumber(entry.command, context_ != nullptr ? context_->pressRandomHeld : std::nullopt),
                    static_cast<float>(FroggersParseSize(action.value, 0))));
                return;
            }
        }
        if (action.name == FroggersActions::kSwing) {
            app_->SetSwingPercent(std::round(FroggersParseFloat(action.value, kFroggersSwingMin)));
            return;
        }
        if (action.name == FroggersActions::kSwingTurn) {
            app_->SetSwingPercent(app_->SwingPercent() +
                                  FroggersParseFloat(action.value, 0.0f) * kFroggersSwingPerDetent);
            return;
        }
        if (action.name == FroggersActions::kBpm) {
            // Belt-and-suspenders -- the slider itself renders as a
            // non-interactive StatusText while slaved (AppendBpmControl(),
            // above), so this action should not even be reachable then; the
            // guard here means the audio-thread's own no-op
            // (MasterClock::SetTempoBpm's `syncConfig_.receiveClock` check)
            // is not the ONLY thing preventing a stray request from an
            // out-of-date rendered tree. Reads the same requested sync
            // configuration the audio thread reads (AppContext::
            // syncConfiguration), never a mirror this surface keeps.
            if (context_ != nullptr && context_->syncConfiguration && !FroggersExternallyClocked(context_)) {
                const float bpm = FroggersParseFloat(action.value, 120.0f);
                const float normalized = (bpm - kFroggersBpmMin) / (kFroggersBpmMax - kFroggersBpmMin);
                PushMessage(synth::MessageIn::SetTempoBpmNormalized(NowMicros(), normalized));
            }
            return;
        }
    }

    void PushMessage(const synth::MessageIn& message) {
        if (context_ != nullptr && context_->uiBus != nullptr) {
            context_->uiBus->Push(message);
        }
    }

    // Disarm the Freeze latch BEFORE pushing the transport message, not
    // after -- the two reach the audio thread by different paths
    // (freezeLatched_ is a plain release/acquire atomic FreezeLatched()
    // re-reads every sample; the MessageIn travels through MessageInBus's
    // ring buffer, drained once per block by Engine::DrainMessageBus()
    // BEFORE FroggersAppCore::ProcessBlock's per-sample transport-edge check
    // runs). Writing the latch first in this thread's program order, before
    // the Push() whose internal fetch_add is the release half of that ring
    // buffer's release/acquire pair, makes the write happen-before the
    // corresponding acquire load in MessageInBus::Pop -- and therefore
    // happen-before every later read on the audio thread this sample. This
    // order is deliberate, not cosmetic. SetDesiredTransportRunning records
    // the intent behind the push so a later audio-device renegotiation
    // (which resets MasterClock::TransportState() to Stopped out from under
    // the app, with no message of its own) can re-assert it.
    void LatchThenTransport(bool latched, synth::MessageIn message, bool running) {
        app_->SetFreezeLatched(latched);
        PushMessage(message);
        app_->SetDesiredTransportRunning(running);
    }

    std::uint64_t NowMicros() const {
        if (context_ != nullptr && context_->now) {
            return context_->now();
        }
        return fallbackTimestamp_++;
    }

    synth::AppContext* context_ = nullptr;
    FroggersAppCore* app_ = nullptr;
    ActionHandler outerHandler_;
    // See SetPluginHostMode()'s own comment. Defaults false, so every
    // existing construction of this class -- default constructed, this flag
    // never touched -- renders exactly as before.
    bool pluginHostMode_ = false;
    // Set only by kViewportWidth, which a browser shell dispatches to
    // report its own viewport width in CSS px. Purely a rendering choice
    // (RootBounds()/BuildTree()/IsNarrowViewport() above) -- it never
    // reaches the audio thread, same as pluginHostMode_ above. Defaults to
    // 0.0f (the desktop case, IsNarrowViewport()'s own comment), so every
    // existing construction of this class (default constructed, no such
    // action ever dispatched) renders exactly as before.
    float viewportWidth_ = 0.0f;
    bool viewportMobileWeb_ = false;
    // The refusal text shown in the transport row until a recording arms or
    // the transport starts. Set by HandleAction's kRecord branch and
    // cleared by StartTransport() (the kPlay branch, and the Freeze release
    // that resumes playing), read fresh into the transport row lambda every
    // rebuild, same per-frame idiom as pluginHostMode_/viewportWidth_
    // above.
    std::string transportNotice_;
    // Whether the transport was running the moment Freeze last engaged the
    // latch (HandleAction's kFreeze branch, ENGAGE side) -- read on the
    // matching RELEASE so releasing Freeze can return the transport to
    // where it was: StartTransport() if it was running, a plain latch clear
    // if it was already stopped. Meaningless while the latch is
    // disengaged; only ever read immediately after `engaging` reads false.
    bool freezeEngagedWhileTransportRunning_ = false;
    // See SetInputOptions()'s own comment. Defaults to just "None" (index
    // 0), the same "unavailable" reading a disabled/zero-channel bus
    // produces -- so a plugin-host construction that has not yet called
    // SetInputOptions() (there is no such window in production; only a
    // bare-context surface, e.g. FroggersSurfaceTests.cpp's layout-only
    // tests, would ever observe this default) renders the control exactly
    // as if the bus were disabled, never as if something were already
    // selected.
    std::vector<std::string> inputOptionLabels_{"None"};
    int inputSelection_ = 0;
    std::function<void(int)> inputSelectionChangedCallback_;
    std::function<void(std::string_view)> inputModeSelectedCallback_;
    mutable std::uint64_t fallbackTimestamp_ = 1;
};

}  // namespace synth_froggers

# src/ui

The window's components, in the `phazite_ui` static library, which the app and the tests link. There is one folder per
area, and each uses only the folders listed before it here (and `src/model/` and `src/services/`): `theme/`,
`components/`, `input/`, `devices/`, `timeline/`, `playlist/`, `pianoroll/`, `audioclip/`, `mixer/`, `browser/`,
`project/`, `versions/`, `shell/`. The UI reaches the song only through the model's functions, by IDs
([docs/architecture.md](../../docs/architecture.md)).

File names ending in `.*` stand for a header and its `.cpp`.

## theme/

| File | What it holds |
|---|---|
| `LookAndFeel.*` | `ui::LookAndFeel`, with its switches for less transparency and less motion (`ui::isMotionReduced (component)`), and `ui::setThemeColour()` and `ui::refreshTheme()`, which set the palette's colours again on a theme switch; `ui::isDrawnFocused()`, whether a control draws the keyboard focus's outline (the gallery marks some to show it: `ui::setShownFocused()`); `ui::paintTab()`, the one painter of every tab (an icon tab, the activity bar's; a view tab, a view area's and a tab bar's; a page tab, a device editor's pages and parts and the rest, each with its `TabLook`): its name bare, the one in front with its line on the side of what it shows; `ui::getConcentricCorner()`, `ui::setCardCornerGaps()` and `ui::getCornerInCard()`, the corner of a pill (a tab's wash and focus ring, a key's) in a corner of its panel's card, concentric with the card's, which the place that lays out its row sets, and none inside a panel moved into a window of its own, which `ui::setWithoutCards()` marks; `ui::paintListField()`, a list to pick from as a juce::ComboBox draws it and a button that opens such a list draws itself (the piano roll's lane chooser), its name left of its arrow (`ui::getListFieldNameArea()`); `ui::paintChoiceFrame()` and `ui::paintChoiceOption()`, a choice's one frame (which the component that lays its options out paints) and each option's chip; `ui::getKnobLanes()`, where each of a knob's marks lies, which the look and `ui::Knob` both draw by, and `ui::setOwnModulationLane()`, whether a knob keeps a lane inside its disc for the device's own modulation: the knobs of a device that has its own modulation (the Synth), every one, which its editor marks once (`ui::Knob::setCanShowOwnModulation()`). |
| `ButtonRole.*` | `ui::ButtonRole`, set on a text button with `ui::setButtonRole()`: whether it is a tab (it changes what you see) or an option of a choice (it changes a value), which the look draws it as; neither, a button. `ui::ButtonIntent`, what a button is for (act, toggle, pick, open, add), which every button declares where it is made or in its class (`ui::setButtonIntent()`; an option of a choice is a pick by its role) and the looks draw its key by (`ui::getButtonIntent()`). `ui::findButtonsWithoutIntent()`, the walk that names each button in a component that declares neither, which `tests/ButtonIntentTests.cpp` runs over the window and every device editor and the gallery's smoke test over its pages. |
| `Materials.*` | What the controls are made of in each look (`ui::Look`): the plate (the window's frame, a ground, a column, a panel's card on the ground and its rim, a modal card and its edge), the key (a button by its intent, its legend, its state and its shape: `ui::KeySpec`), lit (a key that is on) and its ink (`ui::getLitInk()`), the field (typed, read, picked; a choice's frame; a meter's well), the lamp (a switch's light; every lamp's mark out in the ink of the surface it sits on, muted, which no tint or wash turns unreadable), the slot (where a new thing goes), a knob's body, a track's colour mark (a capsule, `ui::drawTrackMark()`, its ends by the look) and a chosen row's wash in its own colour (`ui::drawRowWash()`), one function each, which every place that draws one calls. Classic draws each exactly as the window always drew; Porcelain its own (a grey table under matte plates, tiles for what changes the music, etched marks for the workspace's, the frosted glaze with a rim for what is on, translucent fields, a lit knob body), its keys, fields and thumbs filled and edged as rounded rectangles, which Direct2D draws as they are, what of a shape isn't one (a foot's shade, a crown, a slot's dashes) kept as a picture by its size, colour and scale, each other shape it adds made once for its size, a knob's body once for its size and scale, a plate's shadow once for the scale in nine pieces in its colour, and kept, the one used longest ago given up first (`ui::getMaterialsMade()` counts them for the tests); Slate its own (cut slate parted by scored lines, stone keys for what changes the music, engraved marks for the workspace's, what is on lit from within with its rim and its legend in amber, a bloom behind a lit face and a lit lamp's glow in the dark, inside the bounds, as masks kept by size and scale, which `ui::GlowsLeftOut` leaves out for the tests, fields as beds cut into the slate, empty slots in fern, a stone knob body), its shapes kept as Porcelain's; the window's frame colour (`ui::getFrameColour()`); a panel's card's corner in each look (`ui::getPanelCorner()`), which its rim and the pills concentric with it share; a track's colour as a line or a dot on a ground, deepened in the light mode to read 3:1 there (`ui::getTrackMarkInk()`, by the rule of a capsule's edge); the transport display's inks (`ui::getDisplayInks()`: Slate's amber digits); the time line grid's lines by level (`ui::getGridInk()`: Slate's fade by one ratio a level). `ui::getLook (component)`. |
| `DesignTokens.*` | The design tokens: the types (`Palette`, `ThemeName`, the seven themes, `everyTheme`; `Look` and `ThemeMode`, which make a theme with `getThemeFor()`, high contrast drawing the Classic way, and `getLook()`, `getMode()`, `isLightTheme()` of one; the token tables' rows), the tokens worked out from others, and the functions that read the themes' colours (`ui::getPalette()`, `getFamilyColour()`, `getChangeColour()`, `getTrackHue()`; in a component, `ui::getPalette (component)`). The tokens themselves are data in `resources/design/`, which the build makes into `PhaziteDesignTokens.h` in the build folder (`cmake/DesignTokens.cmake`), included here: edit the data, never the generated header. `replaceThemeColours()` puts a theme's colours read at run time in place of the built ones (the gallery's alone). |
| `ThemeFile.*` | `ui::readThemeFile()`: a theme's token file read at run time, as the build reads it, into its colours or its first mistake with its line; the gallery reads the theme files with it as they are saved. |
| `TrackHue.*` | `ui::getTrackHue (key, component)`: the hue a track colour (a track's, a clip's, a section's, a version branch's) is drawn in, in the theme of the component's look. The song holds a palette's key (`model/arrangement/TrackColours.h`) and each look draws it in a hue of its own, from the theme files' `track` group; every view draws a track colour through it, never the key's exchange colour. `ui::getTrackWash()`: a selected track header's wash of its colour over the surface, by the theme's mode. |
| `Icons.*` | The icons (`ui::Icon`, shown with `ui::IconButton` (quiet, a toolbar's, or bare: a disclosure chevron's icon alone, never washed) or drawn with `ui::drawIconWithin()`: by their design frames, their lines one weight at every size) and Phazite's logo, its own drawing in its own colours (`createLogo()`). The icons are Lucide's (ISC; `resources/icons/lucide/LICENSE`). |
| `KeptText.*` | `ui::KeptText`: a line of text a view draws at every frame (a chord's name, a bar's number, a clip's name), laid out once and measured once, drawn exactly as `Graphics::drawText()` draws it but without searching JUCE's shared cache of layouts at each call. |
| `Popups.*` | What pops up over the window: menus, tooltips and the pickers. Inside the main window they show on frosted glass, blurred by Phazite itself; elsewhere they are solid. It reads the system's settings for transparency and motion (`isTransparencyReducedBySystem()`, `isMotionReducedBySystem()`). `getContextMenuOptions()` places a right-click's menu where the pointer that pressed pressed, the mouse, a pen or a finger (a button's menu hangs from its button). |

The dark and light themes are VS Code's 2026 Dark and Light, and the sizes those of its Modern UI, under its MIT notice;
[docs/vscode-look.md](../../docs/vscode-look.md) says where each comes from.

## components/

The base controls and what the left panel's views share.

| File | What it holds |
|---|---|
| `Controls.h` | The base controls: `ui::Knob`, with the ring of its modulation; `ui::ValueStrip`, a knob drawn as a strip a row tall with its value (and its name) written on it and its modulation along its foot, for a dense table; `ui::Fader`, with the scale of its decibels beside it in the mixer's strips; `ui::FaderScale`; `ui::LevelMeter`, on that scale beside a fader. Knobs and faders are `ui::ValueSlider`s, which take a value typed in a field over them or their readout, and a burst of the wheel as one drag; a drag with Shift goes a fifth as far (`ui::FineDrag`, Shift taken at each step), and a knob's or a number field's goes on past the screen's edges with the mouse. `ui::ParameterAttachment` links a slider to a `phazite::ParameterHandle`, `ui::ToggleAttachment` a switch and `ui::ChoiceAttachment` a list; `ui::makeParameterMenu()` makes the menu a right-click on any of them shows (Automate, Delete Automation, Modulate), and `ui::ParameterMenuClicks` shows it on a switch's or a choice's right-click. |
| `WheelBurst.*` | A burst of the mouse wheel on a control as one gesture, until the wheel rests, a press, a key or the pointer leaving: knobs, faders and the graphs' handles turn through it. |
| `WheelLatch.*` | A turn of the wheel stays with what its first notch moved: every control that changes a value by the wheel (knobs, faders, number fields, the graphs' handles, the piano roll's velocities, the drum sampler's pads) asks before it takes a notch, so that one a scrolling view slides under a still pointer takes nothing and the view goes on scrolling. A turn ends at a rest of half a second, a press, a key, or a move of the pointer after a tenth of a second (or off the control that took it). |
| `ModulatorDrag.h` | What a modulator dragged onto a knob carries. |
| `ValueText.h` | How values read as text, and how typed text reads as values: decibels, pan, a parameter's units. |
| `ParameterText.*` | A parameter's value as text, read back as typed (a plug-in's by the plug-in, its switches' too, the window's input held meanwhile). |
| `WindowServices.*` | What a window offers the controls in it, found from any of them through its parents as the palette is (the hold while a plug-in reads a value typed): the main window owns its own, and a panel in a window of its own offers the main window's. |
| `TypedField.*` | The field a value is typed in, over a control or an automation point. |
| `ArmButton.*`, `TrackSwitch.*` | A track's arm switch, and its one switch for mute and solo, in its header and its mixer strip, each drawn by its painter (`ui::paintArmLamp()`, `ui::paintMuteSoloLight()`), which the gallery calls too. |
| `PeakBar.*` | The strip down a track header's right edge that shows how loud the track plays now. |
| `PowerSwitch.*` | The one on/off switch, a track's look, for whatever switches on and off. |
| `ScrollBarFade.*` | Shows an overlay scroll bar while the pointer is over what it scrolls, and fades it out after (at once, without fading, where the system shows less motion). |
| `DisplayTicker.*` | The one timer that brings the displays up to date (meters, device editors, and every view's look at values that tell it nothing: the mixer's strips, the inspector, the Devices view, the automation lanes, the bars), each at the rate it asks for and only while it shows, with what tells them whether to repaint (`ui::DrawnNumbers`), what starts a display afresh when it shows again (`Display::shownAgain()`), and a look at a rate of its own beside what a component is (`ui::TickedLook`). |
| `KeptComponents.h` | The components of what a view shows of a long list, kept by key: only those in view have one (the playlist's track headers, clips and lanes, the mixer's strips; and a channel's devices in its lists, all of them, `ui/mixer/DeviceLists.h`). A pass asks for those wanted, in order; one kept is the same object, a missing one is made while the pass's budget (`MakingBudget`, a part of a frame) lasts and the rest are owed to a later pass. Those no longer wanted go, before the pass asks or after it, but those in use stay (with the keyboard focus or the mouse pressed on them). |
| `ToolRow.*` | A row of a view's controls laid out from the left, which puts the least needed into its More menu where it is too narrow; each editor's tools and settings show in its area's tab row this way, the control at its end concentric with its panel's card's corner where the row runs on to it (`setCardCorner()`). `RowMenuButton`, a row's button that names what is chosen and opens its menu (the grid's, the piano roll's key and chord stamp). |
| `ViewTitle.*` | The title along a side panel view's top, with its actions (as VS Code's side bar): the left panel's views', and the inspector's, which names what it shows. |
| `SectionHeader.*` | A section's header that folds it: a group's row or a pane's, with its count's badge. |
| `ListRowHover.h` | Which row of a list is under the pointer. |
| `SightWatcher.h` | Whether a view can be seen (`isInSight()`), and what tells it as its panel, its tab or what holds them shows or hides: the inspector, the Devices view, the versions and the Project view build and read nothing while they can't be seen, and catch up as they show; the browser stops its preview and keeps a swap as it goes out of sight. The browser's and the Project view's timers run only while they can be seen (the inspector and the Devices view look at their values on the displays' ticker, which ticks only what shows). A panel moved into a window of its own, or back, is between two parents for a moment, which isn't going out of sight: such a move is told once it is over. |
| `ModalCard.*` | A card over the whole window, as VS Code's modal editor: the window dimmed behind it, its header (icon, title, Maximize, Close), its size following the window's; modal while it shows, its keys kept in it (the settings show in one: `AppShell::showModal()`). Two siblings in the window: a see-through backdrop and the card's opaque part in front of it, so that a repaint in the card paints nothing behind it. |

## input/

| File | What it holds |
|---|---|
| `CommandBridge.*` | The commands as JUCE's menus and key mappings see them, and the user's changes to their keys. |
| `InputGate.*` | The window's gate on keys: what holds the input now (the settings' card, the window's hold during a wait, a mouse button down), and the lists of the commands each lets a key run, which every key path asks; the card and the hold keep the mouse as modal components. |
| `KeyDispatcher.*` | The keys that run commands, where the gate allows them: priorities, held keys, the Shift rule, keys over plug-in windows, keys on other layouts. |
| `KeyShares.*` | What else a key does, as the shortcuts editor says it: the other commands it runs, which runs when, the computer keyboard's notes. |
| `KeyboardLayout.*` | The keys by their places, and what the layout in use types at each (JUCE workarounds W47, W48). |
| `Keymap.*` | The keymaps. |
| `KeymapStore.*` | The user's changes to the keymaps, kept in the settings. |
| `CommandUI.*` | Menus and tooltips that show commands with their shortcuts. |
| `LibraryDrag.*` | What a dragged browser item carries, or a track dragged into the browser; and `DropReadout`, what a drop target says a drop there does or why it does nothing, which the hint bar shows; `describeInstrumentDrop()`, those words for an SFZ instrument over a track or a device's line, of plain values. |
| `ComputerKeyboard.*` | The computer keyboard as a MIDI keyboard, by the keys' places. |
| `WindowKeys.*` | The main window's keys: the computer keyboard is asked before the shortcuts. |
| `PluginKeys.*` | Lets play, stop and the computer keyboard work over plug-in windows. |
| `PresetPick.*` | A preset picked, by any way a preset is picked: put at once, or, where its sampler plays an instrument of a sound pack that isn't installed, the pack offered first (the window's offer, the shell's card) and the preset put where it was asked once the pack is in; and the same offer for a project's missing instrument. |
| `TextFieldRelease.*` | Gives the keys back to the shortcuts when a press lands outside the text field that has them. |

## devices/

The menus that add instruments and effects, and the editors of Phazite's own devices, which the Devices view shows.

| File | What it holds |
|---|---|
| `DeviceMenus.*` | The menus that add instruments and effects, or replace one: each dropped from its button, or as a submenu of a device's menu (Replace). |
| `DeviceEditors.*` | The editor of each of Phazite's own devices, from one table of the devices' types: its own, or, for one without (the tests' devices), the controls of its parameters (`createParameterEditor()`: `ParameterControls` in the shared frame, in parts of eight that show a page at a time in a short dock). They work through the model's `DeviceHandle` and `ParameterHandle`s. |
| `DeviceEditorBase.*`, `DeviceLayout.*` | The frame every editor is built on: columns of titled parts (Title Case, drawn as given; a part may be untitled, with no title's row, named under tabs by its content's title) that stack, show under tabs (a part's switch in its tab) or narrow, and pages of them where the dock is narrower, under a bar whose tabs that don't fit whole go into its More tab's menu, so that every editor fits the default dock without scrolling; a part that makes room for its controls (`ParameterControls::wrapWhereNarrow()`) wraps them into more rows in a column narrower than their knobs, a third of the dock, as tall as that there (`DeviceLayout::Part::heightsAt`); a part with a picture takes the width its view has to spare (`Part::takesWidth`); an untitled part of a device's main knobs, large, with compact ones at the right end of their row, level with its foot (`makeHeroPart()`: the Reverb's Decay and Size with its Width, the Limiter's Gain and Ceiling with its Release). A column may spread (`setSpreads()`): its parts side by side where they fit, else the first beside the others under tabs, else one over another where they fit so, else all under tabs, and a view of such columns takes what it needs of the width its neighbours spare first; a part that stands at the end (`Part::standsAtEnd`) sits at the right end of its column at its own width, at the others' foot where it spreads; a part may have a control in its title's row (`Part::titleControl`, an oscillator's table), in the tabs' row after them where it fits beside them, which then keep their names' widths whichever part shows; and, in a column that takes notes (`setTakesNotes()`), a word after its title, faint (`setPartNote()`, "not used"), under tabs its tab faint and the word in their row after them, the tabs at their names' widths from the start. A view's columns may lie in rows instead (`setRows()`, a mode's `ModeParts::mainRows`: the Sampler's sound drawn over its rows of groups), an untitled group level with a titled one in its row; a column may lead every page (`setPinned()`), or do so only where the others fit beside it at their least widths, else take a page of its own (`setPinnedWhereRoom()`, the drum pads). An editor's views: its Main and a More view, or views of its own, named (`setViews()`), side by side where they fit, a view shown by a click (`showViewOnClick()`, a band's name in the Multiband's table) taking, for a double-click's time, a press where the click's was, so that the second click of a double-click lands on nothing it shows; modes (`setModes()`), each a Main and a More, chosen in the header (a choice's tabs, `ChoiceTabs`). The header row along the top holds the modes or the views' tabs, what the whole device is set by (`addHeaderChoice()`, `addHeaderSwitch()`, `addHeaderPictures()`, a component of the editor's own with `addToHeader()`), each in every mode or one, in rows more where they don't fit beside the modes (a choice too wide for a row as a list, and the first beside the More button as a list there where its buttons don't fit there), and the More button; the corner (`setCorner()`) is a column at the right beside every view and page. The theme's `paintTab()` paints the tabs, the pages' bar's (`PageTab`) and the header's alike. |
| `DeviceWindowContent.*` | An editor in a window of its own, out of the Devices view (`src/app/PluginWindow.h`): as wide as the window, its parts wrapping into rows, scrolling when the window is shorter. |
| `ParameterControls.*` | A parameter's controls, in a grid of cells (a knob and a gap wide, the knob and its name's and value's lines tall, or as wide as its name and widest value need) that narrows to its width and, where its part makes room (`wrapWhereNarrow()`), wraps into more rows where its knobs don't fit side by side (`getHeightForWidth()`); each control by what its parameter is (a knob; a choice's buttons, `ChoiceButtons`, with words or pictures, a stepped knob or a list, by its count; a switch, `ParameterSwitch`, a button with its name), or as its entry asks (`ParameterEntry::showAs()`); in a dense table, value strips (`Size::strip`, each column named once above it, the rows' heads at their left: `setRowHeads()`, or, narrower than its least, a row at a time, its controls named and wrapping: `showRowAlone()`; `Size::namedStrip`, each strip with its name on it); a control unnamed where its words say what it is (`ParameterEntry::withoutName()`); the name a grid shows for a control (`getNameOf()`); faint and still where its entry's test says it does nothing (`doingSomethingWhile()`), or sharing its cell with another (`swapsWith()`); `ParameterControls::showParameters()` shows a set of them. A grid reads its parameters from a `ParameterSource`: a device's handle, or a list of descriptions with a handle for each (a modulator's). Editors name a device's parameters as `devices::DeviceParameter`, by the device's enum or its function for a part's field (`ParameterEntry`: the parameter, the name shown under its control, and what it does there where not its own help), never by their IDs' text or a plain number; `getParameterOf()` gives a parameter's handle so, and `getAllParameters()` with `readValues()` a device's values as one list, read once a refresh. A control's tooltip (`describeParameter()`) says what the parameter does (`ParameterInfo::help`), its range and where it starts. |
| `DeviceGraph.*` | Graphs' axes, spectra and histories, the responses' little pictures the EQ's band tabs and the filter's types share (`makeResponseIcon()`), and the grammar every graph's handles keep, as a knob does (`HandleDrag`: a drag from the value set by hand, as far as the pointer goes and a fifth as far with Shift, Escape taking it back; a double-click for the defaults, a right-click for the parameters' menus with Type a Value..., the readout and the tooltip of the handle under the pointer), and the wheel turning one (`WheelGesture`). A graph declares its handles (`Handle`: what each moves, where it is, a point, a line or an area, how near the pointer must be and its rank where they overlap, its cursor and words), made again as its values or size change; the drag finds the one at a place, keeps which is under the pointer and which is dragged, and lights, points at and describes it, and the graph draws them, the lit one lit. |
| `LevelHistoryView.*` | A dynamics device's last two bars at the song's tempo, its key on the same time line, over the beats and bars: a line through its readings (the compressor's and the limiter's, a reading every half millisecond from their trails, brought in by `TrailReader`), each at the middle of the time it covers, a reading kept for each half pixel column at most. |
| `SidechainMenus.*` | What a device's sidechain listens to, a track or a bus, picked inside the device under the word every DAW prints on its picker, Sidechain. |
| `GraphDot.*` | A graph's one dot, which a drag from anywhere on the graph moves (through `HandleDrag`), as far as the pointer goes, lit while the pointer is over it or a drag holds it; and the lit ring every graph draws around the handle a press takes. |
| `SynthParts.*` | The synths' envelope, LFO and filter views, and the parts the Synth's, the FM synth's and the Sampler's editors build of them alike (`SynthEditorBase`: the Filter part, an envelope's, an LFO's and the Voice part, each from which of the device's parameters they are and what differs), their controls in one order in every instrument, the device's own after them: Type, Slope, Cutoff, Resonance, Key; Attack, Decay, Sustain, Release and their curves; Shape, Rate or its note by Sync, Sync, Depth; Mode, Glide, Glide Mode, Bend. |
| `SweepPicture.*` | The picture Motion's three modes share, with their LFO. |
| `DeviceTint.*` | Each device's colour. |
| `DynamicsCurve.*` | A dynamics device's curve (`src/devices/dynamics/DynamicsCurve.h`) as the multiband's bands and the compressor show and edit it, on its own decibel axes, drawn as it plays: by dragging, and by numbers (its corner's readout of a point and its line's ratio, Type Values..., the arrow keys). |
| `ModulatorEditor.*` | Modulators' editors, on the frame (`DeviceLayout`, `ParameterControls` from a `ParameterSource` of the modulator's parameters): its pictures first (its output, a step sequencer's steps, a breakpoint envelope's points, which drag, bend, type in and move from the keyboard), then its parameters in cells. |

The editors, one pair of files each: `AgeEditor` (two media, each a page of its own), `CompressorEditor`, `DelayEditor`, `DrumSamplerEditor`, `EqEditor`,
`FilterEditor`, `FmEditor`, `LimiterEditor`, `MotionEditor` (three modes, each a picture of its own), `MultibandEditor`,
`ReverbEditor`, `SamplerEditor`, `SaturatorEditor`, `StereoEditor`, `SynthEditor`, `TimeEditor` (three modes, one picture
that follows the mode, and Engage in the header), `TunerEditor` (a dial of the pitch of what comes in), `VocoderEditor`. Among them:

| Editor | What it shows |
|---|---|
| `EqEditor.*` | The EQ on the shared frame: one untitled part, its eight band tabs (a band's number after its shape's curve, in its colour) over the graph of its curves and spectra with a dot for each band, the Output and the Phase at the graph's right, and the selected band's row under both, a cut's Slope in its Gain's cell, its Dynamic's Amount and Threshold showing while its switch is on. |
| `DrumSamplerEditor.*` | The kit's name in the header. Main: sixteen of the drum sampler's 128 pads, beside a map of them all, and the selected pad's panel: its sound with its envelope's handles and its controls, which follow the pad selected (with `ParameterControls::showParameters()`); its names shown without the kit's shared word (`getShownPadName()`). More: the pad's filter, sweep, layers and settings, and the kit's level. |
| `SamplerEditor.*` | The sampler's four modes, each a Main in rows: the sound drawn with its markers, loop and slices, its name, its root key as a note chip that plays it, and Find Root Key in its corner; a sound dropped on it loads, and an SFZ file its instrument; under it the mode's own controls, then the amp, the filter and the level. In Instrument mode, the instrument's button and menu and its part in the drawing's place. More: pitch, voice, the shapes of the amp and filter, the filter envelope and the LFO. |
| `SamplerInstrumentView.*` | The sampler's instrument in Instrument mode: none (a sentence and Choose), loading (a bar of the files read, polled by the loads' count), failed (why, with its file and line, Reload and Choose), or loaded (its regions mapped over a keyboard, kept as a picture, with a summary for screen readers, its size and a line of what it left out that opens a card to copy); an SFZ file dropped on it loads, another file is the sound (which the editor plays in the mode before Instrument), outlined over the map while held over it; and the words for each, its counts with their thousands apart. |
| `FmEditor.*` | The FM synth's three views: Operators (the algorithm drawn with the harmonics its operators make, an overview of the four as a table of value strips, whose rows a click selects, and the selected operator's envelope, tone, pitch, curves and scaling), Voice & Pitch Envelope, and Filter & LFO (its filter's envelope beside its filter, switched at its title). |
| `SaturatorEditor.*` | The curve as it plays (lopsided with Colour, in steps with Crush), lit as far as the sound reaches, beside the wave in and out; its six shapes as pictures of their curves in the header; and the Band, switched at its title, over the spectrum in and out with the band lit between its edges, which drag, and Listen. |
| `AgeEditor.*` | Two tabs, Record and Tape: a record turning off its centre as far as the wow swings it, with a speck where each crackle came, or a tape's two reels turning at the wow's rate, its line breaking where a dropout comes; under it a strip of its pitch over the last seconds; then its parts in the order the sound goes through them (Wobble, Drive, Noise, Stereo, and Tone with the Low Cut and the High Cut), each with a switch at its title. |
| `DelayEditor.*` | The echoes, taking the width, with the band they keep under them, the Low Cut's and High Cut's knobs at its ends; beside them the Time (or Note) and the Feedback, large, then Sync, Link, the right's time (faint and still while linked), the modulation and the Duck; the Character, Ping-Pong and a wide Freeze in the header, and the Transition under More. |
| `ReverbEditor.*` | Four tabs along its top that are its modes, Room, Plate, Hall and Impulse, each the map of its tail (in Impulse, its response, a sound dropped on it, and under it the Source and Choose Sound) beside every value its handles move, its Width at the right end of the Decay's and the Size's row (`makeHeroPart()`), and no corner. |
| `MultibandEditor.*` | The multiband's editor: in Main the bands across the spectrum, their crossovers and levels dragged there and each band's gain reduction drawn in it, over the bands' table of value strips; where the dock is narrower than the table, a band's row at a time under tabs; in More the band opened by its tab (or its name in Main), its controls, its curve (`DynamicsCurve.*`), Monitor and the Sidechain part. |
| `CompressorEditor.*` | Three modes in its header, each a Main and a More: Compress, its characters in the header, its curve beside its history over its knobs, its Drive and sidechain (the picker, its cuts and Listen) under More; Duck, its sidechain's picker in the header, its history (its threshold a line to drag) over its knobs, its cuts and Listen under More; and Transient, its history (its gain a line about the middle) beside its punch and sustain over its speed and low cut. The corner, Output and Auto Makeup, is every mode's, each faint where its mode doesn't use it. |
| `FilterEditor.*` | The filter's types as picture buttons in its header, drawn with the EQ's shapes (`makeResponseIcon()`); its response and spectrum taking the width, Cutoff and Resonance large, Slope, and the Drive group (Clean or Driven, Drive, Quality), each faint where the type or the drive leaves it nothing to do. |
| `VocoderEditor.*` | The carrier's four buttons in the header, and with them the carrier track's picker, faint but for Track, whose pick makes Track the carrier in the same step; the bands' lights taking the width, then one part of the Pitch (faint but for the Buzz), Formant and Unvoiced large, and the Output at the right end; the Range and the Response under More. |
| `StereoEditor.*` | The switches as one row of named buttons in the header, in the order the sound goes through them; the half disc of what it plays, taking the width, with the bar named Phase under it; Width and Spread large over the Bass, then Balance over Output. |
| `TunerEditor.*` | The dial, the whole editor under the header, its note as large as its height allows; the Reference, a field of its own, and Mute in the header. |

## timeline/

What the playlist shares with the piano roll and the audio clip editor.

| File | What it holds |
|---|---|
| `TimelineEditor.*` | The time line, grid and tools of an editor, which holds a part for each of its jobs (the files below) and runs them together. The tools show in the tab row of the area that shows the editor (`getToolRow()`), and where a drag has what it moves, which the hint bar shows (`getDragReadout()`). A scroll by hand (the overview, the wheel, the rows' scroll bar, a pan) goes through `scrollViewTo()` and `scrollRowsTo()`, which move the view at the display's next frame, once for all the mouse reported, gliding sideways; and a drag held near or past an edge (`autoScroll()`), which the frames scroll as fast as the pointer is far out, placing what it drags again from the view each shows. `addTimelineCommands()` registers the time line's commands, which act on the editor used last. |
| `KeptSong.*` | What an editor keeps of the song and paints from: the tempo map as a value (`model/transport/SongTempoMap.h`), the loop as the ruler shows it, and the song's versions it was told of and asked at, with the one rule for what is kept by the song's version (`keepIfReadSince()`). Made in the editor's member initialisers, so that it is told of each change before the derived editor. |
| `EditorView.*` | The view: a `TimelineView`, the time origin it doesn't scroll back past, and the whole step of pixels it starts on (one at 100 %, two at 150 %), so that the view always starts on a whole pixel of the screen. |
| `TimelineParts.*` | The parts that draw the time line, each added with `addTimelinePart()` and placed with `placeTimelinePart()`: it shows through a window on whole pixels (`TimelinePartWindow`), which clips it there while continuous scrolling moves it by parts of a pixel. What stays in view as the song scrolls (a clip's tag) is placed in `getShownTimeline()`. |
| `TimelineScrolls.*` | The scrolls by hand on their way, which the next frame takes, their glide, whether the display's frames come, a drag held at an edge, which the frames scroll, the parts of a step the wheel and drags past an edge have scrolled, and how long the time line is in its scroll bar. |
| `PlayheadFollow.*` | Following the playhead while the song plays: turning the page or scrolling continuously, paused by a scroll, and the beat heard at the frame shown. |
| `TimelineGrid.*` | The grid: its settings, its size at the view's zoom, snapping from the view's origin, and the lines drawn of it. |
| `ToolChoice.*` | Which tool is in use, and the rules of choosing one: keys that spring back, a tool chosen during a drag taking over as it ends. |
| `ZoomHistory.h` | How the editor was zoomed before each Zoom to Selection and Zoom to Fit, for Zoom Back. |
| `SmartTool.*` | The tools: the Smart Tool, the default, whose drag does what the place it starts on says, and the others, each doing one thing, picked with FL Studio's letters (Esc returns to the Smart Tool). |
| `SongPlaceText.*` | Places and lengths as text: "17.3.2" and "2 bars 1.5 beats". |
| `TimelineView.*` | What an editor shows of the time line: the first beat in view and the zoom, and the column a line or an edge at a beat is drawn in, rounded from the beat's own place so that it moves with the song (`beatToColumn()`); a line that changes along the song, a lane's, goes through `getLineSamples()`. |
| `TimelineGesture.*` | What the editors' tools share while the mouse is down: each kind of drag a class behind one interface (`TimelineDrag`: start, move, finish, cancel, which ways the view scrolls at the edges, the hint bar's words), which a press makes, running from the press or as a candidate that starts once the mouse has moved far enough (until then the press is a click); and the press (`TimelineGesture`), which drives it, with the drag's one undo step and what was selected as the mouse went down, which Escape puts back. Each editor's and lane's drags are in the files of its area. |
| `TimelineOverview.*` | The whole time line in miniature along the time bar's top, which is the editor's horizontal scroll bar, with the editor's marks. |
| `FrameLog.*` | What the display's frames did while the song played, written to Phazite's log as it stops. |

## playlist/

The playlist, which reaches the song by IDs through the model's `src/model/arrangement/PlaylistModel.h`.

| File | What it holds |
|---|---|
| `Playlist.*` | The playlist, and the painter of its Add track row (`ui::paintAddTrackRow()`), which the gallery calls too. |
| `PlaylistParts.h` | Its parts, declared. |
| `PlaylistRows.cpp` | The tracks' rows and their clips. |
| `PlaylistTools.cpp` | The tools: what a press in the lanes does, and the drag it makes. |
| `PlaylistDrags.*` | The drags in the lanes, a class for each kind: clips moved, trimmed, faded, slipped, painted, muted or deleted, a crossfade, a time range, the Select and Zoom tools' rectangles, and the view panned. |
| `PlaylistDrops.cpp` | What is dropped on it. |
| `PlaylistAutomation.cpp` | The automation lanes under the tracks. |
| `PlaylistTracks.cpp` | The track headers' clicks, drags and menus, with the playlist's commands. |
| `PlaylistRecording.cpp` | What is being recorded: a clip growing on each track as it comes in. |
| `TrackHeader.*` | A track's header, on the panel's surface: its colour mark and its folders' rails down its left, each a part of one mark running on from row to row (`ui::StripRuns`), a selected one washed in its colour. |
| `ClipComponent.*` | A clip, with an audio clip's waveform (`ClipWaveform.*`). |
| `ClipWaveform.*` | An audio clip's waveform as the playlist and the audio clip editor draw it, from what the model gives of the clip (`AudioClipModel.h`: `getClipWaveformInfo()`); and `ClipWaveforms`, which makes them, with the cache of their files' levels (JUCE's thumbnails), their files opened in the background, never in a paint, and closer in than the levels the samples of the stretch in view, read in the background for the read alone: the main window owns it and hands it to the views. |
| `SectionsStrip.*` | The song's sections in a thin band of the time bar above the bar numbers, each dragged with everything in it. |
| `TempoLane.*` | The tempo lane under the bar numbers while the song's tempo changes: its points dragged, its lines ramped and bent, with its header. |
| `ChordLane.*` | The chord lane under the tempo lane, with its header. |
| `TrackHeights.*` | How tall tracks are shown, and the taller and shorter commands. |

## pianoroll/

The piano roll, which reaches the notes by their IDs through the model's `src/model/notes/NotesModel.h`.

| File | What it holds |
|---|---|
| `PianoRoll.*` | The piano roll. |
| `PianoRollParts.h` | Its parts, declared. |
| `PianoRollRows.cpp` | The rows. |
| `PianoRollCommands.cpp` | The transforms, the menus of its settings in the tab row (the key, the chord stamp, the next note) and the commands. |
| `PianoRollNotes.cpp` | The note grid. |
| `PianoRollNoteTools.cpp` | The note grid's tools: what a press does, and the drag it makes. |
| `PianoRollDrags.*` | The note grid's drags, a class for each kind: notes moved, resized, painted, deleted or muted, the Select and Zoom tools' rectangles, and the view panned. |
| `PianoRollLanes.cpp` | The keys, the velocity lane and the transform bar. |
| `PianoRollControlLane.cpp` | The controller lane, in the velocity lane's place while a controller is chosen, and the chooser of what that lane shows. |
| `DrumRows.*` | Which rows a drum track shows, in what order. |

## audioclip/

| File | What it holds |
|---|---|
| `AudioClipEditor.*` | One audio clip in the song's bars, by its ID through the model's `src/model/arrangement/AudioClipModel.h`, zoomed and scrolled within its audio down to a sample, with an overview of it along the top: its edges and fades as handles on its audio, its warp markers and the hits in its audio along its top, which a drag snaps to, and its gain, pitch, reverse and tempo in its tool row. |

## mixer/

The mixer, the Devices view and the inspector.

| File | What it holds |
|---|---|
| `MixerView.*` | The mixer. |
| `ChannelStrip.*` | A channel's strip. |
| `DeviceSlots.*` | A strip's device slots. |
| `DeviceLists.*` | What the lists of a channel's devices share (a strip's slots, the Devices view's column, a container's chains): each device's component kept by its ID (`DeviceItems`, on `KeptComponents`), an effect's name dragged to move it, and where a drop of it lands and the line that shows where. |
| `StripParts.*` | What strips share, and with the inspector and the Devices view: a channel's kind in words, its send to a return (`SendControl`, a strip's slot or the inspector's row; `SendControls`, a channel's, kept by their returns) and the menu that adds one, with the words its button says it in (`describeNewSend()`). |
| `MasterStrip.*` | The master's strip. |
| `DevicesView.*` | The Devices view, the lower panel's Devices tab: the devices of the lower panel's one track, the clip editor's too (the model's `getShownChannel()`), which the playlist's header and the mixer's strip light and its area's tab row names (`Panels.*`), so that the view names none. Down its left, a column of the channel's whole chain, a track's instrument, then its effects one under another, as FL Studio's mixer stacks its slots, a container one line among them, then its modulators; beside it, the device clicked, as wide as the rest of the dock. |
| `ModulatorSlots.*` | A track's modulators and macros as chips in the Devices view, whose editors pop out over the window. |
| `ContainerEditor.*` | A container in the Devices view: its macros beside its chains side by side, each a card with its devices, or beside the device of it clicked there, under the path back to them. |
| `Inspector.*` | The properties of what is selected: a track's, clips', a section's or the song's. |

## browser/

| File | What it holds |
|---|---|
| `Browser.*` | The browser. It also saves presets and shows them, swaps a pad's sound or a device's preset in place (Swap) with its strip over the search, and names collections in a field over its tree; renames and deletes the user's own presets from their rows. |
| `FilterBar.*` | The filters under its search. |
| `SoundView.*` | What a sound selected in the browser holds, under its tree: its waveform, whether it is a loop (at what tempo, how many bars) or a one-shot, how long it lasts, and its format. |
| `PluginPicker.*` | The plug-in picker (F8). |
| `CataloguePage.*` | Get More Plug-ins and Sound Packs (`browser.getMore`), in the window's modal card: the catalogue's free plug-ins by category, then the sound packs (Phazite's own first, through `services/SoundPack.h`), a filter, the buttons that show one part of the list (`Show`), and each row's one button whose word is its state (Install, Cancel with the share downloaded, Remove, Update, Open Its Page; a pack's failed install adds Install from a File...), through `services/CatalogueInstalls.h`. Every word it shows is in one place at the top of its `.cpp`. |
| `TreeState.*` | What the browser's tree shows of its rows, as a value: the rows open by their paths, the row selected and how far it is scrolled, which each of its roots holds and its tree is brought to; and the open rows as the settings keep them between sessions. |

## project/

| File | What it holds |
|---|---|
| `ProjectView.*` | What the project holds, in the left panel, through the model's `src/model/project/ProjectContents.h`: the song's notes, the audio files it plays (a missing one to locate, those nothing plays to clean up), its plug-ins (a crashed one to reload) and its MIDI links (each to remove). |

## versions/

The project's versions ([docs/design/versions.md](../../docs/design/versions.md)).

| File | What it holds |
|---|---|
| `VersionsView.*` | The Versions view in the left panel. The branch, with its menu; a version saved with its name and note; the changes since the last one, by track (or a merge's lines, what it will take whole, then its conflicts, each switched between its three values); the history of every branch's versions, each on its branch's line, a version opened by a click to show what it changed, each line restorable from it, and opened in the song's place by a double-click; between the versions, the automatic saves (the song as it was while it differed from its last version), folded into a row where there are several. Then Undo History, the song's undo steps, a click going back or forth to one. It lays out and paints from the model's description of it (`src/model/versions/VersionsViewModel.h`), and does nothing while the description is the one it shows. |
| `BranchPicker.*` | The versions' quick inputs: Switch Branch..., Rename Branch..., Merge Branch..., Delete Branch... and Rename Version.... |

## shell/

The window's content and everything around the views.

| File | What it holds |
|---|---|
| `AppShell.*` | The window's content: it owns the views and the bars, wires their callbacks, lays out the bars, places the cards over the corner, and registers the commands that belong to no part; it shows the card that offers a preset's missing pack, the offers in line one pack at a time. |
| `ShellLayout.*` | The window's layout, which AppShell hands its panels to: which panels show, how large, which fills the window and which is in a window of its own (`PanelLayout`), what the left panel shows (`LeftPanel`), which views each area holds and which shows (`ViewPlaces`), which of them have a tab for what is selected and what a plain click on a header or a clip shows (`updateTabsShown()`, `followClick()`), the dividers' drags, the panels' corner buttons and cards, kept in the settings as they change and read back as the window opens, and the commands that change them. |
| `ActivityBar.*` | The activity bar down the window's left edge, whose icons show the left panel's views: the browser, the project and the versions. |
| `TitleBar.*` | The title bar: Phazite's logo, the menus, Undo and Redo beside the command search, the panels' switches and, on Windows, where it is the window's own, the window's buttons and what its frame does where. |
| `TopBar.*` | The transport bar, its controls in groups, with the playhead's place and time as fields that move it, and A/B, which opens the last version in place of the song, live, and goes back to Now, while there is one to compare with, with what is open or heard beside it. |
| `TransportDisplay.*` | The transport's display: its readouts (`ui::DisplayField`, `ui::DisplayButton`) and the box with the lines between them that the top bar paints under them (`ui::paintDisplay()`), which the gallery makes and paints too. |
| `TempoStretchPanel.*` | What a tempo change stretches, under the transport bar's tempo field while the tempo changes. |
| `StatusBar.*` | The status bar: the save state, the plug-ins still loading, the audio output, Low Latency's switch, the CPU, and between them the hint bar. |
| `StatusItem.*` | One of the status bar's items: its text, its icon, its bar of progress, lit while a switch is on; one with an action (`setAction()`) lit under the pointer, taking the keys from Tab and showing their focus; made by the status bar and the gallery. |
| `HintBar.*` | The hint bar, which shows a drag's readout while one moves something (a time-line editor's, or a drop target's `DropReadout`, read where the pointer is while a button is held), for a few seconds what a command made that its name doesn't say (copies that didn't fit), and otherwise the guide's next step. |
| `Guide.*` | The guide whose next step the hint bar shows. |
| `Lessons.*` | The lessons of Help > Lessons. |
| `LessonCard.*` | The card that shows a lesson's step, with a ring around the control it is about. |
| `DeviceNotices.*` | The notices of audio devices plugged in, each offering to switch to its device. |
| `NoticeCard.*` | The card the lessons and the device notices show in, in the bottom right corner, where VS Code shows its notifications. |
| `Notices.*` | What Phazite tells without asking anything (a song exported, a problem saving), in cards over the others, each with a button for what to do next, in place of dialogs; and what the open project tells in them as it happens (`ProjectNotices`: an edit that started a branch while a version was open, MIDI learn and what it linked). |
| `CommandPalette.*` | The command palette. |
| `Panels.*` | The two areas of views, one over the other, their tabs bare names (`paintTab()`, `ui/theme/LookAndFeel.h`) and the shown editor's tools after a line beside them: by default the Playlist and Mixer tabs over the clip editor's tab (which shows the piano roll or the audio clip editor as the selection asks) and the Devices tab. Each view moves between the areas by its tab, and the settings keep where. A view has a tab only while it applies to the lower panel's track (the clip editor's goes while that is a folder, a return or the master), and comes back showing if it was the tab chosen last. After the tabs, the track whose content the shown tab shows (`ui::TrackTag`: the clip editor's track, the Devices view's channel), its mark and its name, which go before any tool does. |
| `PanelLayout.*` | Which panels show, which one fills the window and their sizes, and where a divider's drag takes them (`withDividerDragged()`: each panel's limits, the window's room, where it snaps shut and opens again), what a layout shows (`arrange()`), a divider's double-click (`resetSize()`) and an activity bar icon's click (`pickLeftView()`), with the buttons in each panel's corner. |
| `SettingsPanel.*` | The Settings, as VS Code's Settings editor, in the window's modal card: a search with its count, Clear and Filter (@modified), the table of contents beside a sash and one list of every setting under its group's title, each a row with its control in the settings' colours, its modified line and Reset Setting; a switch's row its command's name and description; the Audio rows set the device through the engine context; Shortcuts is a page of its own. It reads its rows again once a turn of the message loop, however many changes told of meanwhile (a row a click changed at once), greys a switch whose command can't run now, and polls at the displays' ticks only what tells no one. |
| `ShortcutsEditor.*` | The Shortcuts page's list, as VS Code's Keyboard Shortcuts editor: search by name or key, the keys of every command, changed in a card that says what else a key does. |
| `Welcome.*` | The welcome window; its page of Phazite's own packs ends with More sound packs..., which opens the catalogue's packs. |
| `PackRow.*` | One sound pack as the window offers it: what it is, its download with its progress and Cancel, why one failed with the release's page, and Install from a File...; the welcome window lists one for each pack. |
| `PackCard.*` | The card that offers the sound pack a preset (or a project's missing instrument) needs, with the pack's row and Cancel, which stops the download or install it started, and tells the window once the pack is installed; another card shown over it hides it until that card closes, its work going on (`ownsWork()`). |
| `NewProjectPanel.*` | The new-project window. |
| `ExportPanel.*` | The export window, for the song or its stems. |
| `ProgressPanel.*` | The progress window: what is in progress (a render such as a freeze or a bounce, or a wait), naming a plug-in a render has waited for as long as a hang takes. |
| `CleanUpPanel.*` | The window of Clean Up Unused Audio. |
| `ProgressionsPanel.*` | The Chord Progressions window. |
| `AboutPanel.*` | The About window: Phazite's version, copyright and the notice its licence asks for, and every licence it ships, from the model's `src/model/engine/AppInfo.h`. |
| `UpdatePanel.*` | The Updates window, with what the menus and the settings' icon say of an update (`getUpdateCommandName()`, `isUpdateWaiting()`). |

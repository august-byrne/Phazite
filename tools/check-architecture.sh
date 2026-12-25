#!/bin/sh
# Checks that Phazite's code keeps to its architecture rules (CLAUDE.md, "Architecture rules"; docs/design.md,
# section 24). It counts what the rules forbid in src/, and Tracktion Engine in src/, tests/ and tools/, plus
# includes and CMake source paths that Linux wouldn't find, and compares each count with its budget in
# tools/architecture-budget.txt. Every count must equal its budget, and budgets only go down: a commit that
# removes matches lowers the budget (--update), and a commit that raises one on purpose says why in its message,
# with a line
#     Architecture-Budget-Raise: <rule> <old> -> <new>: <reason>
# A rule that a commit adds to the budget file, or drops from it, raises nothing.
# Some rules count what is left of includes that must go (only_down below). Their budgets can't be raised, whatever the
# message says, but in one case: a merge with a commit that has no budget for the rule, whose code was never held to it,
# may set the budget to the merged code's count. Where all that a merge joins have the rule, the highest budget among
# them is the limit, as for every rule.
#
#   sh tools/check-architecture.sh [--base REV]  check the working tree: print each count with its budget and,
#                                                for a count over its budget, the files whose count grew since
#                                                REV (default HEAD)
#   sh tools/check-architecture.sh --staged      check the staged code against the staged budgets, and that no
#                                                budget is above HEAD's (in a merge: HEAD's or MERGE_HEAD's);
#                                                prints problems only (.githooks/pre-commit runs this)
#   sh tools/check-architecture.sh --update      lower each budget whose count is lower (it never raises one)
#   sh tools/check-architecture.sh --list RULE   list every match of one rule in the working tree
#   sh tools/check-architecture.sh --count REV   print each rule's count for the code of a commit or a branch
#   sh tools/check-architecture.sh --range ARGS  check that every commit of "git rev-list ARGS" (one argument,
#                                                such as "main..HEAD") that raises a budget has its
#                                                Architecture-Budget-Raise line, and that none raises one that only
#                                                goes down (.githooks/pre-push runs this)
#   sh tools/check-architecture.sh --ci          what CI's Checks job runs: the check compared with the pull
#                                                request's base or the commit before the push (the first of
#                                                $PHAZITE_CI_BASES that is an ancestor of HEAD, else where the
#                                                branch left origin/main), then --range over the commits since
#   sh tools/check-architecture.sh --self-test   check the counting and the budget logic on built-in examples
#                                                (every other mode does this first)
# The rules (the layers: src/app uses src/ui, src/ui uses src/services, src/player and src/model, src/services uses
# src/player and src/model, src/player, which plays, records and renders the song and hosts its plug-ins, uses
# src/model, the song and what edits it, which stands without the player; both use src/engine, Phazite's engine-neutral
# playback engine, and src/sandbox, what Phazite shares with the helpers that host plug-ins, and these two use
# src/devices, the devices' engine-neutral DSP, which the layers above may use too; src/host, the helper program, uses
# src/sandbox, and nothing uses it; src/gallery, the design tokens' gallery, uses what src/ui may, and src/ui, and
# nothing uses it; and every layer uses src/text, the text a user reads, which uses no other layer and no JUCE):
#   upward-includes           includes from model, player or services into ui or app, from model or player into
#                             services, from model into player, from ui into app, from engine into model, player,
#                             services, ui, app or sandbox, from sandbox into engine, model, player, services, ui or
#                             app, from host into engine, model, player, services, ui or app, from any other layer into
#                             host or gallery, from gallery into app, from devices into any other, or from text into any
#                             other
#   layer-juce-modules        JUCE modules (juce_events/..., in <...> or "...") included in a layer that has a list of
#                             those it may include (juce_modules below) and that aren't on it: devices and engine have
#                             juce_core, juce_audio_basics and juce_dsp, sandbox juce_core, juce_events and
#                             juce_audio_basics, and text none. Outside text, a window module counts in
#                             model-window-includes too, and juce_data_structures in model-juce-trees.
#   ui-folder-order           includes in a folder of src/ui of one that comes later in their order (ui_folders below:
#                             theme, components, input, devices, timeline, playlist, pianoroll, audioclip, mixer,
#                             browser, project, versions, shell), or of another that the order doesn't name.
#   model-base-upward         includes in src/model/base of another folder of src/model: the others stand on base, which
#                             stands without them. Its budget only goes down.
#   model-editing-to-player   includes of the player's files (player_files below: what plays, records and renders the song
#                             and hosts its plug-ins) in the rest of src/model, which edits the song and stands without
#                             them. One in src/model/base counts in model-base-upward too. Its budget only goes down.
#   model-message-manager     JUCE's message manager named in those same files, which edit the song: juce::MessageManager,
#                             MessageManagerLock and the JUCE_ASSERT_MESSAGE_... macros. They have jobs run on the main
#                             thread, and ask whether they are on it, through what the program gives them
#                             (src/model/base/MainThread.h). The player's files name JUCE's.
#   model-window-includes     JUCE window modules (juce_gui_basics, juce_gui_extra, juce_opengl, juce_video)
#                             and juce_graphics, which they draw with, included in model, player, services, engine,
#                             sandbox or devices
#   model-window-references   JUCE window classes (juce::Component, juce::KeyPress...) named in model, player,
#                             services, engine, sandbox or devices
#   model-undo-steps          undo steps begun, renamed or counted, or the song's history moved (beginStep,
#                             renameStep, noteMoveByHand, undoStep, redoStep, takeBackOpenStep, keepLastSteps,
#                             dropRedoStepsPast) in model, player or services outside the undo code
#                             (src/model/commands/Undo.cpp and the history itself, SongHistory)
#   model-include-loops       model, player and services files whose includes lead back to themselves
#   ui-internal-includes      the internal/ headers of the model and the player (each area's own, for these two, the app
#                             and the tests) included in ui or gallery
#   ui-undo-steps             undo steps begun (UndoStep) or the song's history named (SongHistory), in ui, app and
#                             gallery
#   flat-files                C/C++ files directly in src/model, src/player, src/ui, src/engine, src/sandbox, src/host
#                             or src/devices instead of an area's folder
#   unresolved-includes       #include "..." lines in src/, tests/ and tools/ that name no file with its exact
#                             case (next to the including file, else from src/)
#   cmake-sources             source paths in CMakeLists.txt that name no file exactly, and C/C++ files in src/
#                             or tests/ that it doesn't list
#   tracktion                 Tracktion Engine anywhere in src/, tests/ or tools/: an include of one of its
#                             headers (tracktion_engine/, tracktion_graph/, tracktion_core/ or any other
#                             tracktion_* module), a te:: or tracktion:: name, or a namespace that names it
#                             (namespace te = ..., namespace x = tracktion..., using namespace tracktion).
#                             Phazite has no Tracktion Engine; nothing may name or include it.
#   thread-kills              calls that can end a thread by force, in src/, tests/ or tools/: stopThread with a
#                             time limit (anything but -1 or nothing), killThread, and JUCE's ThreadPool, which
#                             ends a thread that hasn't stopped within half a second. On Windows a thread ended so
#                             can leave a lock it held held for ever (the system's loader lock, held by a thread
#                             still starting, hung every thread started after it): stop a thread with
#                             stopThread (-1), and run jobs with phazite::BackgroundJobs.
#   ui-design-literals        colours, font sizes and corner radii written as literals in src/ui, src/app and
#                             src/gallery outside src/ui/theme, where the design tokens are (resources/design,
#                             made into C++ for src/ui/theme/DesignTokens.h): a juce::Colours name (but
#                             transparentBlack and transparentWhite, which mean no colour), juce::Colour or
#                             Colour::from... with a number first; a number as a font's size (FontOptions, Font,
#                             getNumberFont, withPointHeight, FontOptions().withHeight, Graphics::setFont); a number as
#                             the corner of fillRoundedRectangle, drawRoundedRectangle or addRoundedRectangle, in a
#                             call whose arguments end on its line; and a const, constexpr or static named for a corner
#                             or a font's or text's size (corner, noteCorner, fontHeight, textSize...) set to a number.
#                             Layout arithmetic (removeFromLeft (36), reduced (2), a component's height), line
#                             thicknesses, alphas, and sizes worked out from tokens or geometry (TextSize::body * 0.8f,
#                             area.getHeight() / 2.0f) aren't counted. Its budget is 0, as every rule's, and stays
#                             there: where no token fits, add one.
#   immer-outside-model       includes of the immer library's headers (immer/...) in src/ outside src/model: the
#                             song's values (src/model/base/internal/ValueArea.h) stay inside the model, and the layers
#                             above get Phazite's own types of it. The model and the tests include them through
#                             src/model/base/internal/Immer.h, the one file that includes immer's headers itself.
#   juce-undo                 juce::UndoManager or juce::UndoableAction named anywhere in src/: the song's undo
#                             history is Phazite's own (SongHistory, src/model/base/internal/SongHistory.h).
#   juce-xml-reads            JUCE's readers of XML named in src/ outside src/devices/core/OutsideXml.cpp
#                             (juce::parseXML, juce::parseXMLIfTagMatches, juce::XmlDocument and so its parse() and
#                             getDocumentElement(), getXmlFromBinary, ValueTree::fromXml): XML from outside Phazite is
#                             read through devices::parseOutsideXml(), which refuses a text holding a character
#                             reference left open or a document type, which JUCE's reader reads past the end of.
#   model-juce-trees          lines in src/model, src/player, src/engine, src/sandbox and src/devices that name ValueTree
#                             (as a word: juce::ValueTree, a comment's too) or juce_data_structures (its include): the
#                             song and what plays it hold no JUCE tree; the model's own tree is ElementTree
#                             (src/model/base/internal/ElementView.h). juce::XmlElement and juce::XmlDocument don't
#                             count, nor src/services (its settings are a juce::PropertiesFile). Counted in comments
#                             too, unlike the other rules: a line, once however many it names. The model still
#                             reaches juce_data_structures through juce_audio_processors, the plug-ins' headers
#                             (model/devices/DeviceType.h, model/plugins/...), which the rule can't see and which
#                             names no tree of the model's.
#   user-text                string literals in src/ (but src/gallery, a designer's tool that isn't installed) with
#                             two letters in a row (or letters joined by slashes, "A/B"): the text a user reads, which
#                             belongs in the strings table (resources/strings/en, src/text/README.md). Units (dB, ms,
#                             Hz, st, bpm...) count. Not counted: what is plainly no sentence (a name in code such as
#                             osc1On or snake_case, a CONSTANT_NAME, a dotted name such as edit.undo or notes.json,
#                             words-joined-by-hyphens, a path with a dot or two slashes, a URL, file types such as
#                             *.wav;*.flac, a --switch, a hex number with # or 0x, a digit or a colour's 6 or 8 digits,
#                             markup such as &amp;), and what code names,
#                             saves or logs: the value of an ID or a key (.id = "...", typeID = "...", a list
#                             {...}IDs[] = { ... } over any number of lines), an argument of a call that takes a name
#                             in code (Identifier, getProperty, setProperty, getChildFile, Thread, setComponentID, an
#                             XmlElement's attributes, a call whose name ends in ID...), the other side of a
#                             comparison (==, !=, startsWith, contains...), what an assertion or a log says (jassert,
#                             static_assert, DBG, writeToLog, std::cerr..., also on the lines below until its brackets
#                             close), the project file's names (Schema.h, SchemaDescription.h, Schema.cpp) and a VST3
#                             state's chunks (src/sandbox/core/Vst3State.cpp). The name a text of the table is saved
#                             by, written beside it ({ "Kick", words::kick }), and a literal pasted onto a macro's
#                             argument (band "Mode", "point" #n "X") aren't either; one pasted onto another literal
#                             ("a" "b") counts with it, once. A literal that is none of those and still no user text
#                             says so: "// not user text: <why>" on its line, or alone on the line above; a block of
#                             them (a namespace or a function of such words) by "// not user text in the block below:
#                             <why>" alone on the line above it, to the line where its braces close; a marker whose
#                             block doesn't open on the next line or the one after it marks nothing. Raw string
#                             literals aren't counted (src/ has none). What it can't tell from a name in code, a single
#                             word in small letters ("mono", "off") and such words joined by hyphens, isn't counted:
#                             those are moved by reading the file, not by the count.
#   utf8-views                juce::String made from a view's data() in src/: juce::String (x.data(), x.size()) or
#                             juce::String (x.data()), which reads the bytes as ASCII (an assertion in a debug build,
#                             mojibake past ASCII; the second reads past the view too). phazite::toString
#                             (std::string_view), src/model/base/Utf8.h, reads UTF-8.
# Comments and the text of string and character literals don't count (but for user-text). A C/C++ file in src/
# outside the eleven layers fails the check whatever the budgets.
# Exit codes: 0 = every count equals its budget (and every raise checked says why); 1 = a count differs from
# its budget, a budget that only goes down went up, a file is in no layer, or a name in player_files has no file;
# 2 = it couldn't run; 3 = the counts match, but a budget went up (--staged: above HEAD's; --range and --ci: without
# its Architecture-Budget-Raise line).
# It needs git and a POSIX sh and awk ($AWK if set; CI runs it with dash and mawk). On Windows, run it with
# Git's sh, for example from Git Bash or Claude Code's Bash tool.

cd "$(git rev-parse --show-toplevel)" || exit 2

# Settings. Lists of paths are separated by spaces.
# What begins an undo step or names the song's history (an extended regular expression), counted in src/ui, src/app and
# src/gallery: the UI holds the history only as an opaque pointer, a command's undoTarget (its own beginStep, a timeline
# gesture's, asks the model).
undo_functions='UndoStep|SongHistory'
# The undo code: the model files that may begin a step or move the song's history.
undo_implementation='src/model/commands/Undo.cpp src/model/base/SongHistory.cpp src/model/base/internal/SongHistory.h'
# The JUCE modules a layer may include, as CLAUDE.md lists them (rule layer-juce-modules): the layer, a colon, and its
# modules with commas between, or nothing for none. A layer that isn't here may include any.
juce_modules='devices:juce_core,juce_audio_basics,juce_dsp engine:juce_core,juce_audio_basics,juce_dsp sandbox:juce_core,juce_events,juce_audio_basics text:'
# The folders of src/ui in the order CLAUDE.md gives them: each may include those before it (rule ui-folder-order).
ui_folders='theme components input devices timeline playlist pianoroll audioclip mixer browser project versions shell'
# The player's files in src/model (rule model-editing-to-player): a folder, with a / at its end, or a file by its name from
# src/model/ without internal/ and its ending, which stands for its header, its internal/ header and its .cpp. With no name
# here, src/model has no player: the rule counts nothing, and not_player_files isn't looked at.
player_files='engine/ playback/ plugins/ devices/InstrumentLoads devices/PlayedDevice devices/SamplerInstruments mixer/Freezing mixer/LevelSource mixer/PlayedLevels modulation/PlayedModulators project/ContextPlayer project/DawProjectExport project/Export transport/AudioRecorder transport/Capture transport/CountIn transport/Playback transport/PlaybackModel transport/Recording transport/RecordingModel transport/Take'
# The files in the player's folders that aren't the player's, named in the same way.
not_player_files='engine/AppInfo engine/AudioFiles plugins/DeviceStore plugins/LoadedPlugins plugins/PluginState'
# The rules whose budget only goes down: what they count still has to go. On one line, in single quotes, as --range reads it
# in the script of each commit that it checks (own_only_down).
only_down='model-base-upward model-editing-to-player'

budget_file=tools/architecture-budget.txt
awk=${AWK:-awk}
gha=0
[ "${GITHUB_ACTIONS:-}" = true ] && gha=1

usage() {
    echo "usage: sh tools/check-architecture.sh [--base REV | --staged | --update | --list RULE | --count REV |" >&2
    echo "       --range \"REV-LIST ARGS\" | --ci | --self-test | --help]" >&2
    exit 2
}

mode=check base= rule= rev= range=
case ${1:-} in
    '') [ $# -eq 0 ] || usage ;;
    --base) [ $# -eq 2 ] || usage; base=$2 ;;
    --staged | --update | --ci | --self-test | --help) [ $# -eq 1 ] || usage; mode=${1#--} ;;
    --list) [ $# -eq 2 ] || usage; mode=list rule=$2 ;;
    --count) [ $# -eq 2 ] || usage; mode=count rev=$2 ;;
    --range) [ $# -eq 2 ] || usage; mode=range range=$2 ;;
    *) usage ;;
esac

# The counting and the budget logic. It reads sections, each starting with a line "@name [argument]"; the lines
# of a file's contents start with "=", so that no line of a file can start a section.
#   @absent               paths that @files lists but the code doesn't have (this section comes first)
#   @files                C/C++ and other paths under src/, tests/ and tools/, one per line
#   @tree                 every line of those files as git grep prints it: [revision:]path:line:text
#   @status N             git grep's exit code
#   @cmake                CMakeLists.txt
#   @budgets              the budget file that is checked
#   @head-budgets NAME    HEAD's budget file, and MERGE_HEAD's in a merge (one that has none is an empty section)
#   @base-budgets NAME    the budget file of the revision compared with
#   @counts, @base-counts what mode count printed for the code, and for the revision compared with
#   @merge-counts HASH    (--range) what --count printed for a merge, for those that mode range asks for (this comes first)
#   @commit HASH, @commit-only-down, @commit-budgets, @parent-budgets   (--range, self-test) a commit ("hash subject",
#                         then its message), its check script's only_down, its budget file, and each parent's (one that has
#                         none is an empty section)
#   @expect RULE N        (self-test) what the built-in examples must count
# Modes: count, list, check, staged, update, range and self-test. The program holds no escape sequences, which
# awks treat differently: BS, DQ and CR are a backslash, a double quote and a carriage return, and q (set on the
# command line) is a single quote.
awk_program() {
    cat <<'AWK'
BEGIN {
    setup()
    if (mode == "list" && !(listing in known)) {
        fatal("There is no rule called " listing ". The rules: " ruleList() ".")
        exit
    }
}

function setup(    i, j, k, n, s, parts, modules) {
    BS = sprintf("%c", 92)
    DQ = sprintf("%c", 34)
    CR = sprintf("%c", 13)
    special = "//|/[*]|R" DQ "|" DQ "|" q
    W = "[^A-Za-z0-9_]"
    CXX = "[.](c|cc|cpp|cxx|h|hh|hpp|hxx|inl|ipp|mm)$"
    BUDGETS = "tools/architecture-budget.txt"

    ruleNames = "upward-includes layer-juce-modules ui-folder-order model-base-upward model-editing-to-player"
    ruleNames = ruleNames " model-message-manager model-window-includes model-window-references model-undo-steps"
    ruleNames = ruleNames " model-include-loops ui-internal-includes ui-undo-steps flat-files unresolved-includes"
    ruleNames = ruleNames " cmake-sources tracktion thread-kills ui-design-literals immer-outside-model juce-undo model-juce-trees"
    ruleNames = ruleNames " user-text utf8-views juce-xml-reads"
    nrules = split(ruleNames, rules, " ")
    for (i = 1; i <= nrules; i++) known[rules[i]] = 1

    s = "Component|ComponentPeer|ComponentListener|Desktop|Displays|TopLevelWindow|DocumentWindow"
    s = s "|ResizableWindow|DialogWindow|AlertWindow|NativeMessageBox|MessageBoxOptions|ScopedMessageBox"
    s = s "|FileChooser|PopupMenu|MenuBarModel|KeyPress|KeyPressMappingSet|KeyListener|ModifierKeys"
    s = s "|MouseEvent|MouseListener|MouseCursor|MouseInputSource|FocusChangeListener"
    s = s "|ApplicationCommandManager|ApplicationCommandManagerListener|ApplicationCommandTarget"
    s = s "|ApplicationCommandInfo|CommandID|StandardApplicationCommandIDs|JUCEApplication|LookAndFeel"
    s = s "|LookAndFeel_V4|Button|TextButton|ToggleButton|DrawableButton|Slider|Label|TextEditor|ComboBox"
    s = s "|ListBox|TreeView|TreeViewItem|Viewport|ScrollBar|DragAndDropContainer|DragAndDropTarget"
    s = s "|FileDragAndDropTarget|TextDragAndDropTarget|TooltipWindow|TooltipClient|SettableTooltipClient"
    s = s "|CallOutBox|Drawable|RecentlyOpenedFilesList|KeyMappingEditorComponent|CodeEditorComponent"
    s = s "|ColourSelector|SystemTrayIconComponent|WebBrowserComponent"
    reWindowClass = W "juce::(" s ")" W
    reWindowModule = "^(juce_graphics|juce_gui_basics|juce_gui_extra|juce_opengl|juce_video)/"
    # A header of one of Tracktion's modules (tracktion_engine/..., tracktion_graph/...), by any path to it.
    reTracktionInclude = "(^|/)tracktion_[A-Za-z0-9_]+(/|[.])"
    # A header of the immer library (immer/map.hpp...).
    reImmerInclude = "^immer/"
    reInternal = "^src/(model|player)/[^/]+/internal/"
    reInclude = "^[[:blank:]]*#[[:blank:]]*(include|import)[[:blank:]]*[<" DQ "]"
    reModelUndo = W "(beginStep|renameStep|noteMoveByHand|undoStep|redoStep|takeBackOpenStep|keepLastSteps|dropRedoStepsPast)" W
    reJuceUndo = W "juce::(UndoManager|UndoableAction)" W
    reJuceXml = W "(juce::(parseXML|parseXMLIfTagMatches|XmlDocument)|getXmlFromBinary|ValueTree::fromXml)" W
    reMessageManager = W "(MessageManager(Lock)?|JUCE_ASSERT_MESSAGE_[A-Z_]+)" W
    reUiUndo = W "(" undo_functions ")" W
    reTracktionName = W "(te|tracktion|tracktion_engine|tracktion_graph|tracktion_core)::"
    # A namespace that names Tracktion: namespace te = ..., namespace x = tracktion..., using namespace
    # tracktion, namespace tracktion_engine {... (using namespace tracktion::x counts as a name only).
    reTracktionNamespace = W "namespace[[:blank:]]+((::)?(te|tracktion[A-Za-z0-9_]*)[^A-Za-z0-9_:]"
    reTracktionNamespace = reTracktionNamespace "|[A-Za-z_][A-Za-z0-9_]*[[:blank:]]*=[[:blank:]]*(::)?tracktion)"
    # A call that can end a thread by force: stopThread with a time limit (anything but -1 or nothing), killThread,
    # and JUCE's ThreadPool (and its ThreadPoolJob and ThreadPoolOptions), which ends a thread that hasn't stopped in
    # half a second.
    reThreadKill = W "(stopThread[[:blank:]]*[(][[:blank:]]*[^-)[:blank:]]|killThread[[:blank:]]*[(]|(juce::)?ThreadPool)"
    # What ui-design-literals counts (designLiterals()): a number as C++ writes one (3, 3.0f, .5f, 0xff102030 by its
    # first digit), a colour, a font's size and a constant named for a corner or a text's size.
    NUMBER = "([0-9]+([.][0-9]*)?|[.][0-9]+)[fF]?"
    reLiteralColour = W "(Colours::[A-Za-z_][A-Za-z0-9_]*|Colour[[:blank:]]*[({][[:blank:]]*[0-9.]|Colour::from[A-Za-z]+[[:blank:]]*[(][[:blank:]]*[0-9.])"
    reNoColour = W "Colours::transparent(Black|White)" W
    reLiteralFont = W "((FontOptions|Font|getNumberFont|withPointHeight|setFont)[[:blank:]]*[({][[:blank:]]*[0-9.]"
    reLiteralFont = reLiteralFont "|FontOptions[[:blank:]]*[(][[:blank:]]*[)][[:blank:]]*[.][[:blank:]]*withHeight[[:blank:]]*[(][[:blank:]]*[0-9.])"
    reStyleConstant = W "[A-Za-z_]*([Cc]orner|[Ff]ont[A-Za-z]*|[Tt]ext[Ss]ize|[Ll]etter[Ss]ize)[A-Za-z0-9_]*[[:blank:]]*"
    reStyleConstant = reStyleConstant "([=][[:blank:]]*" NUMBER "[[:blank:]]*[,;)]|[{][[:blank:]]*" NUMBER "[[:blank:]]*[}])"

    # What user-text leaves out (userTexts()): the value of an ID or a key, a list of IDs that goes on below its line,
    # a call that takes a name in code, and what a log or an assertion says. The project file's names are words of
    # its own (Schema.h, with their descriptions), never shown.
    ID_NAME = "(ID|Id|IDs|Ids|Identifier|[^A-Za-z0-9_]id|Key|Keys|presetFolder)"
    reNamedValue = ID_NAME "[[:blank:]]*([[][^]]*[]])?[[:blank:]]*=[[:blank:]]*[{]?[[:blank:]]*(" DQ DQ "[[:blank:]]*,[[:blank:]]*)*$"
    reIdListOpen = ID_NAME "[[:blank:]]*([[][^]]*[]])?[[:blank:]]*=?[[:blank:]]*[{][^}]*$"
    reLogged = "(DBG|writeToLog|jassert|jassertfalse|static_assert|std::cerr|std::cout|std::clog|printf)[[:blank:]]*[(<]"
    # A unit, which user-text counts though it looks like a name in code.
    reUnit = "^[[:blank:]]*(dB|dBFS|dBTP|LUFS|LU|ms|sec|min|Hz|kHz|st|ct|bpm|BPM|oct|semitones?|cents?|bars?|beats?|samples?)[[:blank:]]*$"
    s = "Identifier|getProperty|setProperty|hasProperty|removeProperty|getPropertyAsValue|getChildWithName"
    s = s "|getChildWithProperty|getOrCreateChildWithName|getChildFile|getSiblingFile|getNonexistentChildFile"
    s = s "|getNonexistentSibling|withFileExtension|hasFileExtension|findChildFiles|Thread|setComponentID"
    s = s "|getStringAttribute|getIntAttribute|getDoubleAttribute|getBoolAttribute|setAttribute|hasAttribute"
    s = s "|removeAttribute|getChildByName|getChildByAttribute|createNewChildElement|hasTagName|getChildElement"
    s = s "|XmlElement|getEnvironmentVariable|setEnvironmentVariable|getFunction|containsKey"
    # ... and a comparison's other side: what a text is matched with is never shown.
    s = s "|startsWith|endsWith|starts_with|ends_with|startsWithIgnoreCase|endsWithIgnoreCase|equalsIgnoreCase"
    s = s "|compareIgnoreCase|contains|containsIgnoreCase|indexOf|indexOfIgnoreCase|[A-Za-z_]*I[Dd]"
    reNamingCall = "^(" s ")$"
    notUserTextFile["src/model/base/internal/Schema.h"] = 1
    notUserTextFile["src/model/base/internal/SchemaDescription.h"] = 1
    # The names of the project file's elements, each with its own, and a VST3 state's chunks, by their format.
    notUserTextFile["src/model/base/Schema.cpp"] = 1
    notUserTextFile["src/sandbox/core/Vst3State.cpp"] = 1

    n = split(undo_implementation, parts, " ")
    for (i = 1; i <= n; i++) isUndoCode[parts[i]] = 1
    # The layers that hold no window (model-window-includes, model-window-references), and those that name no JUCE tree
    # (model-juce-trees).
    n = split("model player services engine sandbox devices", parts, " ")
    for (i = 1; i <= n; i++) noWindows[parts[i]] = 1
    n = split("model player engine sandbox devices", parts, " ")
    for (i = 1; i <= n; i++) noTrees[parts[i]] = 1
    # The JUCE modules of each layer that has a list of them (juce_modules), and the lists as layer-juce-modules says them.
    n = split(juce_modules, parts, " ")
    juceLists = ""
    for (i = 1; i <= n; i++) {
        k = index(parts[i], ":")
        s = substr(parts[i], 1, k - 1)
        if (layerOf("src/" s "/") == "") fatal("tools/check-architecture.sh: juce_modules has " DQ parts[i] DQ ", which isn" q "t a layer, a colon and its modules.")
        hasJuceList[s] = 1
        k = split(substr(parts[i], k + 1), modules, ",")
        for (j = 1; j <= k; j++) mayInclude[s, modules[j]] = 1
        juceLists = juceLists (i > 1 ? "; " : "") "src/" s ": " (k == 0 ? "none" : modules[1])
        for (j = 2; j <= k; j++) juceLists = juceLists ", " modules[j]
    }
    # The place of each folder of src/ui in their order (ui_folders), counted from 1.
    n = split(ui_folders, parts, " ")
    for (i = 1; i <= n; i++) uiOrder[parts[i]] = i
    takePlayer(player_files, not_player_files)
    # The rules whose budget only goes down (only_down).
    n = split(only_down, parts, " ")
    for (i = 1; i <= n; i++) {
        if (!(parts[i] in known)) fatal("tools/check-architecture.sh: only_down names an unknown rule: " parts[i] ".")
        onlyDown[parts[i]] = 1
    }
    mergesMay = "Only a merge with a commit that has no budget for the rule may set it higher, to the merged code" q "s count"
    # Arrays that are only passed to functions, declared as arrays for every awk.
    split("", headMax)
    split("", headHas)
    split("", baseFrom)
    split("", refused)

    # What each rule counts, and what to do instead.
    what["upward-includes"] = "includes from model, player or services into ui or app, from model or player into services, from model into player, from ui into app, from engine into model, player, services, ui, app or sandbox, from sandbox into engine, model, player, services, ui or app, from host into engine, model, player, services, ui or app, from any other layer into host or gallery, from gallery into app, from devices into any other, or from text into any other"
    instead["upward-includes"] = "dependencies point down (app -> ui -> services -> player -> model -> engine and sandbox -> devices -> text; host -> sandbox): move what both need down a layer, or have the upper layer pass it in."
    what["layer-juce-modules"] = "JUCE modules included in a layer that has a list of those it may include, and that aren" q "t on it (" juceLists ")"
    instead["layer-juce-modules"] = "move the code that needs the module up into a layer that may include it, and pass the lower layer plain values: the engine and the devices stay free of the rest of JUCE, so that a device could run on another engine. A list changes only with its rule in CLAUDE.md (juce_modules in tools/check-architecture.sh)."
    what["ui-folder-order"] = "includes in a folder of src/ui of one that comes later in their order (" ui_folders "), or of another that the order doesn" q "t name"
    instead["ui-folder-order"] = "move what both need into the earlier folder, or have the later one pass it in. A new folder gets its place in CLAUDE.md, src/ui/README.md and ui_folders (tools/check-architecture.sh)."
    what["model-base-upward"] = "includes in src/model/base of another folder of src/model"
    instead["model-base-upward"] = "move the type that both need into src/model/base, or the code that needs it out of src/model/base into the folder that it is about."
    what["model-editing-to-player"] = "includes of the player" q "s files (player_files in tools/check-architecture.sh: what plays, records and renders the song and hosts its plug-ins) in the rest of src/model"
    instead["model-editing-to-player"] = "let the player follow the song (it listens to the song" q "s values: SongValues::Listener), move what both need into a file that isn" q "t the player" q "s, or put what needs both with the player" q "s files."
    what["model-message-manager"] = "JUCE" q "s message manager (juce::MessageManager, MessageManagerLock, JUCE_ASSERT_MESSAGE_THREAD and its kind) named in src/model but in the player" q "s files (player_files in tools/check-architecture.sh)"
    instead["model-message-manager"] = "what edits the song has a job run later on the main thread with phazite::runOnMainThread(), and asks whether it is on it with phazite::isMainThread() (src/model/base/MainThread.h), so that the program says which thread that is."
    what["model-window-includes"] = "JUCE window modules or classes in src/model, src/player, src/services, src/engine, src/sandbox or src/devices (a header included on the way can bring them in without an include)"
    instead["model-window-includes"] = "move window and key code, and what draws, to src/ui or src/app; the model and the player use juce_core, juce_events, juce_cryptography, juce_audio_basics, juce_audio_formats, juce_audio_devices and juce_audio_processors, and the engine and devices use juce_core, juce_audio_basics and juce_dsp. juce_graphics counts as a window module: a colour in the model is a phazite::RgbColour (src/model/base/RgbColour.h), of which the window makes a juce::Colour."
    what["model-window-references"] = what["model-window-includes"]
    instead["model-window-references"] = instead["model-window-includes"]
    what["model-undo-steps"] = "undo steps begun, renamed or counted, or the song" q "s history moved, in model, player or services outside the undo code"
    instead["model-undo-steps"] = "a command" q "s undoTarget, or phazite::UndoStep in a model function that is a change of its own."
    what["model-include-loops"] = "model, player and services files whose includes lead back to themselves"
    instead["model-include-loops"] = "move what both need into a lower header, or split the file."
    what["ui-internal-includes"] = "the model" q "s and the player" q "s internal/ headers included in src/ui and src/gallery"
    instead["ui-internal-includes"] = "include the header outside internal/ that offers what the UI needs, or add a function of the model" q "s or the player" q "s that takes and returns Phazite" q "s own types."
    what["ui-undo-steps"] = "undo steps begun (UndoStep) or the song" q "s history named (SongHistory) in src/ui, src/app and src/gallery"
    instead["ui-undo-steps"] = "a command with an undoTarget, or a model function that starts its own step."
    what["flat-files"] = "C/C++ files directly in src/model, src/player, src/ui, src/engine, src/sandbox, src/host or src/devices"
    instead["flat-files"] = "put it in its area" q "s folder."
    what["unresolved-includes"] = "#include " DQ "..." DQ " in src/, tests/ or tools/ naming no file exactly"
    instead["unresolved-includes"] = "give the path from src/ (or a same-folder bare name) with its exact case."
    what["cmake-sources"] = "CMakeLists.txt paths naming no file exactly, and C/C++ files under src/ or tests/ it doesn" q "t list"
    instead["cmake-sources"] = "list the file in its target" q "s target_sources, spelled as git ls-files prints it."
    what["tracktion"] = "Tracktion Engine in src/, tests/ or tools/: includes of its headers (tracktion_engine/, tracktion_graph/, tracktion_core/...), te:: and tracktion:: names, and namespaces that name it"
    instead["tracktion"] = "Phazite has no Tracktion Engine; nothing may name or include it. Use Phazite" q "s own engine (src/engine), devices (src/devices) and model, by IDs, beats and plain values."
    what["thread-kills"] = "calls that can end a thread by force in src/, tests/ or tools/: stopThread with a time limit, killThread, and JUCE" q "s ThreadPool (which ends a thread that hasn" q "t stopped within half a second)"
    instead["thread-kills"] = "stop a thread with stopThread (-1), once whatever it waits on is woken or cancelled, and run jobs with phazite::BackgroundJobs (src/model/base/BackgroundJobs.h): on Windows a thread ended by force can leave a lock it held held for ever."
    what["ui-design-literals"] = "colours, font sizes and corner radii written as literals in src/ui, src/app and src/gallery outside src/ui/theme: juce::Colours names (but transparent ones), juce::Colour from a number, a number as a font" q "s size or a rounded rectangle" q "s corner, and constants named for corners or text sizes set to a number"
    instead["ui-design-literals"] = "take it from the design tokens (src/ui/theme/DesignTokens.h, read with ui::getPalette (component)), adding a token where none fits. This budget stays 0: never raise it."
    what["immer-outside-model"] = "includes of the immer library" q "s headers (immer/...) in src/ outside src/model"
    instead["immer-outside-model"] = "keep the song" q "s values inside the model (src/model/base/internal/ValueArea.h): add a model function that takes and returns Phazite" q "s own types (IDs, plain values, handles) for what the layer above needs."
    what["juce-undo"] = "juce::UndoManager or juce::UndoableAction named in src/"
    instead["juce-undo"] = "the song" q "s undo history is Phazite" q "s own: SongHistory (src/model/base/internal/SongHistory.h), moved by the undo code (src/model/commands/internal/Undo.h)."
    what["juce-xml-reads"] = "JUCE" q "s readers of XML (juce::parseXML, parseXMLIfTagMatches, XmlDocument, getXmlFromBinary, ValueTree::fromXml) named in src/ outside src/devices/core/OutsideXml.cpp"
    instead["juce-xml-reads"] = "read XML from outside Phazite with devices::parseOutsideXml() (src/devices/core/OutsideXml.h), which refuses a text JUCE" q "s reader would read past the end of; Phazite" q "s own files with its own reader (src/model/base/internal/XmlReader.h)."
    what["model-juce-trees"] = "lines in src/model, src/player, src/engine, src/sandbox and src/devices that name ValueTree or juce_data_structures, comments too"
    instead["model-juce-trees"] = "the song is values (src/model/base/internal/SongValues.h), written into any sink (ElementSink.h) and read through any view (ElementView.h); an element changed in place is the model" q "s own tree (ElementView.h: ElementTree). The tests keep their juce::ValueTree in tests/TreeForm.h. This budget stays 0."
    what["user-text"] = "string literals in src/ (but src/gallery) with two letters in a row that aren" q "t plainly a name in code, a path or an ID, nor what code names, saves or logs"
    instead["user-text"] = "put the text in the strings table (resources/strings/en/<area>.json) and use its generated name (src/text/README.md). A literal that is no user text and that the rule can" q "t tell says so: // not user text: <why>, on its line or alone above it."
    what["utf8-views"] = "juce::String made from a view" q "s data(), which reads its bytes as ASCII"
    instead["utf8-views"] = "make it with phazite::toString (std::string_view) (src/model/base/Utf8.h), which reads UTF-8: juce::String (view.data(), view.size()) asserts on the first byte past ASCII and shows it as mojibake, and juce::String (view.data()) reads past the view too."
}

{ sub(CR "$", "") }
/^@/ { startSection(); next }
section == "absent" { if ($0 != "") absent[$0] = 1; next }
section == "files" { if ($0 != "") addFile($0); next }
section == "tree" { if ($0 != "") treeLine($0); next }
section == "counts" || section == "base-counts" { if ($0 != "") takeCount($0); next }
section == "merge-counts" { if ($0 != "") mergeCnt[sectionArg, $1] = $2 + 0; next }
substr($0, 1, 1) == "=" { takeLine(substr($0, 2)) }

END {
    finishCommit()
    if (nfatal) exit failed()
    if (mode == "count" || mode == "list" || mode == "self-test") {
        countFiles()
        countCmake()
        countLoops()
    }
    if (mode == "count") {
        dump()
        exit 0
    }
    if (mode == "list") {
        say("Total: " (total[listing] + 0))
        exit 0
    }
    if (mode == "self-test") exit selfTest()
    if (mode == "range") exit rangeResult()
    exit report()
}

# ---- Input ----

function startSection() {
    section = substr($1, 2)
    sectionArg = $2
    lineNo = 0
    if (section == "status" && $2 + 0 >= 2) fatal("git grep failed (exit code " $2 "), so nothing was counted.")
    else if (section == "expect") {
        expect[$2] = $3 + 0
        expectOrder[++nexpect] = $2
    }
    else if (section == "base-counts") haveBaseCounts = 1
    else if (section == "head-budgets") nheads++
    else if (section == "parent-budgets") nparents++
    else if (section == "commit") {
        finishCommit()
        inCommit = 1
        commitId = sectionArg
        nmessage = 0
        ncommitRules = 0
        nparents = 0
        split("", message)
        split("", commitDown)
        split("", commitBud)
        split("", commitRules)
        split("", parentMax)
        split("", parentFrom)
        split("", parentHas)
    }
}

function takeLine(line) {
    lineNo++
    if (section == "cmake") cmake[++ncmake] = line
    else if (section == "budgets") takeBudget(line)
    else if (section == "head-budgets") takeEarlier(line, headMax, headFrom, headHas, nheads, sectionArg)
    else if (section == "base-budgets") {
        if (parseBudget(line) == 1) keepMax(baseBud, baseFrom, bRule, bValue, sectionArg)
    }
    else if (section == "commit") {
        if (lineNo == 1) {
            commitHash = line
            sub("[[:blank:]].*$", "", commitHash)
            commitSubject = substr(line, length(commitHash) + 2)
        }
        else message[++nmessage] = line
    }
    else if (section == "commit-only-down") takeCommitDown(line)
    else if (section == "commit-budgets") {
        if (parseBudget(line) == 1 && !(bRule in commitBud)) {
            commitBud[bRule] = bValue
            commitRules[++ncommitRules] = bRule
        }
    }
    else if (section == "parent-budgets") takeEarlier(line, parentMax, parentFrom, parentHas, nparents, "")
}

# A line of the budget file that is checked: every rule must have exactly one budget.
function takeBudget(line,    kind) {
    budgetLine[++nbudgetLines] = line
    kind = parseBudget(line)
    if (kind == 0) return
    if (kind < 0) fatal(BUDGETS ":" lineNo ": " DQ trim(line) DQ " isn" q "t " DQ "<rule> <number>" DQ ".")
    else if (!(bRule in known)) fatal(BUDGETS ":" lineNo ": names an unknown rule: " bRule ". The rules: " ruleList() ".")
    else if (bRule in bud) fatal(BUDGETS ":" lineNo ": " bRule " has a budget already, on line " budAt[bRule] ".")
    else {
        bud[bRule] = bValue
        budAt[bRule] = lineNo
    }
}

# A line of the budget file of a commit that comes before the budgets checked, the n-th of them: HEAD and those a merge joins
# to it, or a commit's parents. Keeps the highest budget of each rule, and which of them have one.
function takeEarlier(line, highest, from, has, n, name) {
    if (parseBudget(line) != 1) return
    keepMax(highest, from, bRule, bValue, name)
    has[bRule, n] = 1
}

# The rules whose budget only goes down by the check script of the commit read.
function takeCommitDown(line,    i, n, names) {
    n = split(line, names, " ")
    for (i = 1; i <= n; i++) commitDown[names[i]] = 1
}

# A line that mode count printed: "total RULE N", "key RULE N KEY", "nolayer PATH" or "nofile NAME".
function takeCount(line,    f, key) {
    split(line, f, " ")
    if (f[1] == "total") {
        if (section == "counts") cnt[f[2]] = f[3] + 0
        else baseCnt[f[2]] = f[3] + 0
    }
    else if (f[1] == "key") {
        key = substr(line, length(f[1]) + length(f[2]) + length(f[3]) + 4)
        if (section == "counts") keyCnt[f[2], key] = f[3] + 0
        else baseKeyCnt[f[2], key] = f[3] + 0
    }
    else if (f[1] == "nolayer" && section == "counts") noLayer[++nnolayer] = substr(line, 9)
    else if (f[1] == "nofile" && section == "counts") noFile[++nnofile] = f[2]
}

function addFile(path) {
    if ((path in isFile) || (path in absent)) return
    isFile[path] = 1
    files[++nfiles] = path
}

# ---- Counting ----

function layerOf(path) {
    if (index(path, "src/model/") == 1) return "model"
    if (index(path, "src/player/") == 1) return "player"
    if (index(path, "src/services/") == 1) return "services"
    if (index(path, "src/ui/") == 1) return "ui"
    if (index(path, "src/app/") == 1) return "app"
    if (index(path, "src/gallery/") == 1) return "gallery"
    if (index(path, "src/engine/") == 1) return "engine"
    if (index(path, "src/devices/") == 1) return "devices"
    if (index(path, "src/sandbox/") == 1) return "sandbox"
    if (index(path, "src/host/") == 1) return "host"
    if (index(path, "src/text/") == 1) return "text"
    return ""
}

function treeLine(line,    path, lineno, text, s, n) {
    if (prefix != "" && index(line, prefix ":") == 1) line = substr(line, length(prefix) + 2)
    if (!match(line, ":[0-9]+:")) return
    path = substr(line, 1, RSTART - 1)
    lineno = substr(line, RSTART + 1, RLENGTH - 2)
    text = substr(line, RSTART + RLENGTH)
    if (path != curPath) {
        curPath = path
        inblock = 0
        rawend = ""
        idList = 0
        markAbove = 0
        markBlock = 0
        logged = 0
        logDepth = 0
        curLayer = layerOf(path)
        curCxx = (path ~ CXX)
        curPlayer = isPlayer(path)
    }
    if (!curCxx) return
    s = strip(text)
    if (s ~ reInclude) takeInclude(path, lineno, text, s)
    n = 0
    if (index(s, "::")) n += count(s, reTracktionName)
    if (index(s, "namespace")) n += count(s, reTracktionNamespace)
    hitLine("tracktion", path, lineno, text, n)
    if (index(s, "Thread")) hitLine("thread-kills", path, lineno, text, count(s, reThreadKill))
    if (index(path, "src/") == 1 && index(s, "juce::Undo")) hitLine("juce-undo", path, lineno, text, count(s, reJuceUndo))
    if (index(path, "src/") == 1 && path != "src/devices/core/OutsideXml.cpp" && (index(s, "parseXML") || index(s, "XmlDocument") || index(s, "getXmlFromBinary") || index(s, "fromXml"))) hitLine("juce-xml-reads", path, lineno, text, count(s, reJuceXml))
    if (index(path, "src/") == 1 && index(s, ".data()")) hitLine("utf8-views", path, lineno, text, utf8Views(s))
    if ((curLayer in noTrees) && (index(text, "ValueTree") || index(text, "juce_data_structures")))
        hitLine("model-juce-trees", path, lineno, text, juceTrees(text))
    if (curLayer == "model" && !curPlayer && (index(s, "MessageManager") || index(s, "JUCE_ASSERT_MESSAGE")))
        hitLine("model-message-manager", path, lineno, text, count(s, reMessageManager))
    if (curLayer in noWindows) {
        if (index(s, "juce::")) hitLine("model-window-references", path, lineno, text, count(s, reWindowClass))
        if ((curLayer == "model" || curLayer == "player" || curLayer == "services") && (index(s, "Step") || index(s, "MoveByHand")) && !(path in isUndoCode))
            hitLine("model-undo-steps", path, lineno, text, count(s, reModelUndo))
    }
    else if (curLayer == "ui" || curLayer == "app" || curLayer == "gallery") {
        hitLine("ui-undo-steps", path, lineno, text, count(s, reUiUndo))
        if (index(path, "src/ui/theme/") != 1) hitLine("ui-design-literals", path, lineno, text, designLiterals(s))
    }
    if (curLayer != "" && curLayer != "gallery" && !(path in notUserTextFile)) userTexts(path, lineno, text, s)
}

# The string literals of a line of src/ that a user may read (rule user-text): those with two letters in a row, but
# not what is plainly no sentence (an ID, a name in code, a path, a file type, a URL, a command line's switch, a
# number in hex), nor what code names, saves or logs (an ID's or key's value, the name of a property, an attribute, a
# file or a thread, a comparison's other side, what an assertion or a log says). A literal that is none of those and
# still no user text says so where it is: "// not user text: <why>" on its line, or alone on the line above; a block of
# such literals, "// not user text in the block below: <why>" alone on the line above the block, to where its braces close
# (a block that doesn't open on the next line or the one after it: nothing marked).
function userTexts(path, lineno, text, s,    i, n, c, b, marked) {
    marked = markAbove || (markBlock && (blockOpen || index(s, "{") > 0)) || index(text, "// not user text:") > 0
    markAbove = (text ~ /^[[:blank:]]*\/\/ not user text:/)
    n = 0
    for (i = 1; i <= nlits; i++) {
        c = litText[i]; b = litBefore[i]
        # A literal pasted onto another ("a" "b") is a part of that one, counted with it; one pasted onto a macro's
        # argument (band "Mode", "point" #n "X") is a part of a name in code.
        if (b ~ /(""|[A-Za-z_][A-Za-z0-9_]*)[[:blank:]]*(#[[:blank:]]*[A-Za-z_][A-Za-z0-9_]*[[:blank:]]*)?$/ \
            && b !~ /(^|[^A-Za-z0-9_])(return|throw|case|else|do|co_return|co_yield)[[:blank:]]*$/) continue
        # Two letters in a row, or letters joined by slashes ("A/B").
        if (c !~ /[A-Za-z][A-Za-z]/ && c !~ /^[A-Za-z]+([\/][A-Za-z]+)+$/) continue
        if (marked || idList || logged || plainlyNoText(c) || namedInCode(b)) continue
        # The name a text of the table is saved by, written beside it ({ "Kick", words::kick, ... }).
        if (substr(s, length(b) + 3) ~ /^[[:blank:]]*,[[:blank:]]*(words|text)::/) continue
        n++
    }
    # A list of IDs, and an assertion's or a log's words, go on to the lines below until their brackets close.
    if (!idList && s ~ reIdListOpen) { idList = 1; idDepth = 0 }
    if (idList) {
        idDepth += gsub("[{]", "{", s) - gsub("[}]", "}", s)
        if (idDepth <= 0) idList = 0
    }
    # A block marked above its first line ("// not user text in the block below: <why>") goes on to where its braces close;
    # one that hasn't opened by the second line under the marker ends there, having marked nothing.
    if (markBlock) {
        blockDepth += gsub("[{]", "{", s) - gsub("[}]", "}", s)
        if (index(s, "{")) blockOpen = 1
        if (blockOpen && blockDepth <= 0) markBlock = 0
        else if (!blockOpen && ++blockWait >= 2) markBlock = 0
    }
    if (text ~ /^[[:blank:]]*\/\/ not user text in the block below:/) { markBlock = 1; blockDepth = 0; blockOpen = 0; blockWait = 0 }
    if (!logged && s ~ reLogged) { logged = 1; logDepth = 0 }
    if (logged) {
        logDepth += gsub("[(]", "(", s) - gsub("[)]", ")", s)
        if (logDepth <= 0) logged = 0
    }
    hitLine("user-text", path, lineno, text, n)
}

# A literal's text that is no sentence: a name in code (camelCase, snake_case, a CONSTANT_NAME), a dotted name (a
# command's ID, a file's name, a C++ name with ::), a word joined by hyphens (an area's name), a path (with a dot or two
# slashes: "A/B" and "Pre/Post" are words) or a URL, a file type or a list of them ("*.wav;*.flac"), a command line's
# switch, or a number in hex (with # or 0x, a digit, or a colour's 6 or 8 digits: "Add" and "Fade" are words). A unit
# (dB, ms, Hz, st, bpm...) is user text, though it looks like a name in code. What it can't tell from a name in code, a
# single word in small letters ("mono", "off") and small words joined by hyphens, is moved by reading the file, not by this
# count (CONTRIBUTING.md, "Adding text").
function plainlyNoText(c) {
    if (c ~ reUnit) return 0
    return c ~ /^[a-z_][A-Za-z0-9_]*$/ || c ~ /^[A-Z][A-Z0-9]*_[A-Z0-9_]*$/ || c ~ /^[<&]/ \
        || c ~ /^[A-Za-z_][A-Za-z0-9_-]*([.:][A-Za-z0-9_*]+)+$/ || c ~ /^[a-z0-9]+(-[a-z0-9]+)+$/ \
        || (c ~ /[\/]/ && c !~ / / && (c ~ /[.]/ || c ~ /[\/].*[\/]/)) || c ~ /^[a-z]+:\/\// \
        || c ~ /^[*]?[.][A-Za-z0-9]+([;,][[:blank:]]*[*]?[.][A-Za-z0-9]+)*$/ || c ~ /^--?[a-z]/ \
        || c ~ /^(#|0x)[0-9A-Fa-f]+$/ \
        || (c ~ /^[0-9A-Fa-f]+$/ && (c ~ /[0-9]/ || length(c) == 6 || length(c) == 8))
}

# How many juce::Strings a line of code makes from a view's data(), whose bytes JUCE reads as ASCII (rule
# utf8-views): juce::String (x.data(), ...), a declaration juce::String name (x.data(), ...) or name { ... }, and a
# braced { x.data(), x.size() } (a juce::String returned or passed so), the same x on both sides.
function utf8Views(s,    n, t, j, c, depth, arg, seg, d, z) {
    n = 0
    t = s
    while (match(t, /juce::String([[:blank:]]+[A-Za-z_][A-Za-z0-9_]*)?[[:blank:]]*[({]/)) {
        t = substr(t, RSTART + RLENGTH)
        depth = 0
        arg = ""
        for (j = 1; j <= length(t); j++) {
            c = substr(t, j, 1)
            if (c == "(" || c == "[" || c == "{") depth++
            else if ((c == ")" || c == "]" || c == "}") && depth > 0) depth--
            else if (depth == 0 && (c == "," || c == ")" || c == "}")) break
            arg = arg c
        }
        if (arg ~ /[.]data[(][)][[:blank:]]*$/) n++
    }
    t = s
    while (match(t, /[{][[:blank:]]*[^,{}]*[.]data[(][)][[:blank:]]*,[[:blank:]]*[^,{}]*[.]size[(][)][[:blank:]]*[}]/)) {
        seg = substr(t, RSTART, RLENGTH)
        d = substr(t, 1, RSTART - 1)
        t = substr(t, RSTART + RLENGTH)
        if (d ~ /juce::String([[:blank:]]+[A-Za-z_][A-Za-z0-9_]*)?[[:blank:]]*$/) continue # counted above
        d = seg
        sub(/^[{][[:blank:]]*/, "", d)
        sub(/[.]data[(][)].*$/, "", d)
        z = seg
        sub(/^[^,]*,[[:blank:]]*/, "", z)
        sub(/[.]size[(][)].*$/, "", z)
        if (d == z) n++
    }
    return n
}

# Whether the code before a literal (literals emptied) gives it to what names, saves or logs, not to a user: the
# value of an ID or a key (.id = "...", typeID = "...", {IDs} = { "...", "..." }), an argument of a call that takes a
# name in code (a property's, an attribute's, an element's, a file's, a thread's, a component's ID), what an
# assertion or a log says, or the other side of a comparison.
function namedInCode(b) {
    if (b ~ reNamedValue || b ~ /(==|!=)[[:blank:]]*$/) return 1
    if (b ~ reLogged) return 1
    # A thread's name, which a debugger shows, as juce::Thread's (Thread, a naming call) is.
    if (b ~ /BackgroundJobs>?[[:blank:]]*([A-Za-z_][A-Za-z0-9_]*[[:blank:]]*)?[({][[:blank:]]*$/) return 1
    return enclosingCall(b) ~ reNamingCall
}

# The name of the call whose arguments the end of b is in, or "".
function enclosingCall(b,    i, c, depth, name) {
    depth = 0
    for (i = length(b); i > 0; i--) {
        c = substr(b, i, 1)
        if (c == ")" || c == "]" || c == "}") depth++
        else if (c == "(" || c == "[" || c == "{") {
            if (depth > 0) { depth--; continue }
            if (c != "(") return ""
            name = substr(b, 1, i - 1)
            sub("[[:blank:]]+$", "", name)
            if (!match(name, "[A-Za-z_][A-Za-z0-9_]*$")) return ""
            return substr(name, RSTART)
        }
    }
    return ""
}

# The colours, font sizes and corner radii written as literals in a line of code (rule ui-design-literals).
function designLiterals(s,    n) {
    n = 0
    if (index(s, "Colour")) n += count(s, reLiteralColour) - count(s, reNoColour)
    if (index(s, "Font") || index(s, "withPointHeight")) n += count(s, reLiteralFont)
    if (index(s, "RoundedRectangle")) n += cornerLiterals(s)
    if (index(s, "const") || index(s, "static")) n += count(s, reStyleConstant)
    return n
}

# Whether an argument is a number alone (3, 3.0f, .5f).
function isNumber(a) {
    sub("^[[:blank:]]+", "", a)
    sub("[[:blank:]]+$", "", a)
    return (a ~ ("^" NUMBER "$")) ? 1 : 0
}

# How many corners are numbers in the calls of fillRoundedRectangle, drawRoundedRectangle and addRoundedRectangle whose
# arguments end on the line: the corner is the argument after the rectangle, or after its x, y, width and height in the
# overloads that take those (Path::addRoundedRectangle's take a corner's width and height).
function cornerLiterals(s,    n, kind, rest, i, c, depth, cur, closed, nargs, args) {
    n = 0
    while (match(s, "(fill|draw|add)RoundedRectangle[[:blank:]]*[(]")) {
        kind = substr(s, RSTART, 1)
        rest = substr(s, RSTART + RLENGTH)
        s = rest
        split("", args)
        nargs = 0; depth = 0; cur = ""; closed = 0
        for (i = 1; i <= length(rest); i++) {
            c = substr(rest, i, 1)
            if (c == "(" || c == "[" || c == "{") depth++
            else if (c == ")" || c == "]" || c == "}") {
                if (depth == 0) { closed = 1; break }
                depth--
            }
            else if (c == "," && depth == 0) { args[++nargs] = cur; cur = ""; continue }
            cur = cur c
        }
        if (!closed) continue
        args[++nargs] = cur
        if (kind == "a") {
            if (nargs == 2 || nargs == 3) n += isNumber(args[2]) + (nargs == 3 ? isNumber(args[3]) : 0)
            else if (nargs >= 5) n += isNumber(args[5]) + (nargs >= 6 ? isNumber(args[6]) : 0)
        }
        else if (kind == "f") {
            if (nargs == 2) n += isNumber(args[2])
            else if (nargs == 5) n += isNumber(args[5])
        }
        else if (nargs == 3) n += isNumber(args[2])
        else if (nargs == 6) n += isNumber(args[5])
    }
    return n
}

function takeInclude(path, lineno, text, s,    delim, rest, k, target, res, module) {
    match(s, reInclude)
    delim = substr(s, RSTART + RLENGTH - 1, 1)
    rest = substr(s, RSTART + RLENGTH)
    k = index(rest, delim == "<" ? ">" : DQ)
    if (k <= 1) return
    target = substr(rest, 1, k - 1)
    res = resolve(path, target, delim)
    module = juceModule(target, res)
    if (target ~ reTracktionInclude) hitLine("tracktion", path, lineno, text, 1)
    if (target ~ reImmerInclude && index(path, "src/") == 1 && curLayer != "model") hitLine("immer-outside-model", path, lineno, text, 1)
    if ((curLayer in noWindows) && target ~ reWindowModule) hitLine("model-window-includes", path, lineno, text, 1)
    if (offJuceList(module)) hitLine("layer-juce-modules", path, lineno, text, 1)
    if (curLayer == "model" || curLayer == "player" || curLayer == "services") {
        if (index(res, "src/ui/") == 1 || index(res, "src/app/") == 1 || index(res, "src/gallery/") == 1 || index(res, "src/host/") == 1 || (curLayer != "services" && index(res, "src/services/") == 1) || (curLayer == "model" && index(res, "src/player/") == 1))
            hitLine("upward-includes", path, lineno, text, 1)
        if (delim == DQ && (index(res, "src/model/") == 1 || index(res, "src/player/") == 1 || index(res, "src/services/") == 1))
            addEdge(component(path), component(res))
        if (aboveBase(path, res)) hitLine("model-base-upward", path, lineno, text, 1)
        if (curLayer == "model" && !curPlayer && isPlayer(res)) hitLine("model-editing-to-player", path, lineno, text, 1)
    }
    else if (curLayer == "engine" || curLayer == "sandbox" || curLayer == "devices") {
        if (index(res, "src/model/") == 1 || index(res, "src/player/") == 1 || index(res, "src/services/") == 1 || index(res, "src/ui/") == 1 || index(res, "src/app/") == 1 || index(res, "src/gallery/") == 1 || index(res, "src/host/") == 1 || (curLayer != "engine" && index(res, "src/engine/") == 1) || (curLayer != "sandbox" && index(res, "src/sandbox/") == 1))
            hitLine("upward-includes", path, lineno, text, 1)
    }
    else if (curLayer == "host") {
        if (index(res, "src/model/") == 1 || index(res, "src/player/") == 1 || index(res, "src/services/") == 1 || index(res, "src/ui/") == 1 || index(res, "src/app/") == 1 || index(res, "src/gallery/") == 1 || index(res, "src/engine/") == 1)
            hitLine("upward-includes", path, lineno, text, 1)
    }
    else if (curLayer == "ui") {
        if (res ~ reInternal) hitLine("ui-internal-includes", path, lineno, text, 1)
        if (index(res, "src/app/") == 1 || index(res, "src/gallery/") == 1 || index(res, "src/host/") == 1) hitLine("upward-includes", path, lineno, text, 1)
        if (laterInUi(path, res)) hitLine("ui-folder-order", path, lineno, text, 1)
    }
    else if (curLayer == "text") {
        if (module == "" && (delim == DQ || (res in isFile)) && index(res, "src/") == 1 && index(res, "src/text/") != 1) hitLine("upward-includes", path, lineno, text, 1)
    }
    else if (curLayer == "app" && (index(res, "src/host/") == 1 || index(res, "src/gallery/") == 1)) hitLine("upward-includes", path, lineno, text, 1)
    else if (curLayer == "gallery") {
        if (res ~ reInternal) hitLine("ui-internal-includes", path, lineno, text, 1)
        if (index(res, "src/host/") == 1 || index(res, "src/app/") == 1) hitLine("upward-includes", path, lineno, text, 1)
    }
    if (delim == DQ && !(res in isFile)) hitLine("unresolved-includes", path, lineno, text, 1)
}

# The JUCE module an include names by its folder (juce_core/..., by any path to it), or "" for one that names none or a file
# of Phazite's own.
function juceModule(target, res,    module) {
    if ((res in isFile) || !match(target, "(^|/)juce_[a-z0-9_]+/")) return ""
    module = substr(target, RSTART, RLENGTH)
    gsub("/", "", module)
    return module
}

# Whether a JUCE module isn't on the list of the layer read (rule layer-juce-modules).
function offJuceList(module) {
    return module != "" && (curLayer in hasJuceList) && !((curLayer, module) in mayInclude)
}

# Whether a file in a folder of src/ui includes one in a folder that comes later in their order, or in another that the order
# doesn't name (rule ui-folder-order).
function laterInUi(from, to,    a, b) {
    if (index(to, "src/ui/") != 1 || split(from, a, "/") < 4 || split(to, b, "/") < 4 || a[3] == b[3]) return 0
    return !(b[3] in uiOrder) || ((a[3] in uiOrder) && uiOrder[b[3]] > uiOrder[a[3]])
}

# Whether a file of src/model/base includes one of another folder of src/model (rule model-base-upward).
function aboveBase(from, to) {
    return index(from, "src/model/base/") == 1 && to ~ "^src/model/[^/]+/" && index(to, "src/model/base/") != 1
}

# A file of src/model as player_files names it: its path there, without internal/ and its ending.
function modelName(path,    name) {
    name = substr(component(path), 11)
    sub("/internal/", "/", name)
    return name
}

# Takes the names in player_files and in not_player_files, and in playerNames all that must have a file: none where the first
# is empty, as src/model has no player then.
function takePlayer(names, notNames,    i, n, parts) {
    split("", inPlayer)
    split("", notInPlayer)
    n = split(names, parts, " ")
    for (i = 1; i <= n; i++) inPlayer[parts[i]] = 1
    nplayerNames = split((n > 0 ? names " " notNames : ""), playerNames, " ")
    n = split(notNames, parts, " ")
    for (i = 1; i <= n; i++) notInPlayer[parts[i]] = 1
}

# Whether a file is the player's (rule model-editing-to-player): player_files names it or its folder, and not_player_files
# doesn't name it.
function isPlayer(path,    name) {
    if (index(path, "src/model/") != 1) return 0
    name = modelName(path)
    return !(name in notInPlayer) && ((name in inPlayer) || (substr(name, 1, index(name, "/")) in inPlayer))
}

function hit(rule, key, n) {
    total[rule] += n
    keyCount[rule, key] += n
}

function hitLine(rule, path, lineno, text, n) {
    if (n <= 0) return
    hit(rule, path, n)
    if (rule == listing) say(path ":" lineno ": " trim(text) (n > 1 ? "  (" n ")" : ""))
}

# How many times re matches s, counting matches that share a delimiter.
# Whether a line names a JUCE tree (rule model-juce-trees): ValueTree as a word, or juce_data_structures, in its code,
# its comments or its strings alike; 1 for a line however many it names.
function juceTrees(text) {
    return ((" " text " ") ~ (W "ValueTree" W) || index(text, "juce_data_structures")) ? 1 : 0
}

function count(s, re,    n) {
    n = 0; s = " " s " "
    while (match(s, re)) { n++; s = substr(s, RSTART + RLENGTH - 1) }
    return n
}

# Whether out ends with an identifier or a number (not with a literal prefix such as u8 or L).
function identEnd(out) { return out ~ /[A-Za-z0-9_]$/ && !(out ~ /^(u8|u|U|L)$/ || out ~ /[^A-Za-z0-9_](u8|u|U|L)$/) }

# The code of one line: comments removed (also across lines), and string, character and raw string literals
# emptied (also across lines), except the path of an #include or #import. Each string literal's text (between its
# quotes, as written) is kept in litText, with the code before it on the line in litBefore, for user-text.
function strip(s,    out, keep, k, c, tok, delim, lit, j) {
    out = ""; nlits = 0
    while (s != "") {
        if (inblock) { k = index(s, "*/"); if (k == 0) return out
                       s = substr(s, k + 2); inblock = 0; out = out " "; continue }
        if (rawend != "") { k = index(s, rawend); if (k == 0) return out
                            s = substr(s, k + length(rawend)); rawend = ""; out = out DQ DQ; continue }
        if (!match(s, special)) return out s
        out = out substr(s, 1, RSTART - 1); tok = substr(s, RSTART, RLENGTH); s = substr(s, RSTART + RLENGTH)
        if (tok == "//") return out
        if (tok == "/*") { inblock = 1; continue }
        if (tok == "R" DQ) {
            if (identEnd(out)) { out = out "R"; s = DQ s; continue }
            k = index(s, "("); delim = (k > 1) ? substr(s, 1, k - 1) : ""
            rawend = ")" delim DQ; s = substr(s, k + 1); continue
        }
        if (tok == q && identEnd(out)) { out = out q; continue }
        lit = tok; j = 1
        keep = (out ~ /^[[:blank:]]*#[[:blank:]]*(include|import)[[:blank:]]*$/)
        while (j <= length(s)) { c = substr(s, j, 1)
            if (c == BS) { lit = lit substr(s, j, 2); j += 2; continue }
            lit = lit c; j++; if (c == tok) break }
        if (tok == DQ && !keep) { litText[++nlits] = substr(lit, 2, length(lit) - 2); litBefore[nlits] = out }
        s = substr(s, j); out = out (keep ? lit : tok tok)
    }
    return out
}

function normalise(path,    parts, n, i, stack, top, res) {
    n = split(path, parts, "/"); top = 0
    for (i = 1; i <= n; i++) {
        if (parts[i] == "." || parts[i] == "") continue
        if (parts[i] == "..") { if (top > 0) top--; continue }
        stack[++top] = parts[i]
    }
    res = ""; for (i = 1; i <= top; i++) res = res (i > 1 ? "/" : "") stack[i]
    return res
}

function dirname(file,    d) { d = file; sub("/[^/]*$", "", d); return d }

# Where an include points: a quoted one next to the including file if it starts with ./ or ../ or a file is
# there, else (and every <...> one) under src/, the include path of Phazite.
function resolve(file, target, delim,    near) {
    if (delim == DQ) {
        near = normalise(dirname(file) "/" target)
        if (index(target, "./") == 1 || index(target, "../") == 1 || (near in isFile)) return near
    }
    return normalise("src/" target)
}

function component(path) { sub("[.][^./]*$", "", path); return path }

function addEdge(from, to) {
    if (from == to || ((from, to) in edge)) return
    edge[from, to] = 1
    adjacent[from] = adjacent[from] " " to
}

# Whether an include path leads from node back to target (depth first; visited is cleared by the caller).
function reaches(node, target,    list, n, i, nxt) {
    n = split(adjacent[node], list, " ")
    for (i = 1; i <= n; i++) {
        nxt = list[i]
        if (nxt == target) return 1
        if (nxt in visited) continue
        visited[nxt] = 1
        if (reaches(nxt, target)) return 1
    }
    return 0
}

function countLoops(    c, list, n, i) {
    split("", list)
    n = 0
    for (c in adjacent) list[++n] = c
    sortList(list, n)
    for (i = 1; i <= n; i++) {
        split("", visited)
        if (!reaches(list[i], list[i])) continue
        hit("model-include-loops", list[i], 1)
        if (listing == "model-include-loops") say(list[i])
    }
}

# Files in no layer, files directly in src/model, src/player, src/ui, src/engine, src/sandbox, src/host or src/devices, and
# names in player_files and not_player_files that no file has.
function countFiles(    i, f, rest, named) {
    split("", named)
    for (i = 1; i <= nfiles; i++) {
        f = files[i]
        if (f !~ CXX || index(f, "src/") != 1) continue
        if (layerOf(f) == "") noLayer[++nnolayer] = f
        if (index(f, "src/model/") == 1) {
            rest = modelName(f)
            named[rest] = 1
            named[substr(rest, 1, index(rest, "/"))] = 1
        }
        rest = ""
        if (index(f, "src/model/") == 1) rest = substr(f, 11)
        else if (index(f, "src/player/") == 1) rest = substr(f, 12)
        else if (index(f, "src/ui/") == 1) rest = substr(f, 8)
        else if (index(f, "src/engine/") == 1) rest = substr(f, 12)
        else if (index(f, "src/devices/") == 1) rest = substr(f, 13)
        else if (index(f, "src/sandbox/") == 1) rest = substr(f, 13)
        else if (index(f, "src/host/") == 1) rest = substr(f, 10)
        if (rest == "" || index(rest, "/") > 0) continue
        hit("flat-files", f, 1)
        if (listing == "flat-files") say(f)
    }
    for (i = 1; i <= nplayerNames; i++) if (!(playerNames[i] in named)) noFile[++nnofile] = playerNames[i]
}

# A CMake line without its comment (from a # outside double quotes).
function cmakeCode(line,    i, c, inquotes, out) {
    if (index(line, "#") == 0) return line
    inquotes = 0; out = ""
    for (i = 1; i <= length(line); i++) {
        c = substr(line, i, 1)
        if (c == "#" && !inquotes) break
        if (c == BS && inquotes) { out = out substr(line, i, 2); i++; continue }
        if (c == DQ) inquotes = !inquotes
        out = out c
    }
    return out
}

# Source paths in CMakeLists.txt that name no file, and C/C++ files in src/ and tests/ that it does not name.
function countCmake(    i, j, n, line, words, w, f, named) {
    split("", named)
    for (i = 1; i <= ncmake; i++) {
        line = cmakeCode(cmake[i])
        gsub("[()]", " ", line)
        n = split(line, words, " ")
        for (j = 1; j <= n; j++) {
            w = words[j]
            if (length(w) >= 2 && substr(w, 1, 1) == DQ && substr(w, length(w)) == DQ) w = substr(w, 2, length(w) - 2)
            if (w !~ "^(src|tests|tools)/" || w !~ CXX) continue
            named[w] = 1
            if (w in isFile) continue
            hit("cmake-sources", w, 1)
            if (listing == "cmake-sources") say("CMakeLists.txt:" i ": " w " names no file")
        }
    }
    for (i = 1; i <= nfiles; i++) {
        f = files[i]
        if (f !~ CXX || (index(f, "src/") != 1 && index(f, "tests/") != 1) || (f in named)) continue
        hit("cmake-sources", f, 1)
        if (listing == "cmake-sources") say(f ": CMakeLists.txt doesn" q "t list it")
    }
}

function dump(    i, k, parts) {
    for (i = 1; i <= nrules; i++) print "total", rules[i], total[rules[i]] + 0
    for (k in keyCount) {
        split(k, parts, SUBSEP)
        print "key", parts[1], keyCount[k], parts[2]
    }
    for (i = 1; i <= nnolayer; i++) print "nolayer", noLayer[i]
    for (i = 1; i <= nnofile; i++) print "nofile", noFile[i]
}

# ---- Budgets ----

# Reads a budget line: returns 1 and sets bRule and bValue for "<rule> <number>", 0 for a blank or comment
# line, and -1 for anything else.
function parseBudget(line,    f) {
    sub(CR "$", "", line)
    if (line ~ /^[[:blank:]]*$/ || line ~ /^[[:blank:]]*#/) return 0
    if (line !~ /^[[:blank:]]*[^[:blank:]#]+[[:blank:]]+[0-9]+[[:blank:]]*$/) return -1
    split(line, f, " ")
    bRule = f[1]
    bValue = f[2] + 0
    return 1
}

# Keeps the highest budget each rule has in the files read so far, and the name of the file it came from.
function keepMax(budgets, from, r, v, name) {
    if (!(r in budgets) || v + 0 > budgets[r] + 0) {
        budgets[r] = v + 0
        from[r] = name
    }
}

# Compares counts with budgets; fills over and under with the differences and returns how many rules differ.
function judge(names, n, counts, budgets, over, under,    i, r, d) {
    d = 0
    for (i = 1; i <= n; i++) {
        r = names[i]
        if (counts[r] + 0 > budgets[r] + 0) { over[r] = counts[r] - budgets[r]; d++ }
        else if (counts[r] + 0 < budgets[r] + 0) { under[r] = budgets[r] - counts[r]; d++ }
    }
    return d
}

# Whether a rule's budget in now is above the one in before (a rule that either lacks isn't raised).
function wentUp(r, now, before) { return (r in now) && (r in before) && now[r] + 0 > before[r] + 0 }

# The rules whose budget is above the one in before, but those that only go down, which holdDown() keeps.
function raises(names, n, now, before, raised,    i, r, k) {
    k = 0
    for (i = 1; i <= n; i++) {
        r = names[i]
        if (!(r in onlyDown) && wentUp(r, now, before)) { raised[r] = before[r]; k++ }
    }
    return k
}

# Whether a merge of n commits counts some code by a rule for the first time: one of them has no budget for it (has, from
# takeEarlier()), so its code was never held to one.
function firstCounted(r, has, n,    i) {
    for (i = 1; n > 1 && i <= n; i++) if (!((r, i) in has)) return 1
    return 0
}

# Holds the budgets that only go down to the highest that the n commits before them have, where the count is above it too:
# held says what the budget file has instead. A merge may set a budget that one of them hasn't (firstCounted()), and every
# budget must equal its count. Returns how many it held.
function holdDown(names, n, counts, budgets, highest, has, nbefore, held,    i, r, k) {
    k = 0
    for (i = 1; i <= n; i++) {
        r = names[i]
        if (!(r in onlyDown) || !wentUp(r, budgets, highest) || firstCounted(r, has, nbefore) || counts[r] + 0 <= highest[r] + 0) continue
        held[r] = budgets[r]
        budgets[r] = highest[r]
        k++
    }
    return k
}

function exitStatus(ndiff, nraise, nother) { return (ndiff > 0 || nother > 0) ? 1 : (nraise > 0 ? 3 : 0) }

# A budget line with value in place of its number, right-aligned where the old number ended.
function withValue(line, value,    head, rest, numberEnd, out) {
    sub(CR "$", "", line)
    match(line, "^[[:blank:]]*[^[:blank:]]+")
    head = substr(line, 1, RLENGTH)
    rest = substr(line, RLENGTH + 1)
    match(rest, "[0-9]+")
    numberEnd = length(head) + RSTART + RLENGTH - 1
    out = head " "
    value = value ""
    while (length(out) + length(value) < numberEnd) out = out " "
    return out value
}

# Lowers each budget line whose count is lower, but none that holdDown() held, whose count is too high as well; returns how
# many, with the old values in lowered.
function lower(lines, n, counts, held, lowered,    i, k) {
    k = 0
    for (i = 1; i <= n; i++) {
        if (parseBudget(lines[i]) != 1 || !(bRule in counts) || counts[bRule] + 0 >= bValue || (bRule in held)) continue
        lowered[bRule] = bValue
        lines[i] = withValue(lines[i], counts[bRule] + 0)
        k++
    }
    return k
}

# Whether a commit message explains a raise of rule.
function explained(lines, n, rule,    i, start) {
    start = "^Architecture-Budget-Raise:[[:blank:]]*" rule
    for (i = 1; i <= n; i++)
        if (lines[i] ~ (start "$") || lines[i] ~ (start "[[:blank:]:]")) return 1
    return 0
}

# ---- Reports ----

# While hushed, as the self-test tries whole reports, nothing is printed.
function say(s) { if (!hushed) print s; said = 1 }
function blank() { if (said) say("") }
function fatal(s) { fatalMessage[++nfatal] = s }
function failed(    i) { for (i = 1; i <= nfatal; i++) print fatalMessage[i]; return 2 }
function trim(s) { sub("^[[:blank:]]+", "", s); sub("[[:blank:]]+$", "", s); return s }
function padTo(s, width) { while (length(s) < width) s = s " "; return s }

function ruleList(    i, s) {
    s = rules[1]
    for (i = 2; i <= nrules; i++) s = s ", " rules[i]
    return s
}

function sortList(a, n,    i, j, t) {
    for (i = 2; i <= n; i++) {
        t = a[i]
        for (j = i - 1; j > 0 && a[j] > t; j--) a[j + 1] = a[j]
        a[j + 1] = t
    }
}

# Modes check, update and staged.
function report(    i, r, ndiff, nover, nraise, nlow, over, under, raised, lowered) {
    for (i = 1; i <= nrules; i++)
        if (!(rules[i] in bud)) fatal(BUDGETS " has no budget for " rules[i] ".")
    if (nfatal) return failed()
    split("", over); split("", under); split("", raised); split("", lowered)
    holdDown(rules, nrules, cnt, bud, headMax, headHas, nheads, refused)
    ndiff = judge(rules, nrules, cnt, bud, over, under)
    nover = 0
    for (r in over) nover++
    if (nover > 0 && !havebase) return 4
    if (mode == "update") {
        nlow = lower(budgetLine, nbudgetLines, cnt, refused, lowered)
        if (nlow > 0) {
            for (i = 1; i <= nbudgetLines; i++) print budgetLine[i] > newfile
            close(newfile)
        }
        for (i = 1; i <= nrules; i++)
            if (rules[i] in lowered) say(rules[i] " " lowered[rules[i]] " -> " cnt[rules[i]])
        if (nlow == 0 && nover == 0 && nnolayer + nnofile == 0) say("Every count equals its budget.")
        ndiff = nover
        split("", under)
    }
    if (mode == "check") table(over, under, ndiff)
    for (i = 1; i <= nrules; i++) if (rules[i] in over) overBlock(rules[i], over[rules[i]])
    for (i = 1; i <= nrules; i++) if (rules[i] in under) underBlock(rules[i], under[rules[i]])
    if (nnolayer > 0) noLayerBlock()
    if (nnofile > 0) noFileBlock()
    nraise = 0
    if (mode == "staged") {
        nraise = raises(rules, nrules, bud, headMax, raised)
        if (nraise > 0) blank()
        for (i = 1; i <= nrules; i++) {
            r = rules[i]
            if (r in raised) say(r ": budget " raised[r] " in " headFrom[r] ", " bud[r] " staged.")
        }
    }
    else if (mode == "check" && raises(rules, nrules, bud, baseBud, raised) > 0) {
        blank()
        for (i = 1; i <= nrules; i++) {
            r = rules[i]
            if (r in raised)
                say(r ": the budget went up from " raised[r] " in " rev " to " bud[r] ". The commit that raises it needs the line " DQ "Architecture-Budget-Raise: " r " " raised[r] " -> " bud[r] ": <reason>" DQ " in its message (CI and pre-push check it).")
        }
    }
    if (mode == "check") {
        # One that only goes down and is above the base's all the same: whether it may be is for --range to say, commit by commit.
        for (i = 1; i <= nrules; i++) {
            r = rules[i]
            if (!(r in onlyDown) || !wentUp(r, bud, baseBud) || firstCounted(r, headHas, nheads)) continue
            blank()
            say(r ": the budget went up from " baseBud[r] " in " rev " to " bud[r] ", though it only goes down. " mergesMay " (CI and pre-push check each commit).")
        }
    }
    return exitStatus(ndiff, nraise, nnolayer + nnofile)
}

function table(over, under, ndiff,    i, r, line) {
    say("Architecture budgets (" BUDGETS "):")
    for (i = 1; i <= nrules; i++) {
        r = rules[i]
        line = padTo("    " r " ", 36 - length(cnt[r] "")) cnt[r] " of " bud[r]
        if (r in over) line = line "  " over[r] " over"
        else if (r in under) line = line "  " under[r] " under"
        say(line)
    }
    if (ndiff == 0 && nnolayer + nnofile == 0) say("Every count equals its budget.")
}

function overBlock(r, n,    k, parts, keys, nk, i, old, limit) {
    limit = (r in headMax) ? headMax[r] + 0 : 0
    blank()
    say(r ": " cnt[r] ", " n " more than its budget of " bud[r] ".")
    if (r in refused) {
        say("    The " refused[r] " in " BUDGETS " is refused, whatever the commit" q "s message says: " headFrom[r] " has " headMax[r] ".")
        if (mode == "staged" && nheads == 1) say("    If you are amending HEAD, and it isn" q "t a merge, take it back with git reset --soft HEAD^ and commit anew: the budget is then held to that of the commit before it.")
    }
    if ((r in onlyDown) && firstCounted(r, headHas, nheads))
        say("    One of the commits that this merge joins has no budget for this rule: set the budget to " cnt[r] ", the merged code" q "s count.")
    else if ((r in onlyDown) && !(r in headMax))
        say("    HEAD has no budget for this rule: set the budget to " cnt[r] ", the code" q "s count.")
    else {
        if (limit > bud[r] + 0) say("    " headFrom[r] " has " limit (nheads > 1 ? ", and a merge may keep the highest budget of the commits it joins" : "") ": set the budget to " (cnt[r] + 0 < limit ? cnt[r] : limit) ".")
        if ((r in onlyDown) && cnt[r] + 0 > limit) say("    This budget only goes down. " mergesMay ".")
    }
    say("    What counts: " what[r] ".")
    say("    Instead: " instead[r])
    if (gha) say("::error title=Architecture budget::" r " " cnt[r] ", budget " bud[r] ". " toupper(substr(instead[r], 1, 1)) substr(instead[r], 2))
    if (haveBaseCounts) {
        split("", keys)
        nk = 0
        for (k in keyCnt) {
            split(k, parts, SUBSEP)
            if (parts[1] == r && keyCnt[k] > ((k in baseKeyCnt) ? baseKeyCnt[k] : 0)) keys[++nk] = parts[2]
        }
        sortList(keys, nk)
        if (nk > 0) say("    Grown since " rev ":")
        for (i = 1; i <= nk; i++) {
            k = r SUBSEP keys[i]
            old = (k in baseKeyCnt) ? baseKeyCnt[k] : 0
            say("        " keys[i] ": " old " -> " keyCnt[k])
            if (gha) say("::error file=" keys[i] ",title=" r "::" old " -> " keyCnt[k] " since " rev)
        }
        if (nk == 0 && (r in baseBud) && baseBud[r] > bud[r] && limit <= bud[r] + 0)
            say("    No file has more than in " rev "; the budget is below " rev q "s (" baseBud[r] "): put it back.")
        else if (nk == 0) say("    No file has more than in " rev ".")
    }
    say("    Every match: sh tools/check-architecture.sh --list " r)
}

function underBlock(r, n) {
    blank()
    say(r ": " cnt[r] ", " n " fewer than its budget of " bud[r] ". Lower the budget in this commit:")
    say("    sh tools/check-architecture.sh --update")
    if (mode == "staged") say("    git add " BUDGETS)
    if (gha) say("::error title=Architecture budget::" r " " cnt[r] ", budget " bud[r] ". Lower the budget in the same commit with sh tools/check-architecture.sh --update.")
}

function noLayerBlock(    i) {
    blank()
    say("These C/C++ files are in no layer the architecture rules know (src/app, src/gallery, src/ui, src/services, src/player, src/model, src/engine, src/sandbox, src/host, src/devices, src/text):")
    for (i = 1; i <= nnolayer; i++) {
        say("    " noLayer[i])
        if (gha) say("::error file=" noLayer[i] ",title=Architecture layers::This file is in no layer the architecture rules know.")
    }
    say("Move them into one of those folders, or add the new layer and its rules to tools/check-architecture.sh.")
}

function noFileBlock(    i) {
    blank()
    say("These names in player_files and not_player_files (tools/check-architecture.sh) have no file in src/model:")
    for (i = 1; i <= nnofile; i++) {
        say("    " noFile[i])
        if (gha) say("::error file=tools/check-architecture.sh,title=Architecture layers::" noFile[i] " in player_files or not_player_files has no file in src/model.")
    }
    say("Give each its new name there in the commit that moves or renames the file, or take it out with the file: model-editing-to-player counts by these names.")
}

# Mode range: how the commit read last raises rule r above every parent's budget: "" = not at all, or its message says why;
# "unexplained" = its message doesn't; and for a budget that only goes down by the commit's own check script, whatever the
# message says, "refused", or for a merge with a parent that has no budget for the rule (firstCounted()) "set" to no more than
# the merged code's count, "above" it, or "uncounted" while mode range hasn't got that count. A rule that no parent has (one
# the commit adds), or that the commit drops, raises nothing.
function raiseOf(r) {
    if (!wentUp(r, commitBud, parentMax)) return ""
    if (!(r in commitDown)) return explained(message, nmessage, r) ? "" : "unexplained"
    if (!firstCounted(r, parentHas, nparents)) return "refused"
    if (!((commitId, r) in mergeCnt)) return "uncounted"
    return commitBud[r] + 0 > mergeCnt[commitId, r] + 0 ? "above" : "set"
}

# Mode range: a commit is done; keep what to say of its raises, and the merges whose counts are wanted.
function finishCommit(    i, r, how, s) {
    if (!inCommit) return
    inCommit = 0
    ncommits++
    for (i = 1; i <= ncommitRules; i++) {
        r = commitRules[i]
        how = raiseOf(r)
        if (how == "") continue
        if (how == "uncounted") {
            if (havecounts) fatal("The check script of the merge " commitHash " doesn" q "t count " r ", so the budget that the merge sets can" q "t be checked.")
            else if (nwanted == 0 || wanted[nwanted] != commitId) wanted[++nwanted] = commitId
            continue
        }
        s = r " " parentMax[r] " -> " commitBud[r]
        if (how == "set") {
            rangeSays(s ", which this merge may set, as one of its parents has no budget for the rule: the merged code has " mergeCnt[commitId, r] ".")
            continue
        }
        if (how == "unexplained") {
            nunexplained++
            rangeSays(s ", and the message has no Architecture-Budget-Raise line for it.")
            s = s " without an Architecture-Budget-Raise line"
        }
        else {
            nrefused++
            s = s (how == "above" ? ", though the merged code has " mergeCnt[commitId, r] : ", though it only goes down")
            rangeSays(s ".")
        }
        if (gha) rangeLine[++nrangeLines] = "::error title=Architecture budget raised::" commitHash " raises " s
    }
}

# Mode range: keeps what to say of the commit read last until every commit is read, as a range that needs a merge's counts
# asks for them first (exit code 4) and says nothing else.
function rangeSays(s) { rangeLine[++nrangeLines] = commitHash " " DQ commitSubject DQ ": " s }

function rangeResult(    i) {
    if (nwanted > 0) {
        for (i = 1; i <= nwanted; i++) print wanted[i]
        return 4
    }
    for (i = 1; i <= nrangeLines; i++) say(rangeLine[i])
    if (nunexplained > 0)
        say("A budget goes up only on purpose: add " DQ "Architecture-Budget-Raise: <rule> <old> -> <new>: <reason>" DQ " to that commit" q "s message (git rebase -i, reword).")
    if (nrefused > 0) {
        say("Such a budget only goes down, whatever the message says: take the new includes out of that commit and put the budget back (git rebase -i, edit). " mergesMay ".")
        return 1
    }
    if (nunexplained > 0) return 3
    # Only the commits that change the budget file were read: no other commit can raise a budget.
    if (ncommits + 0 == 0) say("No commit in the range changes " BUDGETS ", so none raises a budget.")
    else if (ncommits == 1) say("1 commit in the range changes " BUDGETS ", and it raises no " (nrangeLines > 0 ? "other " : "") "budget without an Architecture-Budget-Raise line.")
    else say(ncommits " commits in the range change " BUDGETS ", and none raises " (nrangeLines > 0 ? "another" : "a") " budget without an Architecture-Budget-Raise line.")
    return 0
}

# ---- Self-test ----

function check(ok, what_) {
    if (ok) return
    print "    " what_
    selfTestFailed = 1
}

function selfTest(    i, r, got, names, counts, budgets, over, under, now, before, from, has, held, raised, lines, lowered, msg) {
    for (i = 1; i <= nexpect; i++) {
        r = expectOrder[i]
        got = (r == "no-layer") ? nnolayer : (r == "no-file") ? nnofile : total[r] + 0
        check(got == expect[r], r ": counted " got ", expected " expect[r])
    }
    # An empty player_files, with a name that no file has in not_player_files.
    takePlayer("", "play/Files gone/Files")
    nnofile = 0
    countFiles()
    check(!isPlayer("src/model/play/Song.h") && nnofile == 0, "with no name in player_files, a file is the player" q "s or a name is said to have no file")
    check(nheads == 2 && headMax["upward-includes"] == 1 && firstCounted("upward-includes", headHas, nheads), "a merged commit that has no budget file isn" q "t taken for one without a budget")
    check(parseBudget("a 1" CR) == 1 && bRule == "a" && bValue == 1, "a budget line ending in CR+LF doesn" q "t parse")
    check(parseBudget("# note" CR) == 0 && parseBudget("" CR) == 0, "a comment or blank line ending in CR+LF isn" q "t skipped")
    check(parseBudget("ui-undo-steps forty") == -1, "a malformed budget line is accepted")

    split("a b", names, " ")
    split("", counts); split("", budgets); split("", over); split("", under)
    counts["a"] = 1; counts["b"] = 2; budgets["a"] = 1; budgets["b"] = 3
    check(judge(names, 2, counts, budgets, over, under) == 1 && !("a" in over) && !("b" in over) && !("a" in under) && under["b"] == 1 && exitStatus(1, 0, 0) == 1, "counts a=1 b=2 with budgets a=1 b=3 don" q "t give b 1 under")
    split("", counts); split("", budgets); split("", over); split("", under)
    counts["a"] = 9; budgets["a"] = 10
    check(judge(names, 1, counts, budgets, over, under) == 1 && under["a"] == 1, "9 isn" q "t below 10")

    split("", now); split("", before); split("", from); split("", raised)
    now["a"] = 2
    keepMax(before, from, "a", 1, "HEAD")
    check(raises(names, 1, now, before, raised) == 1 && raised["a"] == 1 && exitStatus(0, 1, 0) == 3, "a=2 staged with a=1 in HEAD isn" q "t a raise")
    now["a"] = 10; before["a"] = 9
    check(wentUp("a", now, before), "10 isn" q "t above 9")
    now["a"] = 2
    split("", before); split("", raised)
    check(raises(names, 1, now, before, raised) == 0, "a raise is reported without a HEAD budget file")
    keepMax(before, from, "b", 5, "HEAD")
    check(raises(names, 1, now, before, raised) == 0, "a raise is reported for a rule HEAD lacks")
    split("", before)
    keepMax(before, from, "a", 1, "HEAD")
    keepMax(before, from, "a", 2, "MERGE_HEAD")
    check(raises(names, 1, now, before, raised) == 0 && from["a"] == "MERGE_HEAD", "a raise is reported although MERGE_HEAD has a=2")
    # A budget file that drops a rule (gone) and adds one at 0 (new) raises nothing, staged or in a range.
    split("a new", names, " ")
    split("", now); split("", before); split("", from); split("", raised)
    now["a"] = 1; now["new"] = 0
    keepMax(before, from, "a", 1, "HEAD")
    keepMax(before, from, "gone", 4, "HEAD")
    check(raises(names, 2, now, before, raised) == 0, "a staged budget file that drops a rule and adds one at 0 raises a budget")
    split("", commitBud); split("", parentMax); split("", parentFrom); split("", message); nmessage = 0
    commitBud["a"] = 1; commitBud["new"] = 0
    keepMax(parentMax, parentFrom, "a", 1, "")
    keepMax(parentMax, parentFrom, "gone", 4, "")
    check(raiseOf("a") == "" && raiseOf("new") == "" && raiseOf("gone") == "", "--range takes a commit that drops a rule and adds one at 0 for a raise")
    commitBud["a"] = 2
    check(raiseOf("a") == "unexplained", "--range misses a commit that raises a from 1 to 2")
    message[++nmessage] = "Architecture-Budget-Raise: a 1 -> 2: why"
    check(raiseOf("a") == "", "--range takes an explained raise of a for an unexplained one")

    # The budget of down only goes down; that of a goes up with a reason. A commit takes both from 5 to 6.
    onlyDown["down"] = 1
    split("a down", names, " ")
    split("", counts); split("", before); split("", from); split("", has); split("", held); split("", over); split("", under); split("", raised)
    counts["a"] = 6; counts["down"] = 6
    split("", now); now["a"] = 6; now["down"] = 6
    takeEarlier("a 5", before, from, has, 1, "HEAD"); takeEarlier("down 5", before, from, has, 1, "HEAD")
    check(holdDown(names, 2, counts, now, before, has, 1, held) == 1 && held["down"] == 6 && now["down"] == 5 && now["a"] == 6, "a budget that only goes down isn" q "t held to HEAD" q "s 5")
    check(judge(names, 2, counts, now, over, under) == 1 && over["down"] == 1 && raises(names, 2, now, before, raised) == 1 && ("a" in raised), "a raise of a budget that only goes down isn" q "t over it, or counts as one that a reason lets pass")
    # A merge of two commits that both have the rule, at 5 and 7: the higher is the limit.
    takeEarlier("a 7", before, from, has, 2, "MERGE_HEAD"); takeEarlier("down 7", before, from, has, 2, "MERGE_HEAD")
    split("", held)
    now["down"] = 7; counts["down"] = 7
    check(holdDown(names, 2, counts, now, before, has, 2, held) == 0 && now["down"] == 7, "a merge can" q "t keep the higher of two budgets that only go down")
    now["down"] = 8; counts["down"] = 8
    check(holdDown(names, 2, counts, now, before, has, 2, held) == 1 && now["down"] == 7, "a merge raises a budget that only goes down and that both sides have")
    # A budget above HEAD's whose count isn't is one to lower, not one refused.
    now["down"] = 8; counts["down"] = 4
    check(holdDown(names, 2, counts, now, before, has, 2, held) == 0 && now["down"] == 8, "a budget that only goes down is refused though its count is lower")
    # Nor is one that isn't above HEAD's, though its count is.
    now["down"] = 5; counts["down"] = 8
    check(holdDown(names, 2, counts, now, before, has, 2, held) == 0 && now["down"] == 5, "a budget that isn" q "t above HEAD" q "s is refused")
    # A merge with a commit that has no budget for the rule sets it to the merged code's count.
    split("", before); split("", from); split("", has)
    takeEarlier("a 5", before, from, has, 1, "HEAD"); takeEarlier("down 5", before, from, has, 1, "HEAD"); takeEarlier("a 5", before, from, has, 2, "MERGE_HEAD")
    now["down"] = 9; counts["down"] = 9
    split("", raised)
    check(holdDown(names, 2, counts, now, before, has, 2, held) == 0 && now["down"] == 9 && raises(names, 2, now, before, raised) == 1 && !("down" in raised), "a merge with a commit that has no budget for a rule can" q "t set it, or needs a reason")
    check(firstCounted("down", has, 2) && !firstCounted("a", has, 2), "a side of a merge that has no budget for a rule isn" q "t told from one that has")
    # A commit that adds the rule, and is no merge, sets its first budget.
    split("", before); split("", from); split("", has)
    takeEarlier("a 5", before, from, has, 1, "HEAD")
    check(holdDown(names, 2, counts, now, before, has, 1, held) == 0 && now["down"] == 9 && !firstCounted("down", has, 1), "a commit that adds a rule can" q "t set its budget")

    # The same in a range, which goes by the commit's own list in place of onlyDown. The message's reason changes nothing.
    split("", commitBud); split("", parentMax); split("", parentFrom); split("", parentHas); split("", message); split("", mergeCnt); split("", commitDown)
    commitId = "m"; nparents = 1
    commitBud["down"] = 6
    message[1] = "Architecture-Budget-Raise: down 5 -> 6: why"; nmessage = 1
    takeEarlier("down 5", parentMax, parentFrom, parentHas, 1, "")
    check(raiseOf("down") == "", "--range refuses an explained raise of a budget that went up with a reason when the commit was made")
    takeCommitDown("other down")
    check(raiseOf("down") == "refused", "--range lets a reason raise a budget that only goes down")
    takeEarlier("down 6", parentMax, parentFrom, parentHas, 2, ""); nparents = 2
    check(raiseOf("down") == "", "--range refuses a merge that keeps the higher of two budgets")
    commitBud["down"] = 7
    check(raiseOf("down") == "refused", "--range lets a merge raise a budget that only goes down and that both sides have")
    nparents = 3
    check(raiseOf("down") == "uncounted", "--range doesn" q "t ask for the count of a merge with a commit that has no budget for the rule")
    mergeCnt["m", "down"] = 7
    check(raiseOf("down") == "set", "--range refuses a merge that sets a budget to the merged code" q "s count")
    mergeCnt["m", "down"] = 6
    check(raiseOf("down") == "above", "--range lets a merge set a budget above the merged code" q "s count")

    split("", lines); split("", counts); split("", held); split("", lowered)
    lines[1] = "a    10"; lines[2] = "b     3"; lines[3] = "down  9"
    counts["a"] = 7; counts["b"] = 5; counts["down"] = 8; held["down"] = 9
    check(lower(lines, 3, counts, held, lowered) == 1 && lines[1] == "a     7" && lines[2] == "b     3" && lines[3] == "down  9" && lowered["a"] == 10, "--update gives " DQ lines[1] DQ ", " DQ lines[2] DQ " and " DQ lines[3] DQ)

    split("", msg)
    msg[1] = "Move the window hook"; msg[2] = ""; msg[3] = "Architecture-Budget-Raise: a 1 -> 2: why"
    check(explained(msg, 3, "a"), "the Architecture-Budget-Raise line for a doesn" q "t explain a raise of a")
    msg[3] = "Architecture-Budget-Raise: ab 1 -> 2"
    check(!explained(msg, 3, "a"), "an Architecture-Budget-Raise line for ab explains a raise of a")

    # The built-in commits, read as mode range reads them.
    check(ncommits == 3 && nrefused == 1 && nunexplained == 1 && nwanted == 1 && wanted[1] == "three", "--range finds in the built-in commits " (nrefused + 0) " raises to refuse, " (nunexplained + 0) " without a reason and " (nwanted + 0) " merges to count, expected 1 of each")
    hushed = 1; nwanted = 0
    check(rangeResult() == 1, "--range passes a raise that it refuses")
    nrefused = 0
    check(rangeResult() == 3, "--range passes a raise without a reason")
    nunexplained = 0
    check(rangeResult() == 0, "--range stops commits that raise nothing")

    # A whole report of --staged: every budget and count at 5, as in HEAD, then those of one rule at 6. The first rule's
    # budget only goes down here, and the second's may go up.
    mode = "staged"; havebase = 1; nheads = 1; nnolayer = 0; nnofile = 0
    split("", onlyDown); split("", bud); split("", cnt); split("", headMax); split("", headFrom); split("", headHas)
    onlyDown[rules[1]] = 1
    for (i = 1; i <= nrules; i++) {
        bud[rules[i]] = 5; cnt[rules[i]] = 5
        takeEarlier(rules[i] " 5", headMax, headFrom, headHas, 1, "HEAD")
    }
    check(report() == 0, "--staged stops a commit whose counts and budgets are those of HEAD")
    bud[rules[2]] = 6; cnt[rules[2]] = 6
    check(report() == 3, "--staged passes a raise")
    bud[rules[2]] = 5; cnt[rules[2]] = 5; bud[rules[1]] = 6; cnt[rules[1]] = 6
    check(report() == 1 && (rules[1] in refused), "--staged passes a raise of a budget that only goes down")
    split("", refused); bud[rules[1]] = 6; nheads = 2
    for (i = 2; i <= nrules; i++) takeEarlier(rules[i] " 5", headMax, headFrom, headHas, 2, "MERGE_HEAD")
    check(report() == 0, "--staged stops a merge with a commit that has no budget for a rule, which sets it")
    nnofile = 1; noFile[1] = "gone/File"
    check(report() == 1, "--staged passes a name in player_files that no file has")
    return selfTestFailed ? 1 : 0
}
AWK
}

# The built-in examples of the self-test: lines as git grep prints them. The self-test has settings of its own: it treats
# src/model/Undo.cpp as the undo code, lets src/devices include juce_core and juce_dsp, src/engine juce_core, src/sandbox
# juce_events and src/text no JUCE, orders src/ui's folders theme, x, views, and takes src/model/play/ but its Files, b's
# Recorder and gone/Player, which has no file, for the player's.
# tracktion counts 32 in them: in src/model, src/services, src/ui, src/app, src/engine, src/host
# and src/devices (none in src/sandbox, src/gallery or src/player), in src/Fixture.cpp (in no layer), in tests/ and in tools/,
# but none in comments, in strings (src/model/Flat.h) or in src/ui/Fixture.txt; ui-internal-includes counts 4, three
# in src/ui, one of these a header of the player's, and one in src/gallery (src/services, src/app and src/devices include
# the model's too). upward-includes counts 20, three of them into or out of src/gallery (from src/services and src/ui into
# it, from it into src/app) and six into or out of src/player (from src/model, src/engine and src/host into it, from it into
# src/services, src/ui and src/app), which src/services and src/ui may include, and which may include src/model, src/engine
# and src/sandbox. model-include-loops counts 4, two in src/model/b and two in src/player/x. flat-files counts 7, one of them
# in src/player.
# layer-juce-modules counts 6: two in src/devices/x/Dsp.h (a window module, and one in quotes, with blanks), one in
# src/engine/x/Eng.cpp (a header inside a module that only src/sandbox may include), juce_data_structures in
# src/sandbox/x/Shm.h, and two in src/text (a window module among them, in quotes), but none in a comment, a string, a layer
# that has no list (src/host) or an include of src/devices/juce_events/juce_events.h, a file of Phazite's own.
# ui-folder-order counts 7: in src/ui/x/Order.cpp a later folder, also in angle brackets, by a relative path and after a
# comment, and one the order doesn't name (src/ui/new), in src/ui/theme/Look.cpp the one after the next, and in src/ui/new
# another that it doesn't name, but no earlier folder nor its own, none in a comment or a string, no file directly in src/ui
# (which flat-files counts), no folder of src/model that is called views, and none that the order names in src/ui/new.
# model-base-upward counts 4, in src/model/base/internal/Low.h: other folders of src/model, also in angle brackets, by a
# relative path and named like base/ (src/model/basement), but not base/ itself, a lower layer, a comment or a string, nor what
# src/model/basement includes.
# model-editing-to-player counts 7: 4 in src/model/a/Edit.cpp (the player's folder, also in angle brackets, a file of its and
# that file's internal/ header), 2 in src/model/play/Files.h, which isn't the player's, and 1 in src/model/base/internal/Low.h,
# which model-base-upward counts too, but none for what is only named alike (Files, src/model/playlist/, RecorderList), in a
# comment, a string, the player's own files or src/services.
# model-message-manager counts 3, all on line 10 of src/model/a/Edit.cpp, but none in a longer name, a comment, a string, the
# player's own files, src/player or src/services.
# ui-design-literals counts 15: 12 in src/ui/Fixture.cpp (lines 14 to 20: two colours, one, three font sizes, two
# corners, one, two constants, one corner), 2 in src/app/Fixture.cpp and 1 in src/gallery/Fixture.cpp, but none in
# src/ui/theme, in a transparent colour, a colour or size worked out from variables or tokens, a line thickness, layout,
# a string, a comment, a call whose arguments go on to the next line, or a variable that isn't const.
# model-window-includes counts 4: juce_gui_basics in src/model and in src/player, juce_gui_extra in src/services and
# juce_graphics in src/devices.
# immer-outside-model counts 4: in src/ui, src/player, src/engine and src/Fixture.cpp (in no layer), but none in src/model, a
# comment, a string, tests/ or tools/. juce-undo counts 1: in src/model/a/Fixture.h, but none in a comment, a string or
# tests/. juce-xml-reads counts 5: in src/host/x/Host.cpp (parseXML, XmlDocument, parseXMLIfTagMatches, getXmlFromBinary
# and ValueTree::fromXml, but no XmlElement), but none in a comment, tests/ or src/devices/core/OutsideXml.cpp, the one
# function that may call JUCE's reader. model-juce-trees counts 7: 3 in src/model/a/Fixture.h (a juce::ValueTree, a comment that names one, the include of
# juce_data_structures, each line once, but no XmlElement, ValueTreeSynchroniser or ValueTrees), 1 in src/player/x/Play.cpp,
# 1 in src/engine/x/Eng.cpp, 1 in src/devices/x/Dsp.cpp (in a comment) and 1 in src/sandbox/x/Shm.h, but none in src/services
# or tests/. ui-undo-steps counts 3 (src/ui/Fixture.cpp, src/app/Fixture.cpp and src/gallery/Fixture.cpp), and none in
# getSongHistory() or the UI's own beginStep; model-undo-steps counts 4, 3 in src/model/a/Fixture.h and 1 in
# src/player/x/Play.cpp, but none in the undo code or in a longer name (renameSteps). upward-includes counts three more in src/text (a layer's header, also in angle brackets
# and in a folder named as a module of JUCE's, but not a standard header, PhaziteText/ nor JUCE's, which layer-juce-modules
# counts). user-text counts 26: 3 in src/ui/x/Words.cpp ("Add Track", "Drive", and "Two
# words" "joined" as one), 5 more on its line 14 ("Fade", "A/B", "Pre/Post", "dB", "Drive", but no hex number, colour or
# path), 1 in src/ui/x/Log2.cpp (a log left open at the end of Log1.cpp ends with its file), 1 in src/ui/x/Block.cpp (below
# a block marked "not user text", none inside it), 1 in src/ui/x/Block3.cpp (a marked block left open ends with its
# file) and 3 in src/ui/x/Block4.cpp (a marker with no block under it marks nothing), and the words of undo steps and strings elsewhere
# (4 in src/model/a/Fixture.h, "Add" among them, 1 in src/model/Flat.h, 3 in src/ui/Fixture.cpp, 2 in src/app/Fixture.cpp, 1 in src/devices/x/Dsp.cpp, 1 in
# src/host/x/Host.cpp), but none in IDs, a
# list of IDs, a name a call takes, a comparison, a log, an assertion (also on the line below), a URL, file types, a
# switch, a hex number, markup, a CONSTANT_NAME, a line marked "not user text" (or below such a line), the name of a thread (BackgroundJobs, Thread) or a key looked up (containsKey), the name a
# text of the table is saved by written beside it, an ID pasted together in a macro, a character or raw literal, a literal without two letters in a row, src/gallery, tests/, tools/ or a file in no layer, a Key's or Keys' value. utf8-views counts 6 in
# src/ui/x/Views.cpp: a view's data() with its size, alone, and from a call's element, a declaration's (in parentheses
# and in braces) and a braced { x.data(), x.size() } returned, but none made with fromUTF8, from a whole string, from
# data() + 1, in a comment, or braced from two views.
fixture() {
    cat <<'FIXTURE'
src/model/a/Fixture.h:1:#include "../../ui/Panels.h"
src/model/a/Fixture.h:2:#include "ui/Controls.h" // why
src/model/a/Fixture.h:3:// #include "app/MainWindow.h"
src/model/a/Fixture.h:4:#  include <juce_gui_basics/juce_gui_basics.h>
src/model/a/Fixture.h:5:#include "../commands/Registry.h"
src/model/a/Fixture.h:6:/* #include <juce_gui_extra/juce_gui_extra.h>
src/model/a/Fixture.h:7:   juce::KeyPress k; */ juce::Component* c; juce::Colour col; juce::ComponentPeer* p;
src/model/a/Fixture.h:8:auto s = "juce::KeyPress"; auto e = juce::KeyPress::escapeKey;
src/model/a/Fixture.h:9:edit.getHistory().beginStep ("Add"); h.renameStep ("Rename"); h.noteMoveByHand(); h.renameSteps();
src/model/a/Fixture.h:10:te::Edit* e; tracktion::engine::Clip* c; // te::Track
src/model/a/Fixture.h:11:juce::UndoManager* um; auto s = "juce::UndoableAction"; // juce::UndoableAction
src/model/a/Fixture.h:12:juce::ValueTree t; auto x = juce::XmlElement ("A"); juce::ValueTreeSynchroniser* y; // ValueTrees
src/model/a/Fixture.h:13:// a juce::ValueTree in a comment, and another: ValueTree
src/model/a/Fixture.h:14:#include <juce_data_structures/juce_data_structures.h>
src/model/a/internal/Side.h:1:#include <tracktion_engine/tracktion_engine.h>
src/model/Flat.h:1:/* #include <tracktion_engine/tracktion_engine.h>
src/model/Flat.h:2:   namespace te = tracktion; */ auto s = "namespace te = tracktion;";
src/model/Undo.cpp:1:history.beginStep (name); history.undoStep(); history.renameStep (name); history.noteMoveByHand();
src/model/b/One.h:1:#include "Two.h"
src/model/b/Two.h:1:#include "One.h"
src/model/b/Two.cpp:1:#include "Two.h"
src/model/b/Two.cpp:2:auto* t = te::findTrackForID (e, id);
src/model/b/Two.cpp:3:#include <immer/map.hpp>
src/model/b/Three.cpp:1:#include "One.h"
src/services/Fixture.cpp:1:#include <juce_gui_extra/juce_gui_extra.h>
src/services/Fixture.cpp:2:#include "app/MainWindow.h"
src/services/Fixture.cpp:3:#include <tracktion_graph/tracktion_graph.h>
src/services/Fixture.cpp:4:te::Engine* engine;
src/services/Fixture.cpp:5:#include "model/a/internal/Side.h"
src/services/Fixture.cpp:6:// #include <immer/set.hpp>
src/services/Fixture.cpp:7:#include "gallery/Fixture.cpp"
src/services/Fixture.cpp:8:juce::ValueTree settings;
src/services/Fixture.cpp:9:#include "model/play/Engine.h"
src/services/Fixture.cpp:10:juce::MessageManager::callAsync (f);
src/services/Fixture.cpp:11:#include "player/Flat.h"
src/ui/Fixture.cpp:1:#include <tracktion_engine/tracktion_engine.h> // te::Edit
src/ui/Fixture.cpp:2:#include "app/MainWindow.h"
src/ui/Fixture.cpp:3:#include "model/a/Fixture.h"
src/ui/Fixture.cpp:4:te::Edit* e; // te::Track
src/ui/Fixture.cpp:5:auto s = "te::x // y"; phazite::te::Clip* c; Note::Kind k; byte::x;
src/ui/Fixture.cpp:6:char q = '"'; auto n = 1'000; tracktion::engine::Edit* t;
src/ui/Fixture.cpp:7:auto r = R"x(te::A ")" )x"; std::vector<te::B*, te::C> v;
src/ui/Fixture.cpp:8:using namespace tracktion; namespace tr = tracktion; namespace te = tracktion;
src/ui/Fixture.cpp:9:using Edits = juce::Array<te::Edit*>; namespace tempo = phazite::tempo; namespace tracks {}
src/ui/Fixture.cpp:10:phazite::SongHistory* history; gesture.beginStep (context, "Add"); // UndoStep
src/ui/Fixture.cpp:11:auto m = R"(te::E
src/ui/Fixture.cpp:12:te::F)"; te::G g; auto c = L'x'; auto u = u8'y';
src/ui/Fixture.cpp:13:#include "model/a/internal/Side.h"
src/ui/Fixture.cpp:14:g.setColour (juce::Colours::red); g.fillAll (juce::Colours::transparentBlack); auto c = juce::Colour (0xff102030);
src/ui/Fixture.cpp:15:auto d = juce::Colour::fromRGB (10, 20, 30); auto e = juce::Colour::fromHSV (hue, 0.5f, 0.5f, 1.0f); juce::Colour f (r, g, b);
src/ui/Fixture.cpp:16:g.setFont (juce::FontOptions (12.0f)); g.setFont (juce::FontOptions (TextSize::body)); auto n = getNumberFont (11.0f); g.setFont (9.5f);
src/ui/Fixture.cpp:17:g.fillRoundedRectangle (area, 3.0f); g.drawRoundedRectangle (area, cornerRadius, 1.0f); g.drawRoundedRectangle (area.reduced (0.5f), 2.0f, 1.0f);
src/ui/Fixture.cpp:18:path.addRoundedRectangle (0.0f, 0.0f, 10.0f, 10.0f, 4.0f); g.fillRoundedRectangle (1, 2, 3, 4, radius); area.removeFromLeft (36).reduced (2, 0.5f);
src/ui/Fixture.cpp:19:constexpr float corner = 3.0f, gap = 2.0f; constexpr int fontHeight { 14 }; const auto cornerSize = std::min (2.0f, w); // juce::Colours::blue
src/ui/Fixture.cpp:20:auto s = "juce::Colours::green"; g.fillRoundedRectangle (juce::Rectangle<float> (0.0f, 0.0f, 4.0f, 4.0f), 2.0f); g.fillRoundedRectangle (area,
src/ui/Fixture.cpp:21:    2.0f); auto h = juce::FontOptions (TextSize::body * 0.8f); float cornerRadius = 4.0f;
src/ui/Fixture.cpp:22:#include <immer/flex_vector.hpp>
src/ui/Fixture.cpp:23:auto* target = context.getSongHistory(); // a command's undoTarget, not counted
src/ui/views/Fixture3.cpp:1:#include "../../model/a/internal/Side.h"
src/ui/views/Fixture3.cpp:2:#include "../../app/MainWindow.h"
src/ui/views/Fixture3.cpp:3:#include "../../gallery/Fixture.cpp"
src/app/Fixture.cpp:1:const phazite::UndoStep step (song, "Rename"); te::Edit* e2;
src/app/Fixture.cpp:2:#include "model/a/internal/Side.h"
src/app/Fixture.cpp:3:g.setColour (juce::Colours::white.withAlpha (0.5f)); g.fillRoundedRectangle (area, 6.0f);
src/app/Fixture.cpp:4:auto s = "#include <immer/set.hpp>";
src/ui/theme/Look.cpp:1:g.setColour (juce::Colours::black); g.fillRoundedRectangle (area, 3.0f); g.setFont (juce::FontOptions (12.0f));
src/ui/theme/Look.cpp:2:#include "ui/views/Fixture3.cpp"
src/app/MainWindow.h:1:// the main window
src/gallery/Fixture.cpp:1:#include "app/MainWindow.h"
src/gallery/Fixture.cpp:2:#include "model/a/internal/Side.h"
src/gallery/Fixture.cpp:3:g.setColour (juce::Colours::red); const phazite::UndoStep step (song, "Paint"); g.setColour (p.text);
src/devices/x/Dsp.h:1:#include <juce_dsp/juce_dsp.h>
src/devices/x/Dsp.h:2:#include <tracktion_engine/tracktion_engine.h>
src/devices/x/Dsp.h:3:#include "model/a/internal/Side.h"
src/devices/x/Dsp.h:4:#include "model/b/One.h"
src/devices/x/Dsp.h:5:#  include <juce_graphics/juce_graphics.h>
src/devices/x/Dsp.cpp:1:#include "Dsp.h"
src/devices/x/Dsp.cpp:2:te::Edit* e; juce::Component* c; juce::AudioBuffer<float> b; // tracktion::Edit
src/devices/x/Dsp.cpp:3:s.beginStep ("x"); auto t = "te::Edit";
src/devices/x/Dsp.h:6:#include "engine/x/Eng.h"
src/devices/x/Dsp.h:7:#  include  "juce_events/juce_events.h" // why
src/devices/x/Dsp.h:8:// #include <juce_events/juce_events.h>
src/devices/x/Dsp.h:9:auto s = "#include <juce_events/juce_events.h>"; // not user text: an include in a string
src/devices/juce_events/juce_events.h:1:// a header of Phazite's own, named as JUCE's
src/devices/x/Dsp.cpp:4:#include "text/Words.h"
src/devices/x/Dsp.cpp:5:/* ValueTree */ int n;
src/text/Words.h:1:#include "model/b/One.h"
src/text/Words.h:2:#include <juce_core/juce_core.h>
src/text/Words.h:3:#include <string_view>
src/ui/x/Words.cpp:1:setTitle ("Add Track"); auto id = "osc1On"; auto c = "edit.undo"; auto f = "notes.json"; auto i = "circle-x.svg";
src/ui/x/Words.cpp:2:{ .id = "drive", .name = "Drive" }, juce::Identifier ("Name Here"), tree.setProperty ("Some Name", 1, nullptr);
src/ui/x/Words.cpp:3:constexpr std::string_view choiceIDs[] = {
src/ui/x/Words.cpp:4:    "Ring Mod", "Pulse Width" };
src/ui/x/Words.cpp:5:DBG ("Loaded the thing"); jassert (x && "Never here"); if (name == "Master Bus" || name.startsWith ("Bus ")) return "Master";
src/ui/x/Words.cpp:6:static_assert (sizeof (int) == 4,
src/ui/x/Words.cpp:7:               "An int is four bytes");
src/ui/x/Words.cpp:8:auto u = "https://example.org/a b"; auto w = "*.wav;*.flac"; auto p = "--smoke-test"; auto k = "a-b-c"; auto x = "ff00aa";
src/ui/x/Words.cpp:9:auto m = "Saved once"; // not user text: the name it is saved by
src/ui/x/Words.cpp:10:// not user text: a format's word
src/ui/x/Words.cpp:11:auto v = "Vst Words"; auto e = "&amp;"; auto n = "PHAZITE_UPDATE_GOLDEN"; auto h = hasID (data, "VST3");
src/ui/x/Words.cpp:12:auto t = "Two words" "joined"; auto s = 'ab'; auto r = R"(Raw words)"; auto y = "x"; auto z = "1x 2"; Entry k { "Kick", words::kick }, s { "Snare", text::x }; makeChoice (band "Mode"); auto q = "point" #n "Tension";
src/ui/x/Words.cpp:13:#include "text/Words.h" // "Not a literal"
src/ui/x/Words.cpp:14:auto a = "Fade"; auto b = "A/B"; auto d = "Pre/Post"; auto g = "dB"; auto o = "Drive"; auto hx = "0x1F"; auto cl = "#ff00ff"; auto c6 = "C0FFEE"; auto pa = "presets/Drum.json"; auto p2 = "a/b/c";
src/ui/x/Words.cpp:15:{ .presetFolder = "Drum Sampler" }; auto dg = "ab12"; BackgroundJobs jobs { "Phazite loads", 1 }; auto t = std::make_unique<BackgroundJobs> ("Phazite reads", 1); if (data.containsKey ("LoopStart")) {} auto saveKey = "Saved Thing"; const char* columnKeys[] = { "First Column",
src/ui/x/Words.cpp:16:    "Second Column" };
src/ui/x/Log1.cpp:1:DBG ("Opened " << name
src/ui/x/Log2.cpp:1:auto after = "Some Words";
src/ui/x/Block.cpp:1:// not user text in the block below: a maker's words
src/ui/x/Block.cpp:2:namespace said
src/ui/x/Block.cpp:3:{
src/ui/x/Block.cpp:4:    auto a = "First words"; auto b = "Second words";
src/ui/x/Block.cpp:5:    auto f() { return "Inner words"; }
src/ui/x/Block.cpp:6:}
src/ui/x/Block.cpp:7:auto after = "Counted words";
src/ui/x/Block2.cpp:1:// not user text in the block below: a block left open ends with its file
src/ui/x/Block2.cpp:2:namespace open {
src/ui/x/Block3.cpp:1:auto later = "Counted too";
src/ui/x/Block4.cpp:1:// not user text in the block below: no block follows
src/ui/x/Block4.cpp:2:auto first = "Counted first";
src/ui/x/Block4.cpp:3:auto second = "Counted second";
src/ui/x/Block4.cpp:4:auto third = "Counted third";
src/text/Words.cpp:1:#include <model/a/Fixture.h>
src/text/Words.cpp:2:#include <PhaziteText/lists.h>
src/text/Words.cpp:3:#include <vector>
src/text/Words.cpp:4:#include "juce_gui_basics/juce_gui_basics.h"
src/text/Words.cpp:5:#include "devices/juce_events/juce_events.h"
src/ui/x/Order.cpp:1:#include "ui/views/Fixture3.cpp" // later
src/ui/x/Order.cpp:2:#  include <ui/views/Fixture3.cpp>
src/ui/x/Order.cpp:3:#include "../views/Fixture3.cpp"
src/ui/x/Order.cpp:4:#include "ui/new/Panel.h"
src/ui/x/Order.cpp:5:#include "ui/theme/Look.cpp"
src/ui/x/Order.cpp:6:#include "Words.cpp"
src/ui/x/Order.cpp:7:// #include "ui/views/Fixture3.cpp"
src/ui/x/Order.cpp:8:auto s = "#include <ui/views/Fixture3.cpp>"; // not user text: an include in a string
src/ui/x/Order.cpp:9:#include "model/views/Rows.h"
src/ui/x/Order.cpp:10:#include "ui/Fixture.cpp"
src/ui/x/Order.cpp:11:/* later */ #include "ui/views/Fixture3.cpp"
src/ui/new/Panel.h:1:#include "ui/views/Fixture3.cpp"
src/ui/new/Panel.h:2:#include "ui/newer/Shelf.h"
src/ui/newer/Shelf.h:1:#include "Rack.h"
src/ui/newer/Rack.h:1:// in a folder that the order doesn't name
src/model/views/Rows.h:1:// a folder of the model's, named as one of the UI's
src/model/base/internal/Low.h:1:#include "model/a/Fixture.h" // above
src/model/base/internal/Low.h:2:#  include <model/b/One.h>
src/model/base/internal/Low.h:3:#include "../../play/Engine.h"
src/model/base/internal/Low.h:4:#include "Lower.h"
src/model/base/internal/Low.h:5:#include "model/base/Song.h"
src/model/base/internal/Low.h:6:#include "engine/x/Eng.h"
src/model/base/internal/Low.h:7:// #include "model/a/Fixture.h"
src/model/base/internal/Low.h:8:auto s = "#include <model/a/Fixture.h>"; // not user text: an include in a string
src/model/base/internal/Low.h:9:#include "model/basement/Side.h"
src/model/base/internal/Lower.h:1:// in base's own folder
src/model/base/Song.h:1:// in base's own folder
src/model/basement/Side.h:1:#include "model/a/Fixture.h"
src/model/a/Edit.cpp:1:#include "model/play/Engine.h" // the player's folder
src/model/a/Edit.cpp:2:#  include <model/play/internal/Session.h>
src/model/a/Edit.cpp:3:#include "../b/Recorder.h"
src/model/a/Edit.cpp:4:#include "model/b/internal/Recorder.h"
src/model/a/Edit.cpp:5:#include "model/play/Files.h"
src/model/a/Edit.cpp:6:#include "model/b/RecorderList.h"
src/model/a/Edit.cpp:7:#include "model/playlist/Rows.h"
src/model/a/Edit.cpp:8:// #include "model/play/Engine.h"
src/model/a/Edit.cpp:9:auto s = "#include <model/play/Engine.h>"; // not user text: an include in a string
src/model/a/Edit.cpp:10:JUCE_ASSERT_MESSAGE_THREAD juce::MessageManager::callAsync (f); const juce::MessageManagerLock lock; // juce::MessageManager
src/model/a/Edit.cpp:11:MessageManagers* all; auto s = "juce::MessageManager"; // not user text: a class in a string
src/model/play/Engine.h:1:#include "internal/Session.h"
src/model/play/Engine.h:2:#include "model/b/Recorder.h"
src/model/play/Engine.h:3:#include "model/a/Fixture.h"
src/model/play/Engine.h:4:JUCE_ASSERT_MESSAGE_THREAD juce::MessageManager::callAsync (f);
src/model/play/Files.h:1:#include "Engine.h"
src/model/play/Files.h:2:#include "model/b/Recorder.h"
src/model/play/internal/Session.h:1:// the player's
src/model/b/Recorder.h:1:#include "model/play/internal/Session.h"
src/model/b/internal/Recorder.h:1:// the player's
src/model/b/RecorderList.h:1:// named as the player's
src/model/playlist/Rows.h:1:// in a folder named as the player's
src/model/a/Layer.cpp:1:#include "player/x/Play.h" // what plays the song
src/player/x/Play.h:1:#include "model/a/Fixture.h"
src/player/x/Play.h:2:#include "model/a/internal/Side.h"
src/player/x/Play.h:3:#include "engine/x/Eng.h"
src/player/x/Play.h:4:#include "sandbox/x/Shm.h"
src/player/x/Play.h:5:#include "services/Fixture.cpp"
src/player/x/Play.h:6:#include "ui/x/Words.cpp"
src/player/x/Play.h:7:#include <app/MainWindow.h>
src/player/x/Play.h:8:#include "internal/Loop.h"
src/player/x/internal/Loop.h:1:#include "../Play.h"
src/player/x/Play.cpp:1:#include <juce_gui_basics/juce_gui_basics.h>
src/player/x/Play.cpp:2:#include <juce_audio_processors/juce_audio_processors.h>
src/player/x/Play.cpp:3:#include <immer/map.hpp>
src/player/x/Play.cpp:4:juce::Component* c; const juce::ValueTree& tree(); history.beginStep (name);
src/player/x/Play.cpp:5:JUCE_ASSERT_MESSAGE_THREAD juce::MessageManager::callAsync (f);
src/player/Flat.h:1:// a file outside an area's folder
src/ui/x/Shows.cpp:1:#include "player/x/Play.h"
src/ui/x/Shows.cpp:2:#include "player/x/internal/Loop.h"
src/ui/x/Views.cpp:1:auto a = juce::String (name.data(), name.size()); auto b = juce::String (info->choices[i].data());
src/ui/x/Views.cpp:2:auto c = juce::String (get (x).choices[f (y)].data(), (size_t) n); auto d = juce::String::fromUTF8 (v.data(), n);
src/ui/x/Views.cpp:3:auto e = juce::String (v); auto g = juce::String (v.data() + 1, n); auto h = toString (v); // juce::String (v.data())
src/ui/x/Views.cpp:4:const juce::String n (name.data(), name.size()); juce::String m { w.data(), w.size() }; return { info->name.data(), info->name.size() };
src/ui/x/Views.cpp:5:std::span<const int> sp { p.data(), q.size() }; auto ok = juce::String::fromUTF8 (z.data(), (int) z.size());
src/devices/Flat.h:1:// a file outside an area's folder
src/engine/x/Eng.h:1:#include "devices/x/Dsp.h"
src/engine/x/Eng.h:2:#include <tracktion_graph/tracktion_graph.h>
src/engine/x/Eng.h:3:#include "model/b/One.h"
src/engine/x/Eng.h:4:#include "devices/juce_events/juce_events.h"
src/engine/x/Eng.h:5:#include <juce_core/juce_core.h>
src/engine/x/Eng.h:6:#include "player/x/Play.h"
src/engine/x/Eng.cpp:1:#include "Eng.h"
src/engine/x/Eng.cpp:2:te::Edit* e; juce::KeyPress k; juce::AudioBuffer<float> b; // tracktion::Edit
src/engine/x/Eng.cpp:3:void stop() { stopThread (2000); stopThread (-1); stopThread(); } // stopThread (5)
src/engine/x/Eng.cpp:4:#  include <immer/vector.hpp> // immer
src/engine/x/Eng.cpp:5:const juce::ValueTree& tree();
src/engine/x/Eng.cpp:6:#include <juce_events/timers/juce_Timer.h>
src/engine/Flat.cpp:1:int y;
src/sandbox/x/Shm.h:1:#include "engine/x/Eng.h"
src/sandbox/x/Shm.h:2:#include <juce_data_structures/juce_data_structures.h>
src/sandbox/x/Shm.h:3:#include <juce_events/juce_events.h>
src/host/x/Host.cpp:1:#include "sandbox/x/Shm.h"
src/host/x/Host.cpp:2:#include "model/b/One.h"
src/host/x/Host.cpp:3:te::Engine* e; juce::Component* c;
src/host/x/Host.cpp:4:thread.killThread(); juce::ThreadPool pool; juce::ThreadPoolJob* job; auto s = "stopThread (1)";
src/host/x/Host.cpp:5:auto x = juce::parseXML (t); juce::XmlDocument d (t); // juce::parseXML
src/host/x/Host.cpp:6:auto y = juce::parseXMLIfTagMatches (t, tag); auto z = AudioProcessor::getXmlFromBinary (b, n); auto v = juce::ValueTree::fromXml (t); juce::XmlElement e (tag);
src/host/x/Host.cpp:7:#include <juce_audio_processors/juce_audio_processors.h>
src/host/x/Host.cpp:8:#include "player/x/Play.h"
src/devices/core/OutsideXml.cpp:1:return juce::parseXML (text);
src/Fixture.cpp:1:int x; te::Edit* e;
src/Fixture.cpp:2:#include <immer/box.hpp>
src/ui/Fixture.txt:1:te::NotCxx
tests/Fixture.cpp:1:#include "TestHelpers.h"
tests/Fixture.cpp:2:#include "model/b/one.h"
tests/Fixture.cpp:3:#include "model/b/One.h"
tests/Fixture.cpp:4:std::unique_ptr<te::Edit> edit; // te::Track
tests/Fixture.cpp:5:namespace tr = tracktion::engine; using namespace te; auto p = "#include <tracktion_engine/tracktion_engine.h>";
tests/Fixture.cpp:6:stopThread (timeout); waitForThreadToExit (100);
tests/Fixture.cpp:7:#include <immer/map.hpp>
tests/Fixture.cpp:8:juce::UndoManager history;
tests/Fixture.cpp:9:juce::ValueTree song;
tests/Fixture.cpp:10:auto x = juce::parseXML (t);
tests/TestHelpers.h:1:// test helpers
tools/x/Tool.cpp:1:#include "Missing.h"
tools/x/Tool.cpp:2:#include <tracktion_core/tracktion_core.h>
tools/x/Tool.cpp:3:tracktion::engine::Engine* e; auto s = "tracktion::x"; /* te::y */ char c = 't';
tools/x/Tool.cpp:4:using namespace tracktion::literals;
tools/x/Tool.cpp:5:#include <immer/map.hpp>
FIXTURE
}

# The examples' CMakeLists.txt: it lists every C/C++ example in src/ and tests/ but src/model/b/Three.cpp, plus
# src/ui/fixture.cpp (wrong case) and src/ui/Gone.cpp (no such file), and src/ui/Commented.cpp only in a comment.
fixture_cmake() {
    cat <<'CMAKE'
target_sources(fixture PRIVATE
    src/model/a/Fixture.h src/model/a/internal/Side.h src/model/Flat.h src/model/Undo.cpp
    src/model/b/One.h src/model/b/Two.h src/model/b/Two.cpp
    src/services/Fixture.cpp "src/ui/Fixture.cpp" src/ui/Fixture2.cpp src/ui/views/Fixture3.cpp
    src/app/Fixture.cpp src/app/MainWindow.h src/gallery/Fixture.cpp src/Fixture.cpp src/ui/theme/Look.cpp
    src/devices/x/Dsp.h src/devices/x/Dsp.cpp src/devices/juce_events/juce_events.h src/devices/Flat.h src/devices/core/OutsideXml.cpp
    src/engine/x/Eng.h src/engine/x/Eng.cpp src/engine/Flat.cpp src/sandbox/x/Shm.h src/host/x/Host.cpp
    src/text/Words.h src/ui/x/Words.cpp src/text/Words.cpp src/ui/x/Log1.cpp src/ui/x/Log2.cpp src/ui/x/Block.cpp src/ui/x/Block2.cpp src/ui/x/Block3.cpp src/ui/x/Block4.cpp
    src/ui/x/Views.cpp src/ui/x/Order.cpp src/ui/new/Panel.h src/ui/newer/Shelf.h src/ui/newer/Rack.h src/model/views/Rows.h
    src/model/base/internal/Low.h src/model/base/internal/Lower.h src/model/base/Song.h src/model/basement/Side.h
    src/model/a/Edit.cpp src/model/play/Engine.h src/model/play/Files.h src/model/play/internal/Session.h src/model/b/Recorder.h
    src/model/b/internal/Recorder.h src/model/b/RecorderList.h src/model/playlist/Rows.h
    src/model/a/Layer.cpp src/player/x/Play.h src/player/x/Play.cpp src/player/x/internal/Loop.h src/player/Flat.h src/ui/x/Shows.cpp
    src/ui/fixture.cpp # src/ui/Commented.cpp
    "a # inside quotes" src/ui/Gone.cpp)
target_sources(fixture_tests PRIVATE tests/Fixture.cpp tests/TestHelpers.h) # tools/ needs no listing
CMAKE
}

fixture_expectations() {
    cat <<'EXPECT'
@expect upward-includes 23
@expect layer-juce-modules 6
@expect ui-folder-order 7
@expect model-base-upward 4
@expect model-editing-to-player 7
@expect model-message-manager 3
@expect model-window-includes 4
@expect model-window-references 6
@expect model-undo-steps 4
@expect model-include-loops 4
@expect ui-internal-includes 4
@expect ui-undo-steps 3
@expect flat-files 7
@expect unresolved-includes 7
@expect cmake-sources 3
@expect tracktion 32
@expect thread-kills 5
@expect ui-design-literals 15
@expect immer-outside-model 4
@expect juce-undo 1
@expect model-juce-trees 7
@expect user-text 26
@expect utf8-views 6
@expect juce-xml-reads 5
@expect no-layer 1
@expect no-file 1
EXPECT
}

# Three commits as range_check() hands them to mode range: one that raises a budget that only goes down by its own list, with a
# reason; one that has no such list and raises two, a without a reason; and a merge with a commit that has no budget file.
fixture_commits() {
    cat <<'COMMITS'
@commit one
=one Up
=
=Architecture-Budget-Raise: down 1 -> 2: why

@commit-only-down
=down

@commit-budgets
=a 2
=down 2

@parent-budgets
=a 9
=down 1

@commit two
=two Up again
=
=Architecture-Budget-Raise: down 1 -> 2: why

@commit-only-down

@commit-budgets
=a 2
=down 2

@parent-budgets
=a 1
=down 1

@commit three
=three Merge

@commit-only-down
=down

@commit-budgets
=down 2

@parent-budgets
=down 1

@parent-budgets

COMMITS
}

# Runs the awk program in mode $1; the other arguments are more -v assignments.
run_awk() {
    run_mode=$1
    shift
    LC_ALL=C "$awk" -v mode="$run_mode" -v q="'" -v undo_functions="$undo_functions" \
        -v undo_implementation="$undo_implementation" -v juce_modules="$juce_modules" -v ui_folders="$ui_folders" \
        -v player_files="$player_files" -v not_player_files="$not_player_files" -v only_down="$only_down" \
        -v gha="$gha" "$@" "$prog"
}

# Exits with 2 if the awk program counts the examples wrong or gets the budget logic wrong. src/ui/Absent.cpp is
# listed in @files and in @absent: counted, it would add a flat file and a file CMakeLists.txt doesn't list. The examples
# stand for a merge with a commit that has no budget file.
self_test() {
    st_report=$( {
        printf '@absent\nsrc/ui/Absent.cpp\n\n@files\n'
        fixture | sed 's/:[0-9][0-9]*:.*$//'
        printf 'src/ui/Fixture2.cpp\nsrc/ui/Absent.cpp\n\n@tree\n'
        fixture
        printf 'src/ui/Fixture2.cpp:1:te::D d;\r\n'
        printf '\n@status 0\n\n@cmake\n'
        fixture_cmake | sed 's/^/=/'
        printf '\n@head-budgets HEAD\n=upward-includes 1\n\n@head-budgets MERGE_HEAD\n\n'
        fixture_commits
        fixture_expectations
    } | run_awk self-test -v undo_implementation=src/model/Undo.cpp -v undo_functions="UndoStep|SongHistory" \
        -v juce_modules="devices:juce_core,juce_dsp engine:juce_core sandbox:juce_events text:" -v ui_folders="theme x views" \
        -v player_files="play/ b/Recorder gone/Player" -v not_player_files="play/Files")
    [ $? -eq 0 ] && return 0
    printf '%s\n' "tools/check-architecture.sh: this awk ($awk) counts the built-in examples wrong:" "$st_report" >&2
    exit 2
}

# The input sections for the code in $1: the working tree (worktree), the index (index) or a commit.
code_sections() {
    # Files that git ls-files lists but the code doesn't have: in the working tree, those deleted from the disk;
    # in the index, those that git add -N only marked (git diff-files shows them as added), which git grep
    # --cached skips and git commit leaves out.
    printf '@absent\n'
    case $1 in
        worktree) git -c core.quotepath=off ls-files --deleted -- src tests tools ;;
        index) git -c core.quotepath=off diff-files --name-only --diff-filter=A -- src tests tools ;;
    esac
    printf '\n@files\n'
    case $1 in
        worktree) git -c core.quotepath=off ls-files --cached --others --exclude-standard -- src tests tools ;;
        index) git -c core.quotepath=off ls-files --cached -- src tests tools ;;
        *) git -c core.quotepath=off ls-tree -r --name-only "$1" -- src tests tools ;;
    esac
    printf '\n@tree\n'
    case $1 in
        worktree) git -c core.quotepath=off grep --no-color --no-column -F -n -I -e '' --untracked -- src tests tools ;;
        index) git -c core.quotepath=off grep --no-color --no-column -F -n -I -e '' --cached -- src tests tools ;;
        *) git -c core.quotepath=off grep --no-color --no-column -F -n -I -e '' "$1" -- src tests tools ;;
    esac
    printf '\n@status %s\n\n@cmake\n' "$?"
    case $1 in
        worktree) sed 's/^/=/' CMakeLists.txt ;;
        index) git cat-file blob :CMakeLists.txt | sed 's/^/=/' ;;
        *) git cat-file blob "$1:CMakeLists.txt" | sed 's/^/=/' ;;
    esac
    printf '\n'
}

# Whether $1 (worktree, index or a commit) has a budget file.
has_budgets() {
    case $1 in
        worktree) [ -f "$budget_file" ] ;;
        index) git cat-file -e ":$budget_file" 2>/dev/null ;;
        *) git cat-file -e "$1:$budget_file" 2>/dev/null ;;
    esac
}

# Prints the budget file of $2 (worktree, index or a commit) as section $1 with argument $3, an empty section if $2
# has none.
budget_section() {
    printf '@%s %s\n' "$1" "${3:-}"
    if has_budgets "$2"; then
        case $2 in
            worktree) sed 's/^/=/' "$budget_file" ;;
            index) git cat-file blob ":$budget_file" | sed 's/^/=/' ;;
            *) git cat-file blob "$2:$budget_file" | sed 's/^/=/' ;;
        esac
    fi
    printf '\n'
}

# The commits that the staged merge joins to HEAD: those in MERGE_HEAD when git commit finishes a merge. When
# git merge makes the commit itself, it runs the pre-merge-commit hook before it writes MERGE_HEAD, but it names
# each merged commit in a variable GITHEAD_<hash>.
merge_heads() {
    mh_file=$(git rev-parse --git-path MERGE_HEAD)
    if [ -f "$mh_file" ]; then
        cat "$mh_file"
    else
        env | sed -n 's/^GITHEAD_\([0-9a-f][0-9a-f]*\)=.*/\1/p'
    fi
}

# Counts the code in $1 (worktree or index) and reports in mode $2 (check, update or staged), comparing with
# the commit $3 (none if empty), shown as $4. Returns the exit code.
check_code() {
    cc_source=$1 cc_mode=$2 cc_base=$3 cc_name=$4
    if ! has_budgets "$cc_source"; then
        if [ "$cc_source" = index ]; then
            echo "tools/check-architecture.sh: $budget_file isn't staged, so there are no budgets to check." >&2
        else
            echo "tools/check-architecture.sh: there is no $budget_file, so there are no budgets to check." >&2
        fi
        return 2
    fi
    cc_counts=$(code_sections "$cc_source" | run_awk count) || {
        printf '%s\n' "$cc_counts" >&2
        return 2
    }
    cc_have=1 cc_base_counts=
    [ -n "$cc_base" ] && cc_have=0
    rm -f "$budget_file.new"
    while :; do
        cc_report=$( {
            budget_section budgets "$cc_source"
            [ -z "$head" ] || budget_section head-budgets "$head" HEAD
            for cc_merge in $(merge_heads); do
                budget_section head-budgets "$cc_merge" MERGE_HEAD
            done
            [ -z "$cc_base" ] || budget_section base-budgets "$cc_base" "$cc_name"
            printf '@counts\n%s\n\n' "$cc_counts"
            [ -z "$cc_base_counts" ] || printf '@base-counts\n%s\n\n' "$cc_base_counts"
        } | run_awk "$cc_mode" -v havebase="$cc_have" -v rev="$cc_name" -v newfile="$budget_file.new")
        cc_status=$?
        [ $cc_status -eq 4 ] || break
        cc_base_counts=$(code_sections "$cc_base" | run_awk count -v prefix="$cc_base") || {
            printf '%s\n' "$cc_base_counts" >&2
            return 2
        }
        cc_have=1
    done
    if [ $cc_status -eq 2 ]; then
        rm -f "$budget_file.new"
        printf '%s\n' "$cc_report" >&2
        return 2
    fi
    if [ -f "$budget_file.new" ]; then
        mv -f "$budget_file.new" "$budget_file" || return 2
    fi
    [ -z "$cc_report" ] || printf '%s\n' "$cc_report"
    # Files that git add -N only marked are on the disk but not in the commit, which can puzzle: name them.
    if [ "$cc_mode" = staged ] && [ $cc_status -eq 1 ]; then
        cc_marked=$(git -c core.quotepath=off diff-files --name-only --diff-filter=A -- src tests tools | sed 's/^/    /')
        [ -z "$cc_marked" ] || printf '\n%s\n%s\n' \
            "These files are only marked with git add -N, so this commit leaves them out; git add stages them:" "$cc_marked"
    fi
    return $cc_status
}

# Mode --list: every match of rule $1 in the working tree.
list_rule() {
    lr_report=$(code_sections worktree | run_awk list -v listing="$1") || {
        printf '%s\n' "$lr_report" >&2
        return 2
    }
    printf '%s\n' "$lr_report"
}

# Mode --count: how many matches each rule has in the code of the commit $1.
count_commit() {
    cn_counts=$(code_sections "$1" | run_awk count -v prefix="$1") || {
        printf '%s\n' "$cn_counts" >&2
        return 2
    }
    printf '%s\n' "$cn_counts" | sed -n 's/^total //p'
}

# Prints what the merge $1 holds of each rule as a section for mode range, counted by the merge's own check script: its
# budgets were set by the rules and the lists of that one.
merge_counts() {
    mc_script=$(mktemp) || return 2
    printf '@merge-counts %s\n' "$1"
    git cat-file blob "$1:tools/check-architecture.sh" >"$mc_script" && sh "$mc_script" --count "$1"
    mc_status=$?
    rm -f "$mc_script"
    printf '\n'
    return $mc_status
}

# Prints the setting only_down of the check script on its input, as a line of a section: nothing for a script without it.
own_only_down() { sed -n "s/^only_down='\(.*\)'\$/=\1/p"; }

# Mode --range: every commit of "git rev-list $1" whose budget is above all its parents' must say why, and none may
# raise one that only goes down. Only commits that change the budget file can raise it, so only those are read.
range_check() {
    if [ "$(own_only_down <tools/check-architecture.sh)" != "=$only_down" ]; then
        echo "tools/check-architecture.sh: --range can't read only_down here: it has to be on one line, in single quotes." >&2
        return 2
    fi
    set -f
    rc_commits=$(git rev-list --reverse --full-history $1 -- "$budget_file") || {
        set +f
        echo "tools/check-architecture.sh: git rev-list couldn't list the commits of \"$1\"." >&2
        return 2
    }
    set +f
    rc_have=0 rc_counts=
    while :; do
        rc_report=$( {
            [ -z "$rc_counts" ] || printf '%s\n\n' "$rc_counts"
            for rc_commit in $rc_commits; do
                printf '@commit %s\n' "$rc_commit"
                git log -1 --format='%h %s%n%B' "$rc_commit" | sed 's/^/=/'
                printf '\n@commit-only-down\n'
                git cat-file blob "$rc_commit:tools/check-architecture.sh" 2>/dev/null | own_only_down
                printf '\n'
                budget_section commit-budgets "$rc_commit"
                for rc_parent in $(git log -1 --format=%P "$rc_commit"); do
                    budget_section parent-budgets "$rc_parent"
                done
            done
        } | run_awk range -v havecounts="$rc_have")
        rc_status=$?
        [ $rc_status -eq 4 ] || break
        # The report names merges whose code has to be counted first.
        rc_counts=$(for rc_merge in $rc_report; do merge_counts "$rc_merge" || exit 2; done) || {
            echo "tools/check-architecture.sh: the code of a merge in \"$1\" couldn't be counted." >&2
            return 2
        }
        rc_have=1
    done
    if [ $rc_status -eq 2 ]; then
        printf '%s\n' "$rc_report" >&2
        return 2
    fi
    printf '%s\n' "$rc_report"
    return $rc_status
}

# Mode --ci: the check compared with where this run's changes start, then the raises since then.
ci() {
    ci_base= ci_why= ci_first=yes
    set -f
    for ci_candidate in ${PHAZITE_CI_BASES:-}; do
        ci_label="the commit before this push"
        if [ $ci_first = yes ]; then
            case ${GITHUB_EVENT_NAME:-} in
                pull_request*) ci_label="the pull request's base" ;;
            esac
        fi
        ci_first=no
        if git cat-file -e "$ci_candidate^{commit}" 2>/dev/null &&
            git merge-base --is-ancestor "$ci_candidate" HEAD 2>/dev/null; then
            ci_base=$(git rev-parse "$ci_candidate^{commit}") ci_why=$ci_label
            break
        fi
    done
    set +f
    if [ -z "$ci_base" ]; then
        ci_main=$(git merge-base HEAD origin/main 2>/dev/null)
        if [ -n "$ci_main" ] && [ "$ci_main" != "$(git rev-parse HEAD)" ]; then
            ci_base=$ci_main ci_why="where this branch left main"
        elif ci_main=$(git rev-parse -q --verify 'HEAD^' 2>/dev/null); then
            ci_base=$ci_main ci_why="the commit before HEAD"
        fi
    fi
    if [ -z "$ci_base" ]; then
        echo "There is no commit to compare with: HEAD is the first commit."
        echo
        check_code worktree check '' ''
        return $?
    fi
    ci_short=$(git rev-parse --short "$ci_base")
    echo "Compared with $ci_short ($ci_why)."
    echo
    check_code worktree check "$ci_base" "$ci_short"
    ci_check=$?
    echo
    range_check "$ci_base..HEAD"
    ci_range=$?
    if [ $ci_check -eq 2 ] || [ $ci_range -eq 2 ]; then return 2; fi
    [ $ci_check -eq 0 ] || return 1
    return $ci_range
}

if [ "$mode" = help ]; then
    sed -n -e '1d' -e '/^#/!q' -e 's/^# \{0,1\}//p' tools/check-architecture.sh
    exit 0
fi

# Nothing that the counts or the budgets depend on is staged.
if [ "$mode" = staged ] &&
    git diff --cached --quiet -- src tests tools CMakeLists.txt tools/check-architecture.sh "$budget_file"; then
    exit 0
fi

if ! command -v "$awk" >/dev/null 2>&1; then
    echo "tools/check-architecture.sh: there is no $awk to run (set AWK to a POSIX awk)." >&2
    exit 2
fi
prog=$(awk_program)
self_test

head=$(git rev-parse -q --verify 'HEAD^{commit}')
case $mode in
    self-test) echo "The self-test passed: $awk counts the built-in examples as expected." ;;
    check)
        if [ -z "$base" ]; then
            check_code worktree check "$head" HEAD
        elif base_commit=$(git rev-parse -q --verify "$base^{commit}"); then
            check_code worktree check "$base_commit" "$base"
        else
            echo "tools/check-architecture.sh: $base isn't a commit." >&2
            exit 2
        fi ;;
    update) check_code worktree update "$head" HEAD ;;
    staged) check_code index staged "$head" HEAD ;;
    list) list_rule "$rule" ;;
    count)
        if commit=$(git rev-parse -q --verify "$rev^{commit}"); then
            count_commit "$commit"
        else
            echo "tools/check-architecture.sh: $rev isn't a commit." >&2
            exit 2
        fi ;;
    range) range_check "$range" ;;
    ci) ci ;;
esac

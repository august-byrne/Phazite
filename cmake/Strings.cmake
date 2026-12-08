# SPDX-License-Identifier: AGPL-3.0-or-later
# Phazite's strings table, from the files a writer edits (resources/strings/en/<area>.json, i18next's JSON format, version
# 4: resources/strings/README.md) into the C++ header of each area that the code shows its text from. The build runs it for
# an area whenever its file or this script changes:
#
#   cmake -DAREA=<area> -DINPUT=<the area's .json> -DOUTPUT=<header> -P cmake/Strings.cmake
#
# The area's name is the file's ("devices-delay"), and its words are the namespaces of its header's texts:
# phazite::text::devices::delay. In the file, a key is a C++ name in camelCase (a small letter, then letters and digits);
# an object is a group of texts, a namespace in C++; a string is a text. A text is a Text (src/text/Text.h), unless it has
# parts put in ({{name}}): then it is a function of them, a Part each, in the order the text first names them, returning a
# Built (and its pattern a Text, <key>_text). Two texts whose keys end in _one and _other are the forms of a plural: a
# function of a Count first, then of the other parts, which picks the form (and each form a Text, <key>_one and
# <key>_other). A key that ends in _note holds the note for whoever writes or translates the text, group or plural of that
# key, which the header writes as a comment above it.
#
# It refuses, failing the build with the file, the key and why: a file that isn't JSON (with a comment, or a comma after a
# last member); a key twice in one object; a key that is no C++ name (or is one of C++'s words, or a name the system's
# headers take for a macro); two keys that make one name; a value that is neither a text nor a group; an empty text; a
# text with a control character (a line break, a tab); a {{ that doesn't open a part named as a key is, or i18next's
# other forms ($t(), a format after a comma); a part named as a text around it; a plural with one form missing, or with a
# part in its one form that its other form lacks (the one form may leave out any part, as English's one says one thing
# without its number: "Delete Note", "its header"); and a note without its text. The header is written only when it
# changes, so that a change to the file that changes nothing compiles nothing again.

cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED AREA OR NOT DEFINED INPUT OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "Run as: cmake -DAREA=<area> -DINPUT=<the area's .json> -DOUTPUT=<header> -P Strings.cmake")
endif()

# --- Refusals ---

function(_text_fail key reason)
    if(key STREQUAL "")
        message(FATAL_ERROR "Phazite's strings: ${INPUT}: ${reason}")
    else()
        message(FATAL_ERROR "Phazite's strings: ${INPUT}: ${key}: ${reason}")
    endif()
endfunction()

# C++'s words, and the names the system's headers take for macros (Windows' near, far, small and interface; glibc's major
# and minor; C's assert and the streams), which a name in a header can't be.
set(_text_reserved
    alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t char16_t char32_t class compl
    concept const consteval constexpr constinit const_cast continue co_await co_return co_yield decltype default delete
    do double dynamic_cast else enum explicit export extern false float for friend goto if inline int long mutable
    namespace new noexcept not not_eq nullptr operator or or_eq private protected public register reinterpret_cast
    requires return short signed sizeof static static_assert static_cast struct switch template this thread_local throw
    true try typedef typeid typename union unsigned using virtual void volatile wchar_t while xor xor_eq
    assert errno far hyper interface linux major makedev max min minor near offsetof pascal small stderr stdin stdout unix)

# Whether a name is one a key may have: a small letter, then letters and digits, and not one of the words above.
function(_text_check_name key name what)
    if(NOT name MATCHES "^[a-z][A-Za-z0-9]*$")
        _text_fail("${key}" "${what} \"${name}\" isn't a C++ name in camelCase: a small letter first, then letters and digits.")
    endif()

    if(name IN_LIST _text_reserved)
        _text_fail("${key}" "${what} \"${name}\" is one of C++'s words or a system header's macro, which a name can't be.")
    endif()
endfunction()

# --- The file as JSON: what string(JSON) lets pass, which i18next's tools don't ---

# A comment, a comma after a last member and a key twice in one object, read from the file's tokens (its strings and its
# punctuation), as CMake's reader takes the first two and keeps the last of a key given twice.
function(_text_check_syntax json)
    # [, ] and ; mean something to CMake's lists: out of the way first, as characters a JSON file can't hold bare.
    string(ASCII 1 _open)
    string(ASCII 2 _close)
    string(ASCII 3 _semicolon)
    string(REPLACE ";" "${_semicolon}" json "${json}")
    string(REPLACE "[" "${_open}" json "${json}")
    string(REPLACE "]" "${_close}" json "${json}")
    string(REGEX MATCHALL "\"([^\"\\\\]|\\\\.)*\"|[{}:,${_open}${_close}]|/[/*]" _tokens "${json}")

    set(_depth 0)
    set(_previous "")
    set(_path "")

    foreach(_token IN LISTS _tokens)
        if(_token MATCHES "^/")
            _text_fail("" "it has a comment, which JSON doesn't allow: put a note under the key with _note at its end.")
        elseif(_token STREQUAL "{" OR _token STREQUAL "${_open}")
            math(EXPR _depth "${_depth} + 1")
            set(_keys_${_depth} "")
            list(APPEND _path "${_previousKey}")
        elseif(_token STREQUAL "}" OR _token STREQUAL "${_close}")
            if(_previous STREQUAL ",")
                list(JOIN _path "." _where)
                string(REGEX REPLACE "^\\.+" "" _where "${_where}")
                _text_fail("${_where}" "a comma after its last member, which JSON doesn't allow.")
            endif()

            math(EXPR _depth "${_depth} - 1")
            list(POP_BACK _path)
        elseif(_token STREQUAL ":")
            string(REGEX REPLACE "^\"(.*)\"$" "\\1" _key "${_previous}")

            if("${_key}" IN_LIST _keys_${_depth})
                list(APPEND _path "${_key}")
                list(JOIN _path "." _where)
                string(REGEX REPLACE "^\\.+" "" _where "${_where}")
                _text_fail("${_where}" "this key is there twice in its group.")
            endif()

            list(APPEND _keys_${_depth} "${_key}")
            set(_previousKey "${_key}")
        endif()

        set(_previous "${_token}")
    endforeach()
endfunction()

# --- Texts ---

# A text as a C++ string literal's insides: a backslash and a double quote escaped, and each byte of a character beyond
# ASCII as an octal escape, so that the compiler reads the same UTF-8 whatever code page it reads its files in.
function(_text_literal text out)
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\\\"" text "${text}")

    if(NOT text MATCHES "[^ -~]")
        set(${out} "${text}" PARENT_SCOPE)
        return()
    endif()

    string(HEX "${text}" hex)
    string(LENGTH "${hex}" length)
    set(literal "")
    set(at 0)

    while(at LESS length)
        string(SUBSTRING "${hex}" ${at} 2 digits)
        math(EXPR byte "0x${digits}")

        if(byte LESS 128)
            string(ASCII ${byte} character)
            string(APPEND literal "${character}")
        else()
            math(EXPR high "${byte} / 64")
            math(EXPR middle "(${byte} / 8) % 8")
            math(EXPR low "${byte} % 8")
            string(APPEND literal "\\${high}${middle}${low}")
        endif()

        math(EXPR at "${at} + 2")
    endwhile()

    set(${out} "${literal}" PARENT_SCOPE)
endfunction()

# A text as a comment's line: a backslash, which would join the next line to the comment at the line's end, spelled out.
function(_text_comment text out)
    string(REPLACE "\\" "(backslash)" text "${text}")
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

# The control characters (1 to 31, and 127), as a regular expression's bracket holds them.
set(_text_control "")

foreach(_code RANGE 1 31)
    string(ASCII ${_code} _character)
    string(APPEND _text_control "${_character}")
endforeach()

string(ASCII 127 _character)
string(APPEND _text_control "${_character}")

# The checks of a text (or a note), and the names of its parts in the order it first gives them.
function(_text_check_text key text out)
    if(text STREQUAL "")
        _text_fail("${key}" "an empty text: give it words, or take the key away.")
    endif()

    if(text MATCHES "[${_text_control}]")
        _text_fail("${key}" "a control character (a line break, a tab...) in the text: make two texts, or say it in words.")
    endif()

    if(text MATCHES "\\$t\\(")
        _text_fail("${key}" "$t(), i18next's text inside a text, which Phazite doesn't read: give the words, or a part.")
    endif()

    if(text MATCHES "{{[^{}]*,[^{}]*}}")
        _text_fail("${key}" "a part with a format after a comma, which Phazite doesn't read: the code makes a number text first.")
    endif()

    if(text MATCHES "{{[^{}]*[^A-Za-z0-9{}][^{}]*}}")
        _text_fail("${key}" "a part's name is a C++ name in camelCase, written {{name}} with nothing else between the braces.")
    endif()

    string(REGEX MATCHALL "{{[A-Za-z0-9]*}}" _found "${text}")
    string(REGEX REPLACE "{{[A-Za-z0-9]*}}" "" _rest "${text}")

    if(_rest MATCHES "{{|}}")
        _text_fail("${key}" "a {{ or a }} that isn't a part's: a part is written {{name}}.")
    endif()

    set(_parts "")

    foreach(_part IN LISTS _found)
        string(REGEX REPLACE "^{{(.*)}}$" "\\1" _name "${_part}")
        _text_check_name("${key}" "${_name}" "the part")

        if(NOT "${_name}" IN_LIST _parts)
            list(APPEND _parts "${_name}")
        endif()
    endforeach()

    set(${out} "${_parts}" PARENT_SCOPE)
endfunction()

# --- The header ---

set_property(GLOBAL PROPERTY _text_body "")
set_property(GLOBAL PROPERTY _text_count 0)

function(_text_emit line)
    set_property(GLOBAL APPEND_STRING PROPERTY _text_body "${line}\n")
endfunction()

# A Text's line for a text, with the next number of the area.
function(_text_constant name text)
    get_property(number GLOBAL PROPERTY _text_count)
    math(EXPR next "${number} + 1")
    set_property(GLOBAL PROPERTY _text_count ${next})
    string(LENGTH "${text}" bytes)
    _text_literal("${text}" literal)
    _text_emit("inline constexpr ::phazite::text::Text ${name} { \"${literal}\", ${bytes}, &area_, ${number} };")
endfunction()

function(_text_note notes base)
    if(DEFINED ${notes}_${base})
        _text_comment("${${notes}_${base}}" comment)
        _text_emit("// ${comment}")
    endif()
endfunction()

# One object of the file, its texts and its groups, at the key path given ("" at the top); outer is the texts of the objects
# around it, whose names its parts can't take.
function(_text_object json path outer)
    string(JSON count LENGTH "${json}")
    set(prefix "")

    if(NOT path STREQUAL "")
        set(prefix "${path}.")
    endif()

    set(texts "")
    set(groups "")
    set(plurals "")
    set(notes "")
    set(members "")

    if(count GREATER 0)
        math(EXPR last "${count} - 1")

        foreach(i RANGE ${last})
            string(JSON key MEMBER "${json}" ${i})
            string(JSON kind TYPE "${json}" "${key}")
            set(where "${prefix}${key}")

            if(key MATCHES "^([^_]*)_(one|other|note)$")
                set(base "${CMAKE_MATCH_1}")
                set(suffix "${CMAKE_MATCH_2}")
            else()
                set(base "${key}")
                set(suffix "")
            endif()

            if(key MATCHES "_" AND suffix STREQUAL "")
                _text_fail("${where}" "a key is a C++ name in camelCase, with _one, _other or _note at its end alone.")
            endif()

            _text_check_name("${where}" "${base}" "the key")

            if(suffix STREQUAL "note")
                if(NOT kind STREQUAL "STRING")
                    _text_fail("${where}" "a note is a text.")
                endif()

                string(JSON note GET "${json}" "${key}")
                _text_check_text("${where}" "${note}" ignored)
                set(note_${base} "${note}")
                list(APPEND notes "${base}")
                continue()
            endif()

            if(kind STREQUAL "OBJECT")
                if(NOT suffix STREQUAL "")
                    _text_fail("${where}" "a plural's form is a text, not a group.")
                endif()

                list(APPEND groups "${base}")
            elseif(kind STREQUAL "STRING")
                if(suffix STREQUAL "")
                    list(APPEND texts "${base}")
                else()
                    list(APPEND plural_${base} "${suffix}")

                    if(NOT "${base}" IN_LIST plurals)
                        list(APPEND plurals "${base}")
                    endif()
                endif()
            else()
                _text_fail("${where}" "a value is a text (a string) or a group of texts (an object), not a ${kind}.")
            endif()

            list(APPEND members "${key}")
        endforeach()
    endif()

    # Names: each once, whether it is a text, a group or a plural.
    set(names ${texts} ${groups} ${plurals})
    set(seen "")

    foreach(name IN LISTS names)
        if("${name}" IN_LIST seen)
            _text_fail("${prefix}${name}" "two keys make this one name in C++ (a text, a group or a plural's forms): give one another key.")
        endif()

        list(APPEND seen "${name}")
    endforeach()

    foreach(base IN LISTS plurals)
        if(NOT "one" IN_LIST plural_${base})
            _text_fail("${prefix}${base}_one" "the plural ${prefix}${base} has its _other form but not its _one.")
        endif()

        if(NOT "other" IN_LIST plural_${base})
            _text_fail("${prefix}${base}_other" "the plural ${prefix}${base} has its _one form but not its _other.")
        endif()
    endforeach()

    foreach(base IN LISTS notes)
        if(NOT "${base}" IN_LIST names)
            _text_fail("${prefix}${base}_note" "a note without its text: no ${prefix}${base} beside it.")
        endif()
    endforeach()

    # The texts whose names a part here can't take: these and those around.
    set(around ${outer} ${texts})

    foreach(key IN LISTS members)
        set(where "${prefix}${key}")

        if(key MATCHES "^([^_]*)_(one|other)$")
            set(base "${CMAKE_MATCH_1}")
            set(form "${CMAKE_MATCH_2}")
            string(JSON text GET "${json}" "${key}")
            _text_check_text("${where}" "${text}" parts)
            set(parts_${base}_${form} "${parts}")

            if(NOT DEFINED started_${base})
                _text_note(note "${base}")
            endif()

            _text_comment("${text}" comment)
            _text_emit("// ${comment}")
            _text_constant("${key}" "${text}")

            # The plural's function, once both forms are written, with its parts in the order its other form names them.
            if(DEFINED started_${base})
                set(one "${parts_${base}_one}")
                set(other "${parts_${base}_other}")

                # Every part of the one form is in the other, whose parts the function takes; the one form may leave any out,
                # as English's says one thing without its number ("Delete Note") or the count of those shown ("its header").
                foreach(name IN LISTS one)
                    if(NOT name STREQUAL "count" AND NOT "${name}" IN_LIST other)
                        _text_fail("${prefix}${base}" "{{${name}}} is in one of the plural's forms but not in the other.")
                    endif()
                endforeach()

                # Its function takes the count as count, which would hide a text of that name around it.
                if("count" IN_LIST around)
                    _text_fail("${prefix}${base}" "the text count is in the plural's group or around it, where its function's count would hide it in C++: give the text another key.")
                endif()

                set(parameters "::phazite::text::Count count")
                set(named "{ \"count\", count }")

                foreach(name IN LISTS other)
                    if(name STREQUAL "count")
                        continue()
                    endif()

                    if("${name}" IN_LIST around)
                        _text_fail("${prefix}${base}" "the part {{${name}}} is named as a text in its group or around it, which it would hide in C++: name it otherwise.")
                    endif()

                    string(APPEND parameters ", ::phazite::text::Part ${name}")
                    string(APPEND named ", { \"${name}\", ${name} }")
                endforeach()

                _text_emit("inline ::phazite::text::Built ${base} (${parameters})")
                _text_emit("{")
                _text_emit("    return ::phazite::text::fill (::phazite::text::getPluralForm (count) == ::phazite::text::PluralForm::one ? ${base}_one : ${base}_other,")
                _text_emit("                                  { ${named} });")
                _text_emit("}")
                _text_emit("")
            else()
                set(started_${base} 1)
            endif()

            continue()
        endif()

        string(JSON kind TYPE "${json}" "${key}")

        if(kind STREQUAL "OBJECT")
            string(JSON group GET "${json}" "${key}")
            _text_note(note "${key}")
            _text_emit("namespace ${key}")
            _text_emit("{")
            _text_object("${group}" "${where}" "${around}")
            _text_emit("} // namespace ${key}")
            _text_emit("")
            continue()
        endif()

        string(JSON text GET "${json}" "${key}")
        _text_check_text("${where}" "${text}" parts)
        _text_comment("${text}" comment)
        _text_note(note "${key}")
        _text_emit("// ${comment}")

        if(parts STREQUAL "")
            _text_constant("${key}" "${text}")
            _text_emit("")
            continue()
        endif()

        _text_constant("${key}_text" "${text}")
        set(parameters "")
        set(named "")

        foreach(name IN LISTS parts)
            if("${name}" IN_LIST around)
                _text_fail("${where}" "the part {{${name}}} is named as a text in its group or around it, which it would hide in C++: name it otherwise.")
            endif()

            if(NOT parameters STREQUAL "")
                string(APPEND parameters ", ")
                string(APPEND named ", ")
            endif()

            string(APPEND parameters "::phazite::text::Part ${name}")
            string(APPEND named "{ \"${name}\", ${name} }")
        endforeach()

        _text_emit("inline ::phazite::text::Built ${key} (${parameters})")
        _text_emit("{")
        _text_emit("    return ::phazite::text::fill (${key}_text, { ${named} });")
        _text_emit("}")
        _text_emit("")
    endforeach()
endfunction()

# --- The area ---

if(NOT AREA MATCHES "^[a-z][a-z0-9]*(-[a-z][a-z0-9]*)*$")
    _text_fail("" "the area's name, \"${AREA}\", is words of small letters and digits joined by hyphens: it names the file and the namespaces.")
endif()

string(REPLACE "-" ";" _text_words "${AREA}")

foreach(_word IN LISTS _text_words)
    _text_check_name("" "${_word}" "the area's word")
endforeach()

string(REPLACE "-" "::" _text_namespace "${AREA}")

file(READ "${INPUT}" _text_json) # a UTF-8 byte order mark first, which some editors write, string(JSON) passes over
string(JSON _text_kind ERROR_VARIABLE _text_error TYPE "${_text_json}")

if(NOT _text_error STREQUAL "NOTFOUND")
    _text_fail("" "it isn't JSON: ${_text_error}")
endif()

if(NOT _text_kind STREQUAL "OBJECT")
    _text_fail("" "a strings file is a JSON object of texts and groups of texts.")
endif()

_text_check_syntax("${_text_json}")
_text_object("${_text_json}" "" "")

get_property(_text_body GLOBAL PROPERTY _text_body)
get_property(_text_count GLOBAL PROPERTY _text_count)
get_filename_component(_text_file "${INPUT}" NAME)

set(_text_header "// Made by cmake/Strings.cmake from ${_text_file} as Phazite builds: edit that file, not this one\n")
string(APPEND _text_header "// (resources/strings/README.md).\n")
string(APPEND _text_header "#pragma once\n\n#include \"text/Text.h\"\n\n")
string(APPEND _text_header "namespace phazite::text::${_text_namespace}\n{\n")
string(APPEND _text_header "inline constexpr ::phazite::text::Area area_ { \"${AREA}\", ${_text_count} };\n\n")
string(APPEND _text_header "${_text_body}")
string(APPEND _text_header "} // namespace phazite::text::${_text_namespace}\n")

if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" _text_previous)

    if(_text_previous STREQUAL _text_header)
        return()
    endif()
endif()

file(WRITE "${OUTPUT}" "${_text_header}")

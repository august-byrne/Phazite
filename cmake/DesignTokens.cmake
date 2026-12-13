# SPDX-License-Identifier: AGPL-3.0-or-later
# Phazite's design tokens, from the files a designer edits (resources/design/*.tokens.json, in the Design Tokens Community
# Group's format 2025.10: resources/design/README.md) into the C++ header the window reads them from
# (src/ui/theme/DesignTokens.h includes it). The build runs it whenever a token file or this script changes:
#
#   cmake -DTOKENS_DIR=<resources/design> -DOUTPUT=<header> -P cmake/DesignTokens.cmake
#
# base.tokens.json holds what no theme changes: each top-level group becomes a namespace of ui (TextSize, Shell...), each
# token in it an inline constexpr of the C++ type its $extensions' phazite.cpp names (int, float or double; a colour is a
# juce::uint32, 0xAARRGGBB), each top-level token one of ui itself; a group marked { "phazite": { "array": true } } becomes
# an array, its tokens named 0, 1, 2... in order. The theme files (dark, light, high-contrast, porcelain-dark, porcelain-light,
# slate-dark and slate-light .tokens.json, in ui::ThemeName's order) hold each theme's colours under the same names: palette
# (ui::Palette's fields), family (devices::DeviceFamily's), change (ui::ChangeKind's) and track (phazite::TrackColourKey's,
# by their words), written as tables of the seven themes' values. An alias ("{Space.s}") takes the value of the token it
# names, in its file.
#
# It refuses, failing the build with the file, the token and why: a file that isn't JSON; a token without a type or of a
# type Phazite doesn't read; a colour that isn't one (not sRGB, not three components from 0 to 1, an alpha beyond 0 to 1, a
# hex that isn't the components' colour); a dimension not in px, a duration not in the unit its C++ name holds (ms or s,
# which $extensions' phazite.unit says); a C++ type that isn't int, float or double, or a value it can't hold (a fraction
# as an int); a name C++ can't use (a keyword, or one it keeps for itself); an alias that names nothing, names a token of
# another type or unit, or goes round; and a colour one theme has and another lacks. The header is written only when it
# changes, so that a change to the files that changes nothing compiles nothing again.

cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED TOKENS_DIR OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "Run as: cmake -DTOKENS_DIR=<folder of the token files> -DOUTPUT=<header> -P DesignTokens.cmake")
endif()

set(_themeFiles dark light high-contrast porcelain-dark porcelain-light slate-dark slate-light) # in ui::ThemeName's order
set(_themeGroups palette family change track)

# --- Refusals ---

function(_tokens_fail file path reason)
    if(path STREQUAL "")
        message(FATAL_ERROR "Phazite's design tokens: ${file}: ${reason}")
    else()
        message(FATAL_ERROR "Phazite's design tokens: ${file}: ${path}: ${reason}")
    endif()
endfunction()

# --- Numbers ---

# The shortest decimal of at most 15 significant digits that is the number CMake gives (it writes a JSON number with 17:
# 0.85 as 0.84999999999999998), without an exponent: what the file says, as C++ is given it.
function(_tokens_number text out)
    if(NOT text MATCHES "^(-?)([0-9]+)(\\.([0-9]+))?([eE]([-+]?[0-9]+))?$")
        set(${out} "" PARENT_SCOPE)
        return()
    endif()

    set(sign "${CMAKE_MATCH_1}")
    set(whole "${CMAKE_MATCH_2}")
    set(fraction "${CMAKE_MATCH_4}")
    set(exponent "${CMAKE_MATCH_6}")

    if(exponent STREQUAL "")
        set(exponent 0)
    endif()

    string(REGEX REPLACE "^\\+" "" exponent "${exponent}")
    set(digits "${whole}${fraction}")
    string(LENGTH "${whole}" point)
    math(EXPR point "${point} + ${exponent}")

    # Leading zeros off: the point moves with them.
    # ("^0+", not "^0*": the CMake of CI's Linux runners refuses a pattern that matches nothing, as "^0*" does where no
    # zero leads; with no match the variable is left empty.)
    string(REGEX MATCH "^0+" zeros "${digits}")
    string(LENGTH "${zeros}" zeroCount)
    string(LENGTH "${digits}" length)

    if(zeroCount EQUAL length)
        set(${out} "0" PARENT_SCOPE)
        return()
    endif()

    string(SUBSTRING "${digits}" ${zeroCount} -1 digits)
    math(EXPR point "${point} - ${zeroCount}")
    string(LENGTH "${digits}" length)

    if(length GREATER 15)
        string(SUBSTRING "${digits}" 0 15 head)
        string(SUBSTRING "${digits}" 15 1 next)

        if(next GREATER_EQUAL 5)
            math(EXPR head "${head} + 1")
            string(LENGTH "${head}" headLength)

            if(headLength GREATER 15)
                math(EXPR point "${point} + 1")
            endif()
        endif()

        set(digits "${head}")
    endif()

    string(REGEX REPLACE "0+$" "" digits "${digits}")
    string(LENGTH "${digits}" length)

    if(point LESS -30 OR point GREATER 30)
        set(${out} "" PARENT_SCOPE)
        return()
    endif()

    if(point LESS_EQUAL 0)
        math(EXPR pad "0 - ${point}")
        string(REPEAT "0" ${pad} zeros)
        set(result "0.${zeros}${digits}")
    elseif(point GREATER_EQUAL length)
        math(EXPR pad "${point} - ${length}")
        string(REPEAT "0" ${pad} zeros)
        set(result "${digits}${zeros}")
    else()
        string(SUBSTRING "${digits}" 0 ${point} before)
        string(SUBSTRING "${digits}" ${point} -1 after)
        set(result "${before}.${after}")
    endif()

    set(${out} "${sign}${result}" PARENT_SCOPE)
endfunction()

# A number from 0 to 1 (a colour's component or alpha), as a byte from 0 to 255, rounded; empty if it is out of that range.
function(_tokens_byte number out)
    if(NOT number MATCHES "^(0|1)(\\.([0-9]+))?$")
        set(${out} "" PARENT_SCOPE)
        return()
    endif()

    set(whole "${CMAKE_MATCH_1}")
    set(fraction "${CMAKE_MATCH_3}000000000")
    string(SUBSTRING "${fraction}" 0 9 fraction)
    math(EXPR fraction "1${fraction} - 1000000000") # its leading zeros off

    if(whole EQUAL 1 AND NOT fraction EQUAL 0)
        set(${out} "" PARENT_SCOPE)
        return()
    endif()

    math(EXPR byte "(${whole} * 1000000000 + ${fraction}) * 255 + 500000000")
    math(EXPR byte "${byte} / 1000000000")
    set(${out} "${byte}" PARENT_SCOPE)
endfunction()

function(_tokens_hex2 byte out)
    set(hexDigits "0123456789abcdef")
    math(EXPR high "${byte} / 16")
    math(EXPR low "${byte} % 16")
    string(SUBSTRING "${hexDigits}" ${high} 1 h)
    string(SUBSTRING "${hexDigits}" ${low} 1 l)
    set(${out} "${h}${l}" PARENT_SCOPE)
endfunction()

# A colour token's $value (its JSON), as juce::Colour takes it: 0xAARRGGBB.
function(_tokens_colour file path json out)
    string(JSON kind ERROR_VARIABLE error TYPE "${json}")

    if(NOT kind STREQUAL "OBJECT")
        _tokens_fail("${file}" "${path}" "a colour's $value is an object: { \"colorSpace\": \"srgb\", \"components\": [r, g, b], \"alpha\": a, \"hex\": \"#rrggbb\" }.")
    endif()

    string(JSON space ERROR_VARIABLE error GET "${json}" colorSpace)

    if(NOT error STREQUAL "NOTFOUND" OR NOT space STREQUAL "srgb")
        _tokens_fail("${file}" "${path}" "a colour's colorSpace is \"srgb\": Phazite's colours are sRGB.")
    endif()

    string(JSON count ERROR_VARIABLE error LENGTH "${json}" components)
    string(JSON kind ERROR_VARIABLE kindError TYPE "${json}" components)

    if(NOT error STREQUAL "NOTFOUND" OR NOT kind STREQUAL "ARRAY" OR NOT count EQUAL 3)
        _tokens_fail("${file}" "${path}" "a colour's components are three numbers from 0 to 1: red, green and blue.")
    endif()

    set(colour "")

    foreach(index RANGE 2)
        string(JSON kind TYPE "${json}" components ${index})
        string(JSON component GET "${json}" components ${index})
        _tokens_number("${component}" component)
        _tokens_byte("${component}" byte)

        if(NOT kind STREQUAL "NUMBER" OR byte STREQUAL "")
            _tokens_fail("${file}" "${path}" "a colour's components are three numbers from 0 to 1: red, green and blue.")
        endif()

        _tokens_hex2(${byte} byte)
        string(APPEND colour "${byte}")
    endforeach()

    set(alpha "ff")
    string(JSON kind ERROR_VARIABLE error TYPE "${json}" alpha)

    if(error STREQUAL "NOTFOUND")
        string(JSON value GET "${json}" alpha)
        _tokens_number("${value}" value)
        _tokens_byte("${value}" byte)

        if(NOT kind STREQUAL "NUMBER" OR byte STREQUAL "")
            _tokens_fail("${file}" "${path}" "a colour's alpha is a number from 0 (clear) to 1 (opaque).")
        endif()

        _tokens_hex2(${byte} alpha)
    endif()

    string(JSON hex ERROR_VARIABLE error GET "${json}" hex)

    if(error STREQUAL "NOTFOUND")
        string(TOLOWER "${hex}" hex)

        if(NOT hex STREQUAL "#${colour}")
            _tokens_fail("${file}" "${path}" "its hex, ${hex}, isn't the colour its components give, #${colour}: change both, or leave hex out.")
        endif()
    endif()

    set(${out} "0x${alpha}${colour}" PARENT_SCOPE)
endfunction()

# --- Reading a file ---

# C++20's keywords and alternative tokens, which can't be names.
set(_cppKeywords
    alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t char16_t char32_t class compl concept
    const consteval constexpr constinit const_cast continue co_await co_return co_yield decltype default delete do double
    dynamic_cast else enum explicit export extern false float for friend goto if inline int long mutable namespace new
    noexcept not not_eq nullptr operator or or_eq private protected public register reinterpret_cast requires return short
    signed sizeof static static_assert static_cast struct switch template this thread_local throw true try typedef typeid
    typename union unsigned using virtual void volatile wchar_t while xor xor_eq)

# Whether a name can be a C++ name, as a token's and a group's become: not a keyword, nor a name C++ keeps for itself (one
# that begins with _ and a capital, or holds __), which the compiler would refuse far from the data, or take.
function(_tokens_check_name file path name)
    if(NOT name MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        _tokens_fail("${file}" "${path}" "\"${name}\" can't be a name in C++: letters, digits and _, not starting with a digit.")
    endif()

    if(name IN_LIST _cppKeywords)
        _tokens_fail("${file}" "${path}" "\"${name}\" is a word of C++ and can't be a name: call it something else.")
    endif()

    if(name MATCHES "^_[A-Z]" OR name MATCHES "__")
        _tokens_fail("${file}" "${path}" "\"${name}\" is kept by C++ for itself (_ and a capital first, or __ in it): call it something else.")
    endif()
endfunction()

# The macros below read JSON from variables they are given the names of: a macro's arguments are put into its body as
# text, and a JSON text, with its quotes and backslashes, wouldn't read the same.

# Whether a member of an object (the JSON in the variable jsonVar) is there: sets out to TRUE or FALSE.
macro(_tokens_has jsonVar member out)
    string(JSON _hasKind ERROR_VARIABLE _hasError TYPE "${${jsonVar}}" "${member}")

    if(_hasError STREQUAL "NOTFOUND")
        set(${out} TRUE)
    else()
        set(${out} FALSE)
    endif()
endmacro()

# A member's value, or the default where it isn't there.
macro(_tokens_get jsonVar out default)
    string(JSON ${out} ERROR_VARIABLE _getError GET "${${jsonVar}}" ${ARGN})

    if(NOT _getError STREQUAL "NOTFOUND")
        set(${out} "${default}")
    endif()
endmacro()

# Reads one token (the JSON in the variable jsonVar), named path in its file: sets _t_<file>_<path>_type, _cpp, _value (the
# value C++ is given, or nothing for an alias until it is resolved), _alias, _unit and _description, and appends it to
# _tokens_<file> unless listed is OFF (an array's own tokens).
macro(_tokens_read_token file path jsonVar inheritedType inheritedCpp listed)
    _tokens_get(${jsonVar} _type "${inheritedType}" "$type")

    if(_type STREQUAL "")
        _tokens_fail("${file}.tokens.json" "${path}" "it has no $type, and no group around it gives one.")
    endif()

    if(NOT _type MATCHES "^(color|dimension|number|duration)$")
        _tokens_fail("${file}.tokens.json" "${path}" "its $type is ${_type}: Phazite's tokens are color, dimension, number or duration.")
    endif()

    _tokens_get(${jsonVar} _cpp "${inheritedCpp}" "$extensions" phazite cpp)

    if(_type STREQUAL "color")
        set(_cpp "juce::uint32")
    elseif(NOT _cpp MATCHES "^(int|float|double)$")
        _tokens_fail("${file}.tokens.json" "${path}" "its C++ type (\"$extensions\": { \"phazite\": { \"cpp\": ... } }) is int, float or double, not \"${_cpp}\".")
    endif()

    string(JSON _tokenCount LENGTH "${${jsonVar}}")
    math(EXPR _tokenLast "${_tokenCount} - 1")

    foreach(_tokenIndex RANGE ${_tokenLast})
        string(JSON _tokenMember MEMBER "${${jsonVar}}" ${_tokenIndex})

        if(NOT _tokenMember MATCHES "^\\$")
            _tokens_fail("${file}.tokens.json" "${path}" "a token holds nothing but its own $ properties, and ${_tokenMember} is in it: put it beside the token, in its group.")
        endif()
    endforeach()

    # A duration's C++ name holds one unit (fadeInMs milliseconds, pulseSeconds seconds), which the data says beside its C++
    # type, so that a value written in the other unit is refused rather than read as a thousand times too long or short.
    set(_holds "")

    if(_type STREQUAL "duration")
        _tokens_get(${jsonVar} _holds "" "$extensions" phazite unit)

        if(NOT _holds MATCHES "^(ms|s)$")
            _tokens_fail("${file}.tokens.json" "${path}" "a duration says the unit its C++ name holds, ms or s, beside its C++ type: \"$extensions\": { \"phazite\": { \"cpp\": ..., \"unit\": \"ms\" } }.")
        endif()
    endif()

    _tokens_get(${jsonVar} _description "" "$description")
    string(JSON _valueKind ERROR_VARIABLE _error TYPE "${${jsonVar}}" "$value")

    if(NOT _error STREQUAL "NOTFOUND")
        _tokens_fail("${file}.tokens.json" "${path}" "it has no $value.")
    endif()

    string(JSON _value GET "${${jsonVar}}" "$value")
    set(_alias "")
    set(_unit "")

    if(_valueKind STREQUAL "STRING" AND _value MATCHES "^{(.*)}$")
        set(_alias "${CMAKE_MATCH_1}")
        set(_value "")
    elseif(_type STREQUAL "color")
        _tokens_colour("${file}.tokens.json" "${path}" "${_value}" _value)
    elseif(_type STREQUAL "number")
        if(NOT _valueKind STREQUAL "NUMBER")
            _tokens_fail("${file}.tokens.json" "${path}" "a number's $value is a number.")
        endif()

        _tokens_number("${_value}" _value)

        if(_value STREQUAL "")
            _tokens_fail("${file}.tokens.json" "${path}" "its number is too large or too small to be a token's.")
        endif()
    else()
        if(_type STREQUAL "duration")
            set(_units "${_holds}")
            set(_unitWords "${_holds}, the unit its C++ name holds (\"$extensions\": { \"phazite\": { \"unit\": \"${_holds}\" } })")
            set(_example "{ \"value\": 300, \"unit\": \"${_holds}\" }")
        else()
            set(_units "px")
            set(_unitWords "px")
            set(_example "{ \"value\": 8, \"unit\": \"px\" }")
        endif()

        set(_numberKind "")

        if(_valueKind STREQUAL "OBJECT")
            _tokens_get(_value _unit "" unit)
            string(JSON _numberKind ERROR_VARIABLE _error TYPE "${_value}" value)
        endif()

        if(NOT _numberKind STREQUAL "NUMBER")
            _tokens_fail("${file}.tokens.json" "${path}" "a ${_type}'s $value is a number and its unit: ${_example}.")
        endif()

        if(NOT _unit MATCHES "^(${_units})$")
            _tokens_fail("${file}.tokens.json" "${path}" "a ${_type}'s unit is ${_unitWords}, not \"${_unit}\".")
        endif()

        string(JSON _value GET "${_value}" value)
        _tokens_number("${_value}" _value)

        if(_value STREQUAL "")
            _tokens_fail("${file}.tokens.json" "${path}" "its number is too large or too small to be a token's.")
        endif()
    endif()

    set(_t_${file}_${path}_type "${_type}")
    set(_t_${file}_${path}_cpp "${_cpp}")
    set(_t_${file}_${path}_value "${_value}")
    set(_t_${file}_${path}_alias "${_alias}")
    set(_t_${file}_${path}_unit "${_unit}")
    set(_t_${file}_${path}_holds "${_holds}")
    set(_t_${file}_${path}_description "${_description}")

    if(${listed})
        list(APPEND _tokens_${file} "${path}")
    endif()
endmacro()

# An array (the JSON in the variable jsonVar): a group whose tokens are named 0, 1, 2... in order, read as path.0, path.1...
macro(_tokens_read_array file path jsonVar inheritedType inheritedCpp)
    _tokens_get(${jsonVar} _arrayType "${inheritedType}" "$type")
    _tokens_get(${jsonVar} _arrayCpp "${inheritedCpp}" "$extensions" phazite cpp)
    _tokens_get(${jsonVar} _arrayDescription "" "$description")
    string(JSON _arrayMembers LENGTH "${${jsonVar}}")
    set(_arrayCount 0)
    math(EXPR _arrayLast "${_arrayMembers} - 1")

    foreach(_arrayIndex RANGE ${_arrayLast})
        string(JSON _arrayName MEMBER "${${jsonVar}}" ${_arrayIndex})

        if(NOT _arrayName MATCHES "^\\$")
            math(EXPR _arrayCount "${_arrayCount} + 1")
        endif()
    endforeach()

    if(_arrayCount EQUAL 0)
        _tokens_fail("${file}.tokens.json" "${path}" "an array has at least one token.")
    endif()

    math(EXPR _arrayLast "${_arrayCount} - 1")

    foreach(_arrayIndex RANGE ${_arrayLast})
        string(JSON _element ERROR_VARIABLE _error GET "${${jsonVar}}" "${_arrayIndex}")

        if(NOT _error STREQUAL "NOTFOUND")
            _tokens_fail("${file}.tokens.json" "${path}" "an array's tokens are named 0, 1, 2... with none left out: ${_arrayIndex} is missing.")
        endif()

        _tokens_read_token(${file} "${path}.${_arrayIndex}" _element "${_arrayType}" "${_arrayCpp}" OFF)
    endforeach()

    set(_t_${file}_${path}_array ${_arrayCount})
    set(_t_${file}_${path}_type "${_t_${file}_${path}.0_type}")
    set(_t_${file}_${path}_cpp "${_t_${file}_${path}.0_cpp}")
    set(_t_${file}_${path}_description "${_arrayDescription}")
    list(APPEND _tokens_${file} "${path}")
endmacro()

# What is in an object (the JSON in the variable jsonVar) at path (empty at the file's top): its tokens, its arrays and, at
# the top only, its groups, each read with the type and the C++ type it gives its tokens. Sets _members to the names it
# holds that aren't its own properties ($type, $description...).
macro(_tokens_members jsonVar)
    string(JSON _count LENGTH "${${jsonVar}}")
    set(_members "")

    if(_count GREATER 0)
        math(EXPR _last "${_count} - 1")

        foreach(_index RANGE ${_last})
            string(JSON _name MEMBER "${${jsonVar}}" ${_index})

            if(NOT _name MATCHES "^\\$")
                list(APPEND _members "${_name}")
            endif()
        endforeach()
    endif()
endmacro()

# Reads one member of a group or of the file's top (in the variable jsonVar): a token, an array, or (where groupsAllowed)
# a group, whose own members are read then.
macro(_tokens_read_member file parentJsonVar parent name inheritedType inheritedCpp groupsAllowed)
    if("${parent}" STREQUAL "")
        set(_path "${name}")
    else()
        set(_path "${parent}.${name}")
    endif()

    string(JSON _kind TYPE "${${parentJsonVar}}" "${name}")

    if(NOT _kind STREQUAL "OBJECT")
        _tokens_fail("${file}.tokens.json" "${_path}" "a token or a group is an object: { \"$type\": ..., \"$value\": ... }.")
    endif()

    _tokens_check_name("${file}.tokens.json" "${_path}" "${name}")
    string(JSON _member GET "${${parentJsonVar}}" "${name}")
    _tokens_has(_member "$value" _isToken)
    _tokens_get(_member _isArray OFF "$extensions" phazite array)

    if(_isToken)
        _tokens_read_token(${file} "${_path}" _member "${inheritedType}" "${inheritedCpp}" ON)
    elseif(_isArray)
        _tokens_read_array(${file} "${_path}" _member "${inheritedType}" "${inheritedCpp}")
    elseif(NOT ${groupsAllowed})
        _tokens_fail("${file}.tokens.json" "${_path}" "a group inside a group: Phazite's groups go one level deep (each a namespace of C++), but for an array.")
    else()
        set(_group "${_path}")
        set(_groupJson "${_member}")
        _tokens_get(_groupJson _g_${file}_${_group}_description "" "$description")
        _tokens_get(_groupJson _groupType "${inheritedType}" "$type")
        _tokens_get(_groupJson _groupCpp "${inheritedCpp}" "$extensions" phazite cpp)
        list(APPEND _groups_${file} "${_group}")
        _tokens_members(_groupJson)

        foreach(_inner IN LISTS _members)
            _tokens_read_member(${file} _groupJson "${_group}" "${_inner}" "${_groupType}" "${_groupCpp}" OFF)
        endforeach()
    endif()
endmacro()

# Every token of the file <file>.tokens.json: its tokens in _tokens_<file> (in the order CMake reads JSON's members, by
# name), its groups in _groups_<file>, its aliases resolved.
macro(_tokens_read_file file)
    set(_fileName "${TOKENS_DIR}/${file}.tokens.json")

    if(NOT EXISTS "${_fileName}")
        _tokens_fail("${file}.tokens.json" "" "there is no such file in ${TOKENS_DIR}.")
    endif()

    file(READ "${_fileName}" _fileJson) # a UTF-8 byte order mark first, which some editors write, string(JSON) passes over
    string(JSON _kind ERROR_VARIABLE _error TYPE "${_fileJson}")

    if(NOT _error STREQUAL "NOTFOUND")
        _tokens_fail("${file}.tokens.json" "" "it isn't JSON: ${_error}")
    endif()

    if(NOT _kind STREQUAL "OBJECT")
        _tokens_fail("${file}.tokens.json" "" "a token file is a JSON object of groups and tokens.")
    endif()

    set(_tokens_${file} "")
    set(_groups_${file} "")
    _tokens_get(_fileJson _fileType "" "$type")
    _tokens_get(_fileJson _fileCpp "" "$extensions" phazite cpp)
    _tokens_members(_fileJson)
    set(_topMembers "${_members}")

    foreach(_top IN LISTS _topMembers)
        _tokens_read_member(${file} _fileJson "" "${_top}" "${_fileType}" "${_fileCpp}" ON)
    endforeach()

    _tokens_resolve(${file})
endmacro()

# Each alias of a file given the value of the token it names, which must be of its type and not lead back to it.
macro(_tokens_resolve file)
    foreach(_path IN LISTS _tokens_${file})
        if(DEFINED _t_${file}_${_path}_array)
            math(EXPR _last "${_t_${file}_${_path}_array} - 1")
            set(_elements "")

            foreach(_index RANGE ${_last})
                list(APPEND _elements "${_path}.${_index}")
            endforeach()
        else()
            set(_elements "${_path}")
        endif()

        foreach(_element IN LISTS _elements)
            set(_chain "${_element}")
            set(_at "${_element}")

            while(NOT "${_t_${file}_${_at}_alias}" STREQUAL "")
                set(_target "${_t_${file}_${_at}_alias}")

                if(NOT DEFINED _t_${file}_${_target}_value OR DEFINED _t_${file}_${_target}_array)
                    _tokens_fail("${file}.tokens.json" "${_at}" "its alias {${_target}} names no token in this file.")
                endif()

                if("${_target}" IN_LIST _chain)
                    list(APPEND _chain "${_target}")
                    list(JOIN _chain " -> " _round)
                    _tokens_fail("${file}.tokens.json" "${_element}" "its alias goes round: ${_round}.")
                endif()

                if(NOT "${_t_${file}_${_target}_type}" STREQUAL "${_t_${file}_${_element}_type}")
                    _tokens_fail("${file}.tokens.json" "${_at}" "it is a ${_t_${file}_${_element}_type}, but its alias {${_target}} is a ${_t_${file}_${_target}_type}.")
                endif()

                if(NOT "${_t_${file}_${_target}_holds}" STREQUAL "${_t_${file}_${_element}_holds}")
                    _tokens_fail("${file}.tokens.json" "${_at}" "its C++ name holds ${_t_${file}_${_element}_holds}, but its alias {${_target}} holds ${_t_${file}_${_target}_holds}.")
                endif()

                list(APPEND _chain "${_target}")
                set(_at "${_target}")
            endwhile()

            set(_t_${file}_${_element}_value "${_t_${file}_${_at}_value}")
            set(_t_${file}_${_element}_unit "${_t_${file}_${_at}_unit}")
            _tokens_check_fit("${file}" "${_element}" "${_at}")
        endforeach()
    endforeach()
endmacro()

# Whether a token's value, which it has from the token named from (itself, or what its aliases come to), fits its C++
# type: an int is a whole number.
macro(_tokens_check_fit file path from)
    if("${_t_${file}_${path}_cpp}" STREQUAL "int")
        set(_v "${_t_${file}_${path}_value}")

        if("${from}" STREQUAL "${path}")
            set(_whose "")
        else()
            set(_whose " (the value of ${from}, which its alias comes to)")
        endif()

        if(_v MATCHES "\\." OR NOT _v MATCHES "^-?[0-9]+$")
            _tokens_fail("${file}.tokens.json" "${path}" "its C++ type is int, which holds whole numbers, not ${_v}${_whose}.")
        endif()

        string(LENGTH "${_v}" _digits)

        if(_digits GREATER 9)
            _tokens_fail("${file}.tokens.json" "${path}" "${_v}${_whose} is too large for an int.")
        endif()
    endif()
endmacro()

# --- Writing C++ ---

# A token's value as C++ writes it for its type.
function(_tokens_cpp_value file path out)
    set(value "${_t_${file}_${path}_value}")
    set(cpp "${_t_${file}_${path}_cpp}")

    if(cpp STREQUAL "float" OR cpp STREQUAL "double")
        if(NOT value MATCHES "\\.")
            string(APPEND value ".0")
        endif()

        if(cpp STREQUAL "float")
            string(APPEND value "f")
        endif()
    endif()

    set(${out} "${value}" PARENT_SCOPE)
endfunction()

# A text as a C++ string literal's insides: backslashes and quotes escaped, lines joined, and every byte outside ASCII
# written as an escape, so that it reads the same whatever the compiler takes the file's characters to be.
function(_tokens_cpp_text text out)
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\\\"" text "${text}")
    string(REGEX REPLACE "[\r\n\t]+" " " text "${text}")

    if(text MATCHES "[^ -~]")
        string(HEX "${text}" hex)
        string(REGEX MATCHALL ".." bytes "${hex}")
        set(text "")

        foreach(byte IN LISTS bytes)
            if(byte MATCHES "^[0-7]" AND NOT byte STREQUAL "00")
                math(EXPR code "0x${byte}")
                string(ASCII ${code} character)
                string(APPEND text "${character}")
            else()
                string(APPEND text "\\x${byte}\"\"")
            endif()
        endforeach()
    endif()

    set(${out} "${text}" PARENT_SCOPE)
endfunction()

# A text as a comment's lines, at an indent.
function(_tokens_comment text indent out)
    if(text STREQUAL "")
        set(${out} "" PARENT_SCOPE)
        return()
    endif()

    string(REGEX REPLACE "[\r\n]+" " " text "${text}")
    # Without the white space and backslashes it ends in: a backslash at a line's end would join the next line, the next
    # token's declaration, to the comment.
    string(REGEX REPLACE "[ \t\\\\]+$" "" text "${text}")
    set(${out} "${indent}// ${text}\n" PARENT_SCOPE)
endfunction()

_tokens_read_file(base)

foreach(theme IN LISTS _themeFiles)
    _tokens_read_file(${theme})
endforeach()

# The themes have the same groups and the same names in each; every one is a colour.
foreach(theme IN LISTS _themeFiles)
    foreach(path IN LISTS _tokens_${theme})
        if(NOT path MATCHES "^(palette|family|change|track)\\.[^.]+$")
            _tokens_fail("${theme}.tokens.json" "${path}" "a theme file holds colours in its groups palette, family, change and track, and nothing else.")
        endif()

        if(NOT "${_t_${theme}_${path}_type}" STREQUAL "color")
            _tokens_fail("${theme}.tokens.json" "${path}" "a theme file holds colours: its $type is color.")
        endif()

        foreach(other IN LISTS _themeFiles)
            if(NOT "${path}" IN_LIST _tokens_${other})
                _tokens_fail("${theme}.tokens.json" "${path}" "${other}.tokens.json has no ${path}: every theme has the same colours.")
            endif()
        endforeach()
    endforeach()
endforeach()

foreach(group IN LISTS _themeGroups)
    if(NOT "${_tokens_dark}" MATCHES "(^|;)${group}\\.")
        _tokens_fail("dark.tokens.json" "${group}" "a theme file has its colours in four groups, palette, family, change and track, none of them empty.")
    endif()
endforeach()

set(header "// SPDX-License-Identifier: AGPL-3.0-or-later\n")
string(APPEND header "// Phazite's design tokens, made from resources/design/*.tokens.json by cmake/DesignTokens.cmake as Phazite builds.\n")
string(APPEND header "// Don't edit this file: edit the token files (docs/designer-guide.md). src/ui/theme/DesignTokens.h includes it, after\n")
string(APPEND header "// the types it fills (Palette, PaletteToken, FamilyToken, ChangeToken, TrackToken, TokenFacts).\n")
string(APPEND header "#pragma once\n\nnamespace phazite::ui\n{\n")

set(visits "")

# The constants: the top-level tokens, then each group as a namespace.
macro(_tokens_write_constant path name indent)
    # A description shared by the tokens of a run (a group of sizes) is written once, above the first.
    if(NOT "${_t_base_${path}_description}" STREQUAL "${_lastDescription}")
        _tokens_comment("${_t_base_${path}_description}" "${indent}" _comment)
        string(APPEND header "${_comment}")
        set(_lastDescription "${_t_base_${path}_description}")
    endif()

    set(_cpp "${_t_base_${path}_cpp}")

    if(DEFINED _t_base_${path}_array)
        math(EXPR _last "${_t_base_${path}_array} - 1")
        set(_values "")

        foreach(_index RANGE ${_last})
            _tokens_cpp_value(base "${path}.${_index}" _value)
            list(APPEND _values "${_value}")
        endforeach()

        list(JOIN _values ", " _values)
        string(APPEND header "${indent}inline constexpr ${_cpp} ${name}[] = { ${_values} };\n")
    else()
        _tokens_cpp_value(base "${path}" _value)
        string(APPEND header "${indent}inline constexpr ${_cpp} ${name} = ${_value};\n")
    endif()

    string(REPLACE "." "::" _qualified "${path}")
    _tokens_cpp_text("${_t_base_${path}_description}" _text)

    if(DEFINED _t_base_${path}_array)
        foreach(_index RANGE ${_last})
            string(APPEND visits "    visit (TokenFacts { \"${_qualified}[${_index}]\", \"${_t_base_${path}_type}\", \"${_t_base_${path}.${_index}_unit}\", \"${_text}\" }, ${_qualified}[${_index}]);\n")
        endforeach()
    else()
        string(APPEND visits "    visit (TokenFacts { \"${_qualified}\", \"${_t_base_${path}_type}\", \"${_t_base_${path}_unit}\", \"${_text}\" }, ${_qualified});\n")
    endif()
endmacro()

set(_lastDescription "")

foreach(path IN LISTS _tokens_base)
    if(NOT path MATCHES "\\.")
        _tokens_write_constant("${path}" "${path}" "")
    endif()
endforeach()

foreach(group IN LISTS _groups_base)
    string(APPEND header "\n")
    _tokens_comment("${_g_base_${group}_description}" "" comment)
    string(APPEND header "${comment}namespace ${group}\n{\n")
    set(_lastDescription "")

    foreach(path IN LISTS _tokens_base)
        if(path MATCHES "^${group}\\.([^.]+)$")
            _tokens_write_constant("${path}" "${CMAKE_MATCH_1}" "    ")
        endif()
    endforeach()

    string(APPEND header "} // namespace ${group}\n")
endforeach()

# The themes' colours, a row for each name with its value in each theme.
foreach(group IN LISTS _themeGroups)
    if(group STREQUAL "palette")
        set(type PaletteToken)
        set(table paletteTokens)
        set(about "Palette's fields")
    elseif(group STREQUAL "family")
        set(type FamilyToken)
        set(table familyTokens)
        set(about "The device families' colours")
    elseif(group STREQUAL "track")
        set(type TrackToken)
        set(table trackTokens)
        set(about "The track colours' hues")
    else()
        set(type ChangeToken)
        set(table changeTokens)
        set(about "The changes' colours")
    endif()

    string(APPEND header "\n// ${about} in each theme (ui::ThemeName's order: dark, light, high contrast, Porcelain's dark and light, Slate's).\ninline constexpr ${type} ${table}[] = {\n")

    foreach(path IN LISTS _tokens_dark)
        if(NOT path MATCHES "^${group}\\.(.+)$")
            continue()
        endif()

        set(name "${CMAKE_MATCH_1}")

        if(group STREQUAL "palette")
            set(key "&Palette::${name}")
        elseif(group STREQUAL "family")
            set(key "DeviceFamily::${name}")
        elseif(group STREQUAL "track")
            set(key "TrackColourKey::${name}")
        else()
            set(key "ChangeKind::${name}")
        endif()

        _tokens_cpp_text("${_t_dark_${path}_description}" text)
        set(values "")

        foreach(theme IN LISTS _themeFiles)
            list(APPEND values "${_t_${theme}_${path}_value}")
        endforeach()

        list(JOIN values ", " values)
        string(APPEND header "    { \"${name}\", ${key}, { ${values} }, \"${text}\" },\n")
    endforeach()

    string(APPEND header "};\n")
endforeach()

string(APPEND header "\n// Every token of base.tokens.json with what it is, for the gallery and the golden test of the tokens' values: visit (TokenFacts, value).\n")
string(APPEND header "template <typename Visit>\nvoid forEachDesignToken (Visit&& visit)\n{\n${visits}}\n")
string(APPEND header "} // namespace phazite::ui\n")

# Written only when it changes: what includes it compiles again only then.
set(previous "")

if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" previous)
endif()

if(NOT previous STREQUAL header)
    file(WRITE "${OUTPUT}" "${header}")
endif()

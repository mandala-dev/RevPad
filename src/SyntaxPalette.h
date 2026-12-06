#pragma once

#include "SciLexer.h"
#include <cstdint>
#include <string>
#include <string_view>
#include "ScintillaTypes.h"
#include "ScintillaCall.h"

namespace SyntaxPalette
{
// Scintilla and COLORREF both store red in the low byte.
inline constexpr unsigned rgb(unsigned red, unsigned green, unsigned blue)
{
    return red | (green << 8) | (blue << 16);
}

inline constexpr unsigned cppForeground(int style, unsigned fallback)
{
    switch (style)
    {
        case SCE_C_IDENTIFIER:
            return rgb(0xC9, 0xD1, 0xD9);
        case SCE_C_DEFAULT:
        case SCE_C_OPERATOR:
            return rgb(0xBB, 0xBE, 0xBF);
        case SCE_C_COMMENT:
        case SCE_C_COMMENTLINE:
        case SCE_C_COMMENTDOC:
        case SCE_C_COMMENTLINEDOC:
        case SCE_C_COMMENTDOCKEYWORD:
        case SCE_C_COMMENTDOCKEYWORDERROR:
        case SCE_C_PREPROCESSORCOMMENT:
        case SCE_C_PREPROCESSORCOMMENTDOC:
        case SCE_C_TASKMARKER:
            return rgb(0x8B, 0x94, 0x9E);
        case SCE_C_NUMBER:
            return rgb(0x79, 0xC0, 0xFF);
        case SCE_C_WORD:
            return rgb(0xFF, 0x7B, 0x72);
        case SCE_C_PREPROCESSOR:
            return rgb(0xFF, 0x7B, 0x72);
        case SCE_C_STRING:
        case SCE_C_CHARACTER:
        case SCE_C_STRINGEOL:
        case SCE_C_REGEX:
        case SCE_C_VERBATIM:
        case SCE_C_STRINGRAW:
        case SCE_C_TRIPLEVERBATIM:
        case SCE_C_HASHQUOTEDSTRING:
            return rgb(0xA5, 0xD6, 0xFF);
        case SCE_C_ESCAPESEQUENCE:
            return rgb(0xFF, 0x7B, 0x72);
        case SCE_C_WORD2: // Project functions collected in keyword list 2.
            return rgb(0xD2, 0xA8, 0xFF);
        case SCE_C_UUID:
        case SCE_C_GLOBALCLASS:
        case SCE_C_USERLITERAL:
            return rgb(0x79, 0xC0, 0xFF);
        default:
            return fallback;
    }
}

inline constexpr bool supports(std::string_view language, std::string_view lexer)
{
    return ((language == "C/C++" || language == "Go") && lexer == "cpp") ||
           (language == "Rust" && lexer == "rust");
}

// VS Code Dark Modern inherits its token colors from Dark+ and Dark (Visual Studio).
// https://github.com/microsoft/vscode/tree/main/extensions/theme-defaults/themes
inline constexpr unsigned keyword = rgb(0x56, 0x9C, 0xD6), control = rgb(0xC5, 0x86, 0xC0);
inline constexpr unsigned comment = rgb(0x6A, 0x99, 0x55), literal = rgb(0xCE, 0x91, 0x78);
inline constexpr unsigned number = rgb(0xB5, 0xCE, 0xA8), type = rgb(0x4E, 0xC9, 0xB0);
inline constexpr unsigned function = rgb(0xDC, 0xDC, 0xAA), variable = rgb(0x9C, 0xDC, 0xFE);
inline constexpr unsigned plain = 0xCCCCCC, op = 0xD4D4D4;

inline constexpr unsigned background(std::string_view language)
{
    return language == "C/C++" ? rgb(0x12, 0x13, 0x14) : 0x1F1F1F;
}

inline constexpr unsigned foreground(std::string_view language, int style, unsigned fallback)
{
    if (language == "C/C++") return cppForeground(style, fallback);
    if (language == "Go")
    {
        switch (style)
        {
            case SCE_C_WORD: return keyword;
            case SCE_C_GLOBALCLASS: return control;
            case SCE_C_WORD2: return type;
            case SCE_C_NUMBER: case SCE_C_USERLITERAL: return number;
            case SCE_C_STRING: case SCE_C_CHARACTER: case SCE_C_STRINGRAW:
            case SCE_C_VERBATIM: case SCE_C_STRINGEOL: return literal;
            case SCE_C_COMMENT: case SCE_C_COMMENTLINE: case SCE_C_COMMENTDOC:
            case SCE_C_COMMENTLINEDOC: case SCE_C_COMMENTDOCKEYWORD:
            case SCE_C_COMMENTDOCKEYWORDERROR: case SCE_C_TASKMARKER: return comment;
            case SCE_C_ESCAPESEQUENCE: return rgb(0xD7, 0xBA, 0x7D);
            case SCE_C_IDENTIFIER: return variable;
            case SCE_C_OPERATOR: return op;
            default: return plain;
        }
    }
    switch (style)
    {
        case SCE_RUST_WORD: case SCE_RUST_WORD2: case SCE_RUST_WORD3: return keyword;
        case SCE_RUST_WORD5: return control;
        case SCE_RUST_LIFETIME: case SCE_RUST_WORD6: return type;
        case SCE_RUST_WORD4: case SCE_RUST_MACRO: return function;
        case SCE_RUST_COMMENTBLOCK: case SCE_RUST_COMMENTLINE:
        case SCE_RUST_COMMENTBLOCKDOC: case SCE_RUST_COMMENTLINEDOC: return comment;
        case SCE_RUST_NUMBER: return number;
        case SCE_RUST_STRING: case SCE_RUST_STRINGR: case SCE_RUST_CHARACTER: case SCE_RUST_BYTESTRING:
        case SCE_RUST_BYTESTRINGR: case SCE_RUST_BYTECHARACTER: case SCE_RUST_CSTRING: case SCE_RUST_CSTRINGR:
            return literal;
        case SCE_RUST_OPERATOR: return op;
        case SCE_RUST_IDENTIFIER: return variable;
        case SCE_RUST_LEXERROR: return rgb(0xF4, 0x47, 0x47);
        default: return plain;
    }
}

// Go uses the C++ lexer. Give its built-in functions a separate identifier style.
inline void setKeywords(Scintilla::ScintillaCall& editor, std::string_view language, bool dark,
                        int index, const char* words)
{
    if (language != "Go" || index != 4)
    {
        editor.SetKeyWords(index, words);
        return;
    }
    int style = editor.AllocateSubStyles(SCE_C_IDENTIFIER, 1);
    if (style < 0) return;
    editor.SetIdentifiers(style, words);
    editor.StyleSetFore(style, dark ? function : editor.StyleGetFore(SCE_C_WORD2));
    editor.StyleSetBack(style, editor.StyleGetBack(SCE_C_IDENTIFIER));
}
}

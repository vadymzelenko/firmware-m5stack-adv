#pragma once
// What the code editor knows about JavaScript: colours, completion and the checks the parser of the
// interpreter does not do (misspelled names, unknown functions of the built-in modules).
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace js {

enum class Kind : uint8_t { Name, Keyword, Number, String, Comment, Api, Punct };

struct Token {
    Kind kind;
    size_t start, end;
};

class Lexer {
public:
    Lexer(const char *text, size_t size) : _d(text), _n(size) {}
    bool next(Token &t); // false at the end; spaces are skipped

private:
    const char *_d;
    size_t _n, _pos = 0;
    bool _value = false; // the last token was a value, so "/" divides instead of starting a regexp
};

struct Suggestion {
    std::string label;  // shown in the list, with the arguments
    std::string insert; // replaces the word before the cursor
    size_t back = 0;    // the cursor ends up this many bytes before the end of it
};
// `from` receives the start of the word that is being completed. Without `forced` a list is only
// offered after a dot or at least two letters.
std::vector<Suggestion> complete(const char *text, size_t size, size_t cursor, size_t &from, bool forced = false);

struct Issue {
    size_t pos = 0, length = 0;
    std::string text;
    bool advice = false; // explains why the parser stumbles here
};
std::vector<Issue> lint(const char *text, size_t size, size_t max = 20);

// The engine knows only a part of modern JavaScript. This rewrites let, () => and `text ${x}` into what it
// understands; every line keeps its number. False when there is nothing to rewrite (out is not touched).
bool translate(const char *text, size_t size, std::string &out);

// Byte offset of a line and column (both from 1) as the parser reports them.
size_t offsetOf(const char *text, size_t size, int line, int column);

} // namespace js

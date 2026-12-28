#include "js_lang.h"
#include "js_api.h"
#include <algorithm>
#include <cstring>
#include <strings.h>

namespace js {

namespace {

const char *const KEYWORDS =
    "break case catch const continue default delete do else false finally for function if in instanceof new null of "
    "return switch this throw true try typeof var void while";
// Not understood by this engine, with what to write instead
const struct {
    const char *word, *advice;
} FOREIGN[] = {
    {"let", "use var instead of let"},           {"class", "classes are not supported"},
    {"import", "use require(\"name\") instead"}, {"export", "export is not supported"},
    {"async", "async is not supported"},         {"await", "await is not supported"},
    {"yield", "generators are not supported"},
};

bool wordStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || (c & 0x80); }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool wordChar(char c) { return wordStart(c) || digit(c); }

struct Word {
    const char *s;
    size_t n;
    bool operator==(const char *o) const { return strlen(o) == n && !memcmp(s, o, n); }
    bool operator==(const Word &o) const { return o.n == n && !memcmp(s, o.s, n); }
    std::string str() const { return std::string(s, n); }
};

// Calls fn(entry) for every word of a space separated list until it returns true.
template <class F> bool each(const char *list, F fn) {
    while (*list) {
        size_t n = strcspn(list, " ");
        if (n && fn(Word{list, n})) return true;
        list += n + (list[n] == ' ');
    }
    return false;
}
size_t nameLength(const Word &entry) { // without the arguments
    const char *p = (const char *)memchr(entry.s, '(', entry.n);
    return p ? p - entry.s : entry.n;
}
bool contains(const char *list, const Word &name) {
    return each(list, [&](const Word &e) { return Word{e.s, nameLength(e)} == name; });
}

const Module *module(const Word &name) {
    for (const Module &m : MODULES)
        if (name == m.name) return &m;
    return nullptr;
}
// Modules whose content is completely known, so a name that is missing there is a mistake
bool closed(const Module *m) { return m && m->name[0] >= 'a'; }

int distance(const Word &a, const Word &b) { // edit distance, good enough up to 23 characters
    if (a.n > 23 || b.n > 23) return 99;
    int row[24];
    for (size_t j = 0; j <= b.n; j++) row[j] = (int)j;
    for (size_t i = 1; i <= a.n; i++) {
        int diagonal = row[0];
        row[0] = (int)i;
        for (size_t j = 1; j <= b.n; j++) {
            int cost = (a.s[i - 1] | 32) == (b.s[j - 1] | 32) ? 0 : 1;
            int v = std::min(std::min(row[j] + 1, row[j - 1] + 1), diagonal + cost);
            diagonal = row[j];
            row[j] = v;
        }
    }
    return row[b.n];
}

struct Closest {
    Word name;
    int best;
    std::string found;
    explicit Closest(const Word &n) : name(n), best(n.n < 4 ? 2 : 3) {}
    void offer(const Word &w) {
        int d = distance(name, w);
        if (d < best) {
            best = d;
            found = w.str();
        }
    }
    void offerAll(const char *list) {
        each(list, [&](const Word &e) {
            offer({e.s, nameLength(e)});
            return false;
        });
    }
};

struct Scan { // the names of a file
    std::vector<Word> declared;
    struct Alias {
        Word name;
        const Module *module;
    };
    std::vector<Alias> aliases; // var d = require("display")
    bool has(const Word &w) const { return std::find(declared.begin(), declared.end(), w) != declared.end(); }
    void add(const Word &w) {
        if (!has(w)) declared.push_back(w);
    }
    // The module behind a name, nullptr when it is something else
    const Module *resolve(const Word &w) const {
        for (const Alias &a : aliases)
            if (a.name == w) return a.module;
        return has(w) ? nullptr : module(w);
    }
};

Scan scan(const char *d, size_t n) {
    Scan s;
    Lexer lex(d, n);
    Token t;
    enum { Idle, Var, VarName, Function, Params, Catch } state = Idle;
    int depth = 0;
    Word last{"", 0}, older{"", 0}, oldest{"", 0};
    Word variable{"", 0};
    while (lex.next(t)) {
        if (t.kind == Kind::Comment) continue;
        Word w{d + t.start, t.end - t.start};
        bool name = t.kind == Kind::Name || t.kind == Kind::Api;
        if (t.kind == Kind::Keyword) {
            if (w == "var" || w == "const") state = VarName, depth = 0;
            else if (w == "function") {
                state = Function;
            } else if (w == "catch") state = Catch;
            else if (state == Var && (w == "in" || w == "of")) state = Idle;
        } else if (state == VarName) {
            if (name) s.add(variable = w);
            state = Var;
        } else if (state == Function) {
            if (name) s.add(w);
            else state = w == "(" ? Params : Idle;
        } else if (state == Params || state == Catch) {
            if (name) s.add(w);
            else if (w == ")") state = Idle;
        } else if (state == Var) {
            char c = w.n == 1 ? w.s[0] : 0;
            if (c && strchr("([{", c)) depth++;
            else if (c && strchr(")]}", c)) depth--;
            if (depth < 0 || (depth == 0 && c == ';')) state = Idle;
            else if (depth == 0 && c == ',') state = VarName;
        } else if (name && (last == "set" || last == "get")) { // { set size(v) {} }
            state = Function;
        } else if (w == "=" && last.n && wordStart(last.s[0]) && !(older == ".")) {
            s.add(last); // assigned without var: the parser complains about that by itself
        }
        // name = require("module")
        if (t.kind == Kind::String && last == "(" && older == "require" && oldest == "=" && w.n > 2) {
            if (const Module *m = module({w.s + 1, w.n - 2})) s.aliases.push_back({variable, m});
        }
        oldest = older;
        older = last;
        last = w;
    }
    return s;
}

} // namespace

bool Lexer::next(Token &t) {
    while (_pos < _n && (unsigned char)_d[_pos] <= ' ') _pos++;
    if (_pos >= _n) return false;
    size_t i = _pos;
    char c = _d[i], after = i + 1 < _n ? _d[i + 1] : 0;
    t.start = i;
    if (c == '/' && after == '/') {
        while (i < _n && _d[i] != '\n') i++;
        t.kind = Kind::Comment;
    } else if (c == '/' && after == '*') {
        i += 2;
        while (i < _n && !(_d[i] == '*' && i + 1 < _n && _d[i + 1] == '/')) i++;
        i = std::min(_n, i + 2);
        t.kind = Kind::Comment;
    } else if (c == '"' || c == '\'' || c == '`') {
        i++;
        while (i < _n && _d[i] != c && (c == '`' || _d[i] != '\n')) i += _d[i] == '\\' ? 2 : 1;
        i = std::min(_n, i + (i < _n && _d[i] == c));
        t.kind = Kind::String;
        _value = true;
    } else if (c == '/' && !_value) { // regular expression
        bool set = false;
        for (i++; i < _n && _d[i] != '\n' && (set || _d[i] != '/'); i++) {
            if (_d[i] == '\\') i++;
            else if (_d[i] == '[') set = true;
            else if (_d[i] == ']') set = false;
        }
        i = std::min(_n, i + 1);
        while (i < _n && wordChar(_d[i])) i++;
        t.kind = Kind::String;
        _value = true;
    } else if (digit(c) || (c == '.' && digit(after))) {
        while (i < _n && (wordChar(_d[i]) || _d[i] == '.' || ((_d[i] == '-' || _d[i] == '+') && (_d[i - 1] | 32) == 'e' && after != 'x'))) i++;
        t.kind = Kind::Number;
        _value = true;
    } else if (wordStart(c)) {
        while (i < _n && wordChar(_d[i])) i++;
        Word w{_d + t.start, i - t.start};
        size_t p = t.start;
        while (p > 0 && _d[p - 1] == ' ') p--;
        bool member = p > 0 && _d[p - 1] == '.';
        if (!member && contains(KEYWORDS, w)) {
            t.kind = Kind::Keyword;
            _value = w == "this" || w == "true" || w == "false" || w == "null";
        } else {
            t.kind = !member && (module(w) || contains(GLOBALS, w)) ? Kind::Api : Kind::Name;
            _value = true;
        }
    } else {
        i++;
        t.kind = Kind::Punct;
        _value = c == ')' || c == ']' || c == '}';
    }
    t.end = _pos = i;
    return true;
}

std::vector<Suggestion> complete(const char *d, size_t n, size_t cursor, size_t &from, bool forced) {
    std::vector<Suggestion> out;
    constexpr size_t MAX = 24;
    from = cursor;
    if (cursor < n && wordChar(d[cursor])) return out; // in the middle of a word
    while (from > 0 && wordChar(d[from - 1])) from--;
    if (from < cursor && digit(d[from])) return out;
    Word typed{d + from, cursor - from};
    bool member = from > 0 && d[from - 1] == '.';
    if (member && from > 1 && digit(d[from - 2])) return out; // 1.5
    if (!member && typed.n < (forced ? 1 : 2)) return out;

    // Inside of comments and strings only require("...") has something to offer
    Lexer lex(d, n);
    Token t;
    Word before{"", 0}, older{"", 0};
    while (lex.next(t) && t.start < cursor) {
        Word w{d + t.start, t.end - t.start};
        bool open = t.end > cursor || (t.end == cursor && (t.kind == Kind::Comment || w.n == 1 || w.s[w.n - 1] != w.s[0]));
        if (open && (t.kind == Kind::Comment || t.kind == Kind::String)) {
            if (t.kind == Kind::String && before == "(" && older == "require" && from == t.start + 1) break;
            return out;
        }
        older = before;
        before = w;
    }
    bool inRequire = from > 0 && (d[from - 1] == '"' || d[from - 1] == '\'');
    if (from > 0 && !inRequire && (d[from - 1] == '`')) return out;

    auto matches = [&](const Word &name) {
        return name.n >= typed.n && !strncasecmp(name.s, typed.s, typed.n) && !(name.n == typed.n && name == typed);
    };
    auto known = [&](const std::string &insert) {
        return std::any_of(out.begin(), out.end(), [&](const Suggestion &s) { return s.insert == insert; });
    };
    auto offer = [&](const Word &e) { // an entry of the API lists
        size_t len = nameLength(e);
        if (out.size() >= MAX || !matches({e.s, len})) return false;
        Suggestion s{e.str(), std::string(e.s, len), 0};
        bool callAlready = cursor < n && d[cursor] == '(';
        if (len < e.n && !callAlready) {
            bool arguments = e.n - len > 2;
            s.insert += "()";
            s.back = arguments ? 1 : 0;
        }
        if (!known(s.insert)) out.push_back(s);
        return false;
    };

    if (inRequire) {
        for (const Module &m : MODULES)
            if (closed(&m)) offer({m.name, strlen(m.name)});
        return out;
    }
    if (member) {
        size_t end = from - 1, start = end;
        while (start > 0 && wordChar(d[start - 1])) start--;
        Word object{d + start, end - start};
        Scan names = scan(d, n);
        const Module *m = object.n && !(start > 0 && d[start - 1] == '.') ? names.resolve(object) : nullptr;
        if (m) each(m->members, offer);
        else {
            // Properties used elsewhere in the file first, then what every value can do
            Lexer again(d, n);
            Word last{"", 0};
            while (typed.n && again.next(t)) {
                Word w{d + t.start, t.end - t.start};
                if (last == "." && t.start != from && out.size() < 8 && matches(w) && !known(w.str())) out.push_back({w.str(), w.str(), 0});
                last = w;
            }
            if (typed.n) each(VALUE_MEMBERS, offer);
        }
        return out;
    }

    // Names of the file, nearest use does not matter: declarations are few
    Scan names = scan(d, n);
    for (const Word &w : names.declared) {
        if (w.s == typed.s || out.size() >= 8 || !matches(w)) continue;
        out.push_back({w.str(), w.str(), 0});
    }
    // Snippets, "$" is where the cursor goes
    static const struct {
        const char *word, *label, *body;
    } SNIPPETS[] = {
        {"for", "for (i..n)", "for (var i = 0; i < $; i++) {\n  \n}"},
        {"function", "function name()", "function $() {\n  \n}"},
        {"if", "if ()", "if ($) {\n  \n}"},
        {"while", "while ()", "while ($) {\n  \n}"},
        {"else", "else {}", "else {\n  $\n}"},
        {"switch", "switch ()", "switch ($) {\n  case 0:\n    break;\n}"},
        {"try", "try / catch", "try {\n  $\n} catch (e) {\n  \n}"},
        {"require", "require(\"module\")", "require(\"$\")"},
    };
    size_t indent = 0, line = from;
    while (line > 0 && d[line - 1] != '\n') line--;
    while (line + indent < from && d[line + indent] == ' ') indent++;
    for (auto &s : SNIPPETS) {
        if (typed.n > strlen(s.word) || strncmp(s.word, typed.s, typed.n)) continue;
        std::string body;
        size_t at = 0;
        for (const char *p = s.body; *p; p++) {
            if (*p == '$') at = body.size();
            else body += *p;
            if (*p == '\n') body.append(indent, ' ');
        }
        out.push_back({s.label, body, body.size() - at});
    }
    each(KEYWORDS, [&](const Word &w) {
        if (w.n > typed.n && w.n > 3 && matches(w) && out.size() < MAX) out.push_back({w.str(), w.str(), 0});
        return false;
    });
    for (const Module &m : MODULES) offer({m.name, strlen(m.name)});
    each(GLOBALS, offer);
    return out;
}

std::vector<Issue> lint(const char *d, size_t n, size_t max) {
    std::vector<Issue> out;
    Scan names = scan(d, n);
    Lexer lex(d, n);
    Token t;
    Word last{"", 0}, older{"", 0};
    size_t lastStart = 0;
    auto report = [&](const Token &at, std::string text, bool advice = false) {
        if (out.size() < max) out.push_back({at.start, at.end - at.start, std::move(text), advice});
    };
    while (lex.next(t)) {
        if (t.kind == Kind::Comment) continue;
        Word w{d + t.start, t.end - t.start};
        if (t.kind == Kind::String && w.s[0] == '`') report(t, "use quotes, `text` is not supported", true);
        if (w == ">" && last == "=" && lastStart + 1 == t.start) report(t, "use function() {} instead of =>", true);
        if (t.kind == Kind::Name && last == ".") {
            const Module *m = names.resolve(older);
            // "a.display.x" is not the module
            size_t p = older.n ? older.s - d : 0;
            bool nested = p > 0 && d[p - 1] == '.';
            size_t e = t.end;
            while (e < n && d[e] == ' ') e++;
            bool assigned = e < n && d[e] == '=' && !(e + 1 < n && d[e + 1] == '=');
            if (closed(m) && !nested && !assigned && strcmp(m->name, "exports") && !contains(m->members, w)) {
                Closest c(w);
                c.offerAll(m->members);
                std::string text = std::string(m->name) + " has no " + w.str();
                if (!c.found.empty()) text = c.found + "? " + text;
                report(t, text);
            }
        } else if (t.kind == Kind::Name && !names.has(w)) {
            size_t e = t.end;
            while (e < n && (unsigned char)d[e] <= ' ') e++;
            bool key = e < n && d[e] == ':'; // { key: value } or a label
            const char *advice = nullptr;
            for (auto &f : FOREIGN)
                if (w == f.word) advice = f.advice;
            if (last == "break" || last == "continue") key = true;
            if ((w == "get" || w == "set") && e < n && wordStart(d[e])) key = true;
            if (last == "get" || last == "set") key = true;
            if (advice) report(t, advice, true);
            else if (!key && !(last == "typeof")) {
                Closest c(w);
                for (const Word &v : names.declared) c.offer(v);
                c.offerAll(GLOBALS);
                c.offerAll(KEYWORDS);
                for (const Module &m : MODULES) c.offer({m.name, strlen(m.name)});
                report(t, c.found.empty() ? "unknown name " + w.str() : c.found + "? unknown name " + w.str());
            }
        }
        older = last;
        last = w;
        lastStart = t.start;
    }
    return out;
}

size_t offsetOf(const char *d, size_t n, int line, int column) {
    size_t p = 0;
    for (int l = 1; l < line && p < n; p++)
        if (d[p] == '\n') l++;
    // Columns count characters
    for (int c = 1; c < column && p < n && d[p] != '\n'; c++) {
        p++;
        while (p < n && ((unsigned char)d[p] & 0xC0) == 0x80) p++;
    }
    return std::min(p, n);
}

} // namespace js

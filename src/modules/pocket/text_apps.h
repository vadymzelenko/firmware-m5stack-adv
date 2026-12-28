#pragma once
#include <cstddef>
#include <string>

// Where a document was left, so its window can continue there. An empty path: nothing is open.
struct Doc {
    std::string path;
    bool viewer = false;
    size_t cursor = 0, top = 0;
};

enum class Closed : unsigned char {
    Done, // by the user
    Left, // another app was asked for, *doc says how to continue
};

// Pages through a text file of any size without loading it.
Closed textViewer(const std::string &path, Doc *doc = nullptr);
// Edits a file, or a new one when path does not exist yet.
Closed textEditor(const std::string &path, Doc *doc = nullptr);
// The same for JavaScript: colours, completion, error checking, run.
Closed codeEditor(const std::string &path, Doc *doc = nullptr);
// Largest file the editor opens; bigger ones are view only.
size_t textEditorLimit();

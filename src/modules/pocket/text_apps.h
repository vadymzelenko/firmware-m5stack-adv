#pragma once
#include <string>

// Pages through a text file of any size without loading it.
void textViewer(const std::string &path);
// Edits a file, or a new note when path does not exist yet. Returns true when something was saved.
bool textEditor(const std::string &path);
// Largest file the editor opens; bigger ones are view only.
size_t textEditorLimit();

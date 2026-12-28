// In-game command console (opened with Tab or `): god mode, noclip, give items and
// weapons, map changes and a few debugging helpers. The SDL key handling lives in
// main.cpp; this module holds the state and executes commands.
#pragma once
#include <string>
#include <vector>

namespace console {

bool isOpen();
void open();
void close();

void insertText(const std::string& utf8);  // typed characters
void backspace();
void submit();         // execute the input line
void historyPrev();
void historyNext();

// Executes one or more commands separated by ';'. Returns the last result line.
std::string execute(const std::string& line);
void print(const std::string& text);

const std::vector<std::string>& lines();  // recent output, oldest first
const std::string& input();

}  // namespace console

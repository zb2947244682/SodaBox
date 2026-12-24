#pragma once
#include "base.h"
namespace notes {
bool markdownPath(const fs::path&);
bool shareInstalled(HKEY root = HKEY_CURRENT_USER);
bool upgradeShareService(HKEY root = HKEY_CURRENT_USER);
void shareService(bool enable, HKEY root = HKEY_CURRENT_USER);
void copyMarkdown(wstring input, bool file, DWORD sequence);
void copyClipboardMarkdown();
void viewClipboardMarkdown();
void saveClipboardMarkdown(const fs::path&);
} // namespace notes

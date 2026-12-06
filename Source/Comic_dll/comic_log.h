#pragma once

// Independent Comic_dll log. It does not depend on CreatineCore's
// ENABLE_LOG setting: the file is created next to the DLL as comic_log.txt.
void ComicLogOpen(const char* directory);
void ComicLogClose();
void ComicWriteLog(const char* format, ...);

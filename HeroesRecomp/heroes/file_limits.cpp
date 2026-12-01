// Crash 15: CRI's file cache (wxfic_cache_file, sub_2F6370) opens every file on the disc at startup and keeps the
// handles in a table (3,375 files for Heroes). On Xbox kernel handles are cheap; here every guest file handle is a
// std::fstream, and the Windows C runtime allows only 512 open streams by default. Past that, opens failed with
// errno 24 ("Too many open files"), the cache stored invalid handles, and the sound bank loader (sub_26B220) parsed a
// NULL file buffer.
//
// _setmaxstdio raises the C runtime's limit (8192 is the maximum it accepts). This runs as a static initializer
// (before main), like crash_logger.cpp, so nothing else needs to call it.
// In plain terms: `static const int x = f();` at file scope calls f() once when the program loads, like top-level code
// in a Lua module.

#ifdef _WIN32
#include <cstdio>
#include <os/logger.h>

static int Heroes_RaiseStdioLimit()
{
	const int result = _setmaxstdio(8192);
	return result;
}

static const int s_heroesMaxStdio = Heroes_RaiseStdioLimit();

#endif

#pragma once

#include "user/paths.h"

static const std::string GameExecutableFile = "default.xbe";
inline std::string GetMainGameFolder() { return (GetGamePath() / "game").string(); }
inline std::string GetGameExecutable() { return GetMainGameFolder() + "/" + GameExecutableFile; }

struct FileSystem
{
    static std::filesystem::path ResolvePath(const std::string_view& path, bool checkForMods, bool logModFile = false);
};

// Heroes: the NT file kernel calls, implemented in file_system.cpp (where FileHandle lives); kernel/imports.cpp
// forwards NtCreateFile / NtWriteFile / NtQueryInformationFile here. Handles are host pointers to kernel objects.
uint32_t Heroes_NtCreateFile(uint32_t* fileHandle, uint32_t desiredAccess, uint32_t objectAttributes, uint32_t* ioStatusBlock,
    uint32_t createDisposition, uint32_t createOptions);
uint32_t Heroes_NtWriteFile(void* fileObject, const void* buffer, uint32_t length, const uint32_t* byteOffset, uint32_t* ioStatusBlock);
uint32_t Heroes_NtQueryInformationFile(void* fileObject, uint32_t* ioStatusBlock, void* info, uint32_t length, uint32_t infoClass);

/*
 * ntos_common.c — Win32 API implementation: process search, memory read/write, DLL inject
 * C — Win32 API — Release x86
 */

#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include "ntos_common.h"

#pragma comment(lib, "psapi.lib")

/* ========================================================================== */
/*  PROCESS SEARCH                                                             */
/* ========================================================================== */

unsigned int nt_find_process(const wchar_t* procName)
{
    /* Get all process list via CreateToolhelp32Snapshot */
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
        return 0;

    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(PROCESSENTRY32W);

    if (Process32FirstW(hSnapshot, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, procName) == 0) {
                CloseHandle(hSnapshot);
                return pe.th32ProcessID;
            }
        } while (Process32NextW(hSnapshot, &pe));
    }

    CloseHandle(hSnapshot);
    return 0;
}

/* ========================================================================== */
/*  MODULE SEARCH (EnumProcessModules)                                          */
/* ========================================================================== */

unsigned int nt_find_module(unsigned int pid, const wchar_t* moduleName)
{
    HANDLE hProcess = OpenProcess(
        PROCESS_QUERY_INFORMATION | PROCESS_VM_READ,
        FALSE, pid);
    if (!hProcess)
        return 0;

    HMODULE hMods[1024];
    DWORD cbNeeded;

    if (!EnumProcessModules(hProcess, hMods, sizeof(hMods), &cbNeeded)) {
        CloseHandle(hProcess);
        return 0;
    }

    unsigned int count = cbNeeded / sizeof(HMODULE);
    wchar_t szModName[MAX_PATH];

    for (unsigned int i = 0; i < count; i++) {
        if (GetModuleFileNameExW(hProcess, hMods[i], szModName, ARRAYSIZE(szModName))) {
            wchar_t baseName[MAX_PATH];
            /* Extract filename only */
            const wchar_t* lastSlash = wcsrchr(szModName, L'\\');
            if (lastSlash) {
                lastSlash++;
                if (_wcsicmp(lastSlash, moduleName) == 0) {
                    CloseHandle(hProcess);
                    return (unsigned int)(size_t)hMods[i];
                }
            }
        }
    }

    CloseHandle(hProcess);
    return 0;
}

/* ========================================================================== */
/*  MEMORY READ / WRITE                                                        */
/* ========================================================================== */

unsigned int nt_read_memory(unsigned int pid, unsigned int address, void* buffer, unsigned int size)
{
    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    SIZE_T bytesRead = 0;
    int ok = ReadProcessMemory(hProcess, (LPCVOID)(size_t)address, buffer, size, &bytesRead);
    CloseHandle(hProcess);

    return ok ? (unsigned int)bytesRead : 0;
}

int nt_write_memory(unsigned int pid, unsigned int address, const void* data, unsigned int size)
{
    HANDLE hProcess = OpenProcess(
        PROCESS_VM_WRITE | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    SIZE_T bytesWritten = 0;
    int ok = WriteProcessMemory(hProcess, (LPVOID)(size_t)address, data, size, &bytesWritten);
    CloseHandle(hProcess);

    return ok && bytesWritten == size ? 1 : 0;
}

/* ========================================================================== */
/*  DLL INJECTION (CreateRemoteThread + LoadLibraryW)                         */
/* ========================================================================== */

int nt_inject_dll(unsigned int pid, const wchar_t* dllPath)
{
    /* Step 1: Open target process with full access */
    HANDLE hProcess = OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION |
        PROCESS_VM_WRITE | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    /* Step 2: Allocate memory in target process for DLL path */
    size_t pathLen = (wcslen(dllPath) + 1) * sizeof(wchar_t);
    LPVOID remoteMem = VirtualAllocEx(hProcess, NULL, pathLen,
        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteMem) {
        CloseHandle(hProcess);
        return 0;
    }

    /* Step 3: Write DLL path to remote memory */
    SIZE_T bytesWritten;
    if (!WriteProcessMemory(hProcess, remoteMem, dllPath, pathLen, &bytesWritten)) {
        VirtualFreeEx(hProcess, remoteMem, 0, MEM_RELEASE);
        CloseHandle(hProcess);
        return 0;
    }

    /* Step 4: Resolve LoadLibraryW in kernel32.dll */
    HINSTANCE hKernel32 = GetModuleHandleW(L"kernel32.dll");
    FARPROC loadLibAddr = GetProcAddress(hKernel32, "LoadLibraryW");
    if (!loadLibAddr) {
        VirtualFreeEx(hProcess, remoteMem, 0, MEM_RELEASE);
        CloseHandle(hProcess);
        return 0;
    }

    /* Step 5: Create remote thread — this is the inject */
    HANDLE hThread = CreateRemoteThread(hProcess, NULL, 0,
        (LPTHREAD_START_ROUTINE)loadLibAddr,
        remoteMem, 0, NULL);

    if (!hThread) {
        VirtualFreeEx(hProcess, remoteMem, 0, MEM_RELEASE);
        CloseHandle(hProcess);
        return 0;
    }

    /* Step 6: Wait for DLL to finish loading */
    WaitForSingleObject(hThread, 5000);

    /* Cleanup */
    CloseHandle(hThread);
    VirtualFreeEx(hProcess, remoteMem, 0, MEM_RELEASE);
    CloseHandle(hProcess);

    return 1;
}

/* ========================================================================== */
/*  PE INFO GETTER (for post-inject patching)                                 */
/* ========================================================================== */

int nt_get_pe_info(unsigned int pid, const wchar_t* dllName, NTOS_PE_INFO* out)
{
    if (!out) return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_QUERY_INFORMATION | PROCESS_VM_READ,
        FALSE, pid);
    if (!hProcess)
        return 0;

    HMODULE hMods[1024];
    DWORD cbNeeded;

    if (!EnumProcessModules(hProcess, hMods, sizeof(hMods), &cbNeeded)) {
        CloseHandle(hProcess);
        return 0;
    }

    unsigned int count = cbNeeded / sizeof(HMODULE);
    wchar_t szModName[MAX_PATH];

    for (unsigned int i = 0; i < count; i++) {
        if (GetModuleFileNameExW(hProcess, hMods[i], szModName, ARRAYSIZE(szModName))) {
            wchar_t baseName[MAX_PATH];
            const wchar_t* lastSlash = wcsrchr(szModName, L'\\');
            if (lastSlash) {
                lastSlash++;
                if (_wcsicmp(lastSlash, dllName) == 0) {
                    out->base = (unsigned int)(size_t)hMods[i];
                    /* Get section size from PE header */
                    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hMods[i];
                    if (dos->e_magic == IMAGE_DOS_MAGIC) {
                        PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((BYTE*)hMods[i] + dos->e_lfanew);
                        out->size = nt->OptionalHeader.SizeOfImage;
                    }
                    CloseHandle(hProcess);
                    return 1;
                }
            }
        }
    }

    CloseHandle(hProcess);
    return 0;
}

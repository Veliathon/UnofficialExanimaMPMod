#include "heal_common.h"
#include <tlhelp32.h>
#include <set>
#include <string>

namespace {

heal::Log g_log;

struct ProcessInfo {
    DWORD pid;
    std::wstring name;
};

std::vector<ProcessInfo> list_processes() {
    std::vector<ProcessInfo> out;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            out.push_back({entry.th32ProcessID, entry.szExeFile});
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return out;
}

bool module_loaded(DWORD pid, const wchar_t* module_name) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szModule, module_name) == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

bool process_alive(DWORD pid) {
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    DWORD code = 0;
    bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
}

bool inject_dll(DWORD pid, const std::filesystem::path& dll_path) {
    const std::wstring path = dll_path.wstring();
    const size_t bytes = (path.size() + 1) * sizeof(wchar_t);

    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                 PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                                 FALSE, pid);
    if (!process) {
        char line[192]{};
        std::snprintf(line, sizeof(line), "OpenProcess failed: %lu", GetLastError());
        g_log.write(line);
        return false;
    }

    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        g_log.write("VirtualAllocEx failed");
        CloseHandle(process);
        return false;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(process, remote, path.c_str(), bytes, &written) || written != bytes) {
        g_log.write("WriteProcessMemory failed");
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        CloseHandle(process);
        return false;
    }

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    auto load_library = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(kernel32, "LoadLibraryW"));
    if (!load_library) {
        g_log.write("GetProcAddress(LoadLibraryW) failed");
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        CloseHandle(process);
        return false;
    }

    HANDLE thread = CreateRemoteThread(process, nullptr, 0, load_library, remote, 0, nullptr);
    if (!thread) {
        g_log.write("CreateRemoteThread failed");
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        CloseHandle(process);
        return false;
    }

    DWORD wait = WaitForSingleObject(thread, 15000);
    DWORD module = 0;
    bool ok = wait == WAIT_OBJECT_0 && GetExitCodeThread(thread, &module) && module != 0;
    CloseHandle(thread);
    VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    CloseHandle(process);

    if (!ok) {
        g_log.write("LoadLibraryW in the game process failed");
        return false;
    }
    return true;
}

bool wait_ready(DWORD pid, DWORD timeout_ms) {
    wchar_t event_name[96]{};
    std::swprintf(event_name, 96, L"Local\\ExanimaHealReady-%lu", pid);
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    while (GetTickCount64() < deadline) {
        HANDLE ready = OpenEventW(SYNCHRONIZE, FALSE, event_name);
        if (ready) {
            DWORD wait = WaitForSingleObject(ready, static_cast<DWORD>(deadline - GetTickCount64()));
            CloseHandle(ready);
            return wait == WAIT_OBJECT_0;
        }
        Sleep(50);
    }
    return false;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    bool coop = false;
    DWORD timeout_ms = 90000;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--coop") == 0) coop = true;
        else if (_wcsicmp(argv[i], L"--timeout") == 0 && i + 1 < argc) timeout_ms = static_cast<DWORD>(_wtoi(argv[++i]));
    }

    g_log.open(heal::appdata_dir() / L"watcher.log");
    g_log.write("watcher started");

    const std::filesystem::path dir = heal::module_dir(nullptr);
    const std::filesystem::path dll = dir / L"heal_spell.dll";
    if (!std::filesystem::exists(dll)) {
        g_log.write("heal_spell.dll not found beside watcher: " + heal::to_utf8(dll.wstring()));
        return 1;
    }

    std::set<DWORD> ignored;
    for (const ProcessInfo& process : list_processes()) {
        if (_wcsicmp(process.name.c_str(), L"Exanima.exe") == 0) ignored.insert(process.pid);
    }

    const ULONGLONG start = GetTickCount64();
    DWORD pid = 0;
    while (GetTickCount64() - start < timeout_ms) {
        for (const ProcessInfo& process : list_processes()) {
            if (_wcsicmp(process.name.c_str(), L"Exanima.exe") == 0 && ignored.find(process.pid) == ignored.end()) {
                pid = process.pid;
                break;
            }
        }
        if (pid) break;
        Sleep(250);
    }

    if (!pid) {
        g_log.write("Exanima.exe did not appear before timeout");
        return 2;
    }

    {
        char line[128]{};
        std::snprintf(line, sizeof(line), "found Exanima.exe pid=%lu", pid);
        g_log.write(line);
    }

    if (coop) {
        const ULONGLONG coop_start = GetTickCount64();
        while (GetTickCount64() - coop_start < 20000) {
            if (!process_alive(pid)) {
                g_log.write("Exanima.exe exited before co-op loaded");
                return 3;
            }
            if (module_loaded(pid, L"exanima_coop.dll")) break;
            Sleep(250);
        }
        if (!module_loaded(pid, L"exanima_coop.dll")) {
            g_log.write("exanima_coop.dll did not load; refusing injection");
            return 3;
        }
        g_log.write("exanima_coop.dll loaded");
    }

    if (module_loaded(pid, L"heal_spell.dll")) {
        g_log.write("heal_spell.dll already loaded");
        return 0;
    }

    if (!inject_dll(pid, dll)) {
        g_log.write("injection failed");
        return 4;
    }
    g_log.write("heal_spell.dll injected");

    if (!wait_ready(pid, 15000)) {
        g_log.write("heal_spell.dll did not signal readiness");
        return 5;
    }

    g_log.write("READY");
    return 0;
}

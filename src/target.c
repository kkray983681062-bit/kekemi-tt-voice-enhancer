#define WIN32_LEAN_AND_MEAN
#include "target.h"
#include "window_link.h"
#include <tlhelp32.h>
#include <string.h>
#include <wchar.h>

const wchar_t *tt_edition_executable(TTEdition edition) {
#ifdef TT_FAKE_TARGET
    return edition == TT_EDITION_ENTERTAINMENT ? L"TTEntertainmentTest.exe" : L"TTVoiceTest.exe";
#else
    return edition == TT_EDITION_ENTERTAINMENT ? L"TT语音娱乐版.exe" : L"TTVoice.exe";
#endif
}

static HANDLE module_snapshot(DWORD pid) {
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 4; ++attempt) {
        snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snapshot != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
        Sleep(30);
    }
    return snapshot;
}

BOOL tt_same_process(HANDLE process, const TTTarget *target) {
    FILETIME created, exited, kernel, user;
    return process && target && GetProcessTimes(process, &created, &exited, &kernel, &user) &&
           CompareFileTime(&created, &target->created) == 0;
}

static void record_unavailable(TTInstanceList *list, DWORD pid) {
    if (!list) return;
    list->incomplete = TRUE;
    if (list->unavailable_count < TT_MAX_INSTANCES)
        list->unavailable[list->unavailable_count++] = pid;
}

typedef struct {
    TTTree *tree;
    ATOM visible_classes[TT_MAX_INSTANCES];
    unsigned count;
    BOOL hidden_pass;
} TTWindows;

static BOOL CALLBACK mark_tt_window(HWND window, LPARAM context) {
    TTWindows *windows=(TTWindows *)context;
    TTTree *tree=windows->tree;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    int k = tt_node(tree, pid);
    if (k < 0 || GetWindow(window,GW_OWNER)) return TRUE;
    LONG_PTR ext=GetWindowLongPtrW(window,GWL_EXSTYLE);
    if (ext & WS_EX_TOOLWINDOW) return TRUE;
    BOOL visible=IsWindowVisible(window);
    if (!!visible == !!windows->hidden_pass) return TRUE;
    ATOM cls=(ATOM)GetClassLongPtrW(window,GCW_ATOM);
    if (visible) {
        tree->node[k].visible=TRUE;
        if (cls && windows->count<TT_MAX_INSTANCES) windows->visible_classes[windows->count++]=cls;
    } else {
        /* Hidden SDK event sinks can have full captions, menus and even a
           screen-sized frame. A caption alone does not identify a client. */
        if (ext & WS_EX_APPWINDOW) tree->node[k].hidden_main=TRUE;
        for (unsigned i=0; cls && i<windows->count; ++i)
            if (windows->visible_classes[i]==cls) tree->node[k].hidden_main=TRUE;
    }
    return TRUE;
}

static TTTargetCode scan(TTEdition edition, const TTInstance *selected, TTInstanceList *list,
                         TTTarget *target, DWORD *system_error) {
    if (!target || edition < TT_EDITION_GAME || edition >= TT_EDITION_COUNT) return TT_TARGET_SYSTEM;
    memset(target, 0, sizeof(*target));
    if (system_error) *system_error = 0;
    DWORD session;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return TT_TARGET_SYSTEM;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        if (system_error) *system_error = GetLastError();
        return TT_TARGET_SYSTEM;
    }
    PROCESSENTRY32W entry;
    memset(&entry, 0, sizeof(entry)); entry.dwSize = sizeof(entry);
    TTTree tree;
    tree.count = 0;
    unsigned processes = 0, engines = 0;
    BOOL inaccessible = FALSE;
    DWORD last_error = 0;
    if (Process32FirstW(snapshot, &entry)) do {
        if (_wcsicmp(entry.szExeFile, tt_edition_executable(edition)) != 0) continue;
        if (selected && selected->pid != entry.th32ProcessID) continue;
        DWORD owner_session;
        if (!ProcessIdToSessionId(entry.th32ProcessID, &owner_session)) {
            record_unavailable(list, entry.th32ProcessID);
            continue;
        }
        if (owner_session != session) continue;
        ++processes;
        HANDLE modules = module_snapshot(entry.th32ProcessID);
        if (modules == INVALID_HANDLE_VALUE) {
            last_error = GetLastError();
            /* A process that already exited cannot be the selected audio engine. */
            if (last_error != ERROR_INVALID_PARAMETER && last_error != ERROR_NOT_FOUND) {
                record_unavailable(list, entry.th32ProcessID);
                inaccessible = TRUE;
            }
            continue;
        }
        MODULEENTRY32W module;
        memset(&module, 0, sizeof(module)); module.dwSize = sizeof(module);
        BOOL found = FALSE;
        if (Module32FirstW(modules, &module)) do {
            if (_wcsicmp(module.szModule, L"ZegoExpressEngine.dll") == 0) { found = TRUE; break; }
        } while (Module32NextW(modules, &module));
        DWORD module_error = found ? ERROR_SUCCESS : GetLastError();
        CloseHandle(modules);
        if (!found && module_error != ERROR_NO_MORE_FILES) {
            record_unavailable(list, entry.th32ProcessID);
            inaccessible = TRUE;
            last_error = module_error;
            continue;
        }
        if (!found && !list) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) {
            last_error = GetLastError();
            inaccessible = TRUE;
            record_unavailable(list, entry.th32ProcessID);
            continue;
        }
        FILETIME created, exited, kernel, user;
        BOOL have_time = GetProcessTimes(process, &created, &exited, &kernel, &user);
        if (!have_time) last_error = GetLastError();
        CloseHandle(process);
        if (!have_time) { inaccessible = TRUE; record_unavailable(list, entry.th32ProcessID); continue; }
        if (list) {
            if (tree.count < TT_TREE_CAP)
                tree.node[tree.count++] = (TTNode){{entry.th32ProcessID, created}, entry.th32ParentProcessID, FALSE, FALSE};
            else list->incomplete = TRUE;
        }
        if (!found) continue;
        if (selected && CompareFileTime(&created, &selected->created) != 0) {
            CloseHandle(snapshot);
            return TT_TARGET_NOT_RUNNING;
        }
        if (list) {
            if (list->count < TT_MAX_INSTANCES)
                list->rows[list->count++] = (TTInstance){entry.th32ProcessID, created};
            else list->incomplete = TRUE;
        }
        ++engines;
        if (engines == 1) {
            target->pid = entry.th32ProcessID;
            target->engine_base = (uintptr_t)module.modBaseAddr;
            target->engine_size = module.modBaseSize;
            target->created = created;
            wcsncpy(target->engine_path, module.szExePath, MAX_PATH - 1);
            target->engine_path[MAX_PATH - 1] = 0;
        }
    } while (Process32NextW(snapshot, &entry));
    DWORD enumeration_error = GetLastError();
    CloseHandle(snapshot);
    if (enumeration_error != ERROR_NO_MORE_FILES) {
        if (system_error) *system_error = enumeration_error;
        return TT_TARGET_SYSTEM;
    }
    if (list) {
        list->processes = processes;
        if (inaccessible || tree.count != processes) list->incomplete = TRUE;
        if (list->count) {
            TTWindows windows={.tree=&tree};
            if (!EnumWindows(mark_tt_window, (LPARAM)&windows)) list->incomplete = TRUE;
            windows.hidden_pass=TRUE;
            if (!EnumWindows(mark_tt_window, (LPARAM)&windows)) list->incomplete = TRUE;
            tt_link_windows(&tree, list);
        }
    }
    if (engines > 1) return TT_TARGET_MULTIPLE;
    if (inaccessible) {
        if (system_error) *system_error = last_error;
        return TT_TARGET_ACCESS;
    }
    if (engines == 1) return TT_TARGET_FOUND;
    return processes ? TT_TARGET_NO_ENGINE : TT_TARGET_NOT_RUNNING;
}

TTTargetCode tt_list_instances(TTEdition edition, TTInstanceList *list) {
    if (!list) return TT_TARGET_SYSTEM;
    memset(list, 0, sizeof(*list));
    TTTarget unused;
    TTTargetCode code = scan(edition, NULL, list, &unused, NULL);
    if (code == TT_TARGET_SYSTEM || code == TT_TARGET_ACCESS) list->incomplete = TRUE;
    return code;
}

TTTargetCode tt_resolve_instance(TTEdition edition, const TTInstance *selected,
                                 TTTarget *target, DWORD *system_error) {
    return scan(edition, selected, NULL, target, system_error);
}

TTTargetCode tt_find_target(TTEdition edition, TTTarget *target, DWORD *system_error) {
    return tt_resolve_instance(edition, NULL, target, system_error);
}

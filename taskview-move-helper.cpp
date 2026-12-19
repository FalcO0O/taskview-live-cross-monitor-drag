#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#include <windows.h>
#include <sddl.h>
#include <strsafe.h>
#include <stdint.h>

static constexpr uint32_t kProtoMagic = 0x54564D48u;  // "TVMH"
static constexpr uint32_t kProtoVersion = 1u;

static constexpr uint32_t kFlagMaximized = 1u << 0;
static constexpr uint32_t kFlagMinimized = 1u << 1;

struct MoveElevatedRequest {
    uint32_t magic;
    uint32_t version;
    uint64_t hwnd;
    uint64_t srcMonitor;
    uint64_t dstMonitor;
    int32_t tx;
    int32_t ty;
    int32_t tw;
    int32_t th;
    uint32_t flags;
    uint32_t reserved;
};

struct MoveElevatedResponse {
    uint32_t magic;
    uint32_t version;
    int32_t ok;
    uint32_t win32Error;
    int32_t dstMatch;
};

static LONG ClampLong(LONG value, LONG lower, LONG upper) {
    if (value < lower) return lower;
    if (value > upper) return upper;
    return value;
}

static bool IsCurrentProcessElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elev = {};
    DWORD retLen = 0;
    BOOL ok = GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &retLen);
    CloseHandle(token);
    return ok && elev.TokenIsElevated != 0;
}

static bool BuildPipeSecurityAttributes(SECURITY_ATTRIBUTES* sa, PSECURITY_DESCRIPTOR* outSd) {
    *outSd = nullptr;
    sa->nLength = sizeof(*sa);
    sa->bInheritHandle = FALSE;
    sa->lpSecurityDescriptor = nullptr;

    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;

    DWORD len = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &len);
    if (!len) { CloseHandle(token); return false; }

    BYTE* buf = static_cast<BYTE*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, len));
    if (!buf) { CloseHandle(token); return false; }

    bool ok = false;
    LPWSTR sidStr = nullptr;
    if (GetTokenInformation(token, TokenUser, buf, len, &len)) {
        auto* tu = reinterpret_cast<TOKEN_USER*>(buf);
        if (ConvertSidToStringSidW(tu->User.Sid, &sidStr) && sidStr) {
            // Allow SYSTEM, Administrators, and ONLY the current user (at Medium integrity) to connect.
            WCHAR sddl[256] = {};
            if (SUCCEEDED(StringCchPrintfW(
                    sddl, ARRAYSIZE(sddl),
                    L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;%s)S:(ML;;NW;;;ME)", sidStr))) {
                PSECURITY_DESCRIPTOR sd = nullptr;
                if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
                        sddl, SDDL_REVISION_1, &sd, nullptr)) {
                    sa->lpSecurityDescriptor = sd;
                    *outSd = sd;
                    ok = true;
                }
            }
        }
    }
    if (sidStr) LocalFree(sidStr);
    HeapFree(GetProcessHeap(), 0, buf);
    CloseHandle(token);
    return ok;
}

static bool IsClientExplorer(HANDLE pipe, DWORD helperSessionId) {
    ULONG clientPid = 0;
    if (!GetNamedPipeClientProcessId(pipe, &clientPid) || !clientPid) return false;

    DWORD clientSession = 0;
    if (!ProcessIdToSessionId(clientPid, &clientSession) || clientSession != helperSessionId) {
        return false;
    }

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, clientPid);
    if (!proc) return false;

    WCHAR clientPath[MAX_PATH] = {};
    DWORD pathLen = ARRAYSIZE(clientPath);
    BOOL gotPath = QueryFullProcessImageNameW(proc, 0, clientPath, &pathLen);
    CloseHandle(proc);
    if (!gotPath) return false;

    WCHAR expectedPath[MAX_PATH] = {};
    UINT winDirLen = GetWindowsDirectoryW(expectedPath, ARRAYSIZE(expectedPath));
    if (!winDirLen || winDirLen >= ARRAYSIZE(expectedPath) - 16) return false;
    if (FAILED(StringCchCatW(expectedPath, ARRAYSIZE(expectedPath), L"\\explorer.exe"))) return false;

    return lstrcmpiW(clientPath, expectedPath) == 0;
}

static MoveElevatedResponse HandleMoveRequest(const MoveElevatedRequest& req) {
    MoveElevatedResponse resp = {kProtoMagic, kProtoVersion, 0, ERROR_INVALID_PARAMETER, 0};
    if (req.magic != kProtoMagic || req.version != kProtoVersion) return resp;

    HWND hwnd = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(req.hwnd));
    HMONITOR dstMon = reinterpret_cast<HMONITOR>(static_cast<ULONG_PTR>(req.dstMonitor));
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER)) {
        resp.win32Error = ERROR_INVALID_WINDOW_HANDLE;
        return resp;
    }

    WCHAR cls[80] = {};
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    if (lstrcmpW(cls, L"XamlExplorerHostIslandWindow") == 0) {
        resp.win32Error = ERROR_ACCESS_DENIED;
        return resp;
    }

    MONITORINFO dst = {};
    dst.cbSize = sizeof(dst);
    if (!dstMon || !GetMonitorInfoW(dstMon, &dst)) {
        resp.win32Error = ERROR_INVALID_PARAMETER;
        return resp;
    }

    const RECT& dw = dst.rcWork;
    const LONG dstW = dw.right - dw.left;
    const LONG dstH = dw.bottom - dw.top;
    if (dstW < 100 || dstH < 100) {
        resp.win32Error = ERROR_INVALID_PARAMETER;
        return resp;
    }

    const LONG tw = ClampLong(req.tw, 100, dstW);
    const LONG th = ClampLong(req.th, 50, dstH);
    const LONG tx = ClampLong(req.tx, dw.left, dw.right - tw);
    const LONG ty = ClampLong(req.ty, dw.top, dw.bottom - th);

    WINDOWPLACEMENT wp = {};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(hwnd, &wp)) {
        resp.win32Error = GetLastError();
        return resp;
    }

    const bool minimized = (req.flags & kFlagMinimized) != 0 ||
                           wp.showCmd == SW_SHOWMINIMIZED || IsIconic(hwnd);
    if (minimized) {
        wp.rcNormalPosition = {tx, ty, tx + tw, ty + th};
        wp.showCmd = SW_SHOWMINIMIZED;
        SetLastError(0);
        BOOL ok = SetWindowPlacement(hwnd, &wp);
        resp.win32Error = ok ? 0 : GetLastError();
        resp.ok = ok ? 1 : 0;
        resp.dstMatch = (MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL) == dstMon) ? 1 : 0;
        return resp;
    }

    const bool maximized = (req.flags & kFlagMaximized) != 0 || IsZoomed(hwnd);
    bool restored = false;
    if (maximized) {
        SetLastError(0);
        ShowWindow(hwnd, SW_RESTORE);
        for (int i = 0; i < 10 && IsZoomed(hwnd); ++i) Sleep(15);
        restored = !IsZoomed(hwnd);
        if (!restored) {
            resp.win32Error = GetLastError();
            if (!resp.win32Error) resp.win32Error = ERROR_ACCESS_DENIED;
            return resp;
        }
    }

    const UINT flags = SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER;
    SetLastError(0);
    BOOL ok = SetWindowPos(hwnd, nullptr, tx, ty, tw, th, flags);
    DWORD err = ok ? 0 : GetLastError();

    if (ok && !maximized) {
        RECT after = {};
        if (GetWindowRect(hwnd, &after)) {
            const LONG aw = after.right - after.left;
            const LONG ah = after.bottom - after.top;
            if (aw - tw > 3 || tw - aw > 3 || ah - th > 3 || th - ah > 3 ||
                after.left - tx > 3 || tx - after.left > 3 ||
                after.top - ty > 3 || ty - after.top > 3) {
                SetWindowPos(hwnd, nullptr, tx, ty, tw, th, flags);
            }
        }
    }

    if (maximized && restored) {
        ShowWindow(hwnd, SW_MAXIMIZE);
    }

    HMONITOR now = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
    if (ok && now != dstMon) {
        for (int i = 0; i < 6 && now != dstMon; ++i) {
            Sleep(20);
            now = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
        }
    }

    resp.ok = ok ? 1 : 0;
    resp.win32Error = err;
    resp.dstMatch = (now == dstMon) ? 1 : 0;
    return resp;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    DWORD sessionId = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &sessionId);

    WCHAR mutexName[128] = {};
    StringCchPrintfW(mutexName, ARRAYSIZE(mutexName), L"Local\\TaskViewLiveMoveHelper_%lu", sessionId);
    HANDLE mutex = CreateMutexW(nullptr, TRUE, mutexName);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    if (!IsCurrentProcessElevated()) {
        CloseHandle(mutex);
        return 1;
    }

    WCHAR pipeName[128] = {};
    StringCchPrintfW(pipeName, ARRAYSIZE(pipeName),
                     L"\\\\.\\pipe\\TaskViewLiveMoveHelper_%lu", sessionId);

    SECURITY_ATTRIBUTES sa = {};
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!BuildPipeSecurityAttributes(&sa, &sd)) {
        CloseHandle(mutex);
        return 2;
    }

    while (true) {
        HANDLE pipe = CreateNamedPipeW(
            pipeName,
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1,
            sizeof(MoveElevatedResponse),
            sizeof(MoveElevatedRequest),
            0,
            &sa);
        if (pipe == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }

        BOOL connected = ConnectNamedPipe(pipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
        if (connected && IsClientExplorer(pipe, sessionId)) {
            MoveElevatedRequest req = {};
            DWORD read = 0;
            if (ReadFile(pipe, &req, sizeof(req), &read, nullptr) && read == sizeof(req)) {
                MoveElevatedResponse resp = HandleMoveRequest(req);
                DWORD written = 0;
                WriteFile(pipe, &resp, sizeof(resp), &written, nullptr);
                FlushFileBuffers(pipe);
            }
        }
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }

    if (sd) LocalFree(sd);
    CloseHandle(mutex);
    return 0;
}

// Native low-overhead Windows notification-area host. The sampler and view
// model stay in Blood. No GPU, webview, background service or driver needed.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdlib.h>

enum { QUIT=1, PAUSE, RESCAN, INTERVAL, SWITCH_VIEW, RESET_STATS, COPY_TEXT, HIDE_PANEL };
static const UINT TRAY_MSG = WM_APP + 25;
static struct {
    HWND window, header, text, buttons[9];
    HFONT body_font, heading_font;
    HBRUSH surface;
    NOTIFYICONDATAW icon;
    UINT taskbar_created;
    int action;
    unsigned alerts;
    BOOL installed, inventory, paused;
} panel;

static void restore_panel(void) {
    ShowWindow(panel.window, SW_RESTORE);
    SetForegroundWindow(panel.window);
    panel.action = 9; // refresh the text even if sampling is paused
}

static void add_icon(void) {
    panel.icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    panel.installed = Shell_NotifyIconW(NIM_ADD, &panel.icon);
    if (!panel.installed) restore_panel();
}

static void tray_menu(void) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, 9, L"Show bhwinfo");
    AppendMenuW(menu, MF_STRING, PAUSE, panel.paused ? L"Resume" : L"Pause");
    AppendMenuW(menu, MF_STRING, RESCAN, L"Rescan devices");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, QUIT, L"Exit");
    POINT p = {0};
    GetCursorPos(&p);
    SetForegroundWindow(panel.window);
    UINT action = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, panel.window, NULL);
    if (action == 9) restore_panel();
    else if (action) panel.action = (int)action;
    DestroyMenu(menu);
    PostMessageW(panel.window, WM_NULL, 0, 0);
}

static LRESULT CALLBACK panel_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == TRAY_MSG) {
        if (lp == WM_LBUTTONUP || lp == NIN_BALLOONUSERCLICK) restore_panel();
        if (lp == WM_RBUTTONUP) tray_menu();
        return 0;
    }
    if (panel.taskbar_created && msg == panel.taskbar_created) {
        add_icon();
        return 0;
    }
    switch (msg) {
    case WM_CLOSE:
        panel.action = QUIT;
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = 784;
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = 340;
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED && panel.installed) ShowWindow(w, SW_HIDE);
        else if (panel.text) {
            MoveWindow(panel.header, 20, 14, LOWORD(lp)-40, 36, TRUE);
            MoveWindow(panel.text, 20, 108, LOWORD(lp)-40, HIWORD(lp)-128, TRUE);
        }
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == HIDE_PANEL && panel.installed) ShowWindow(w, SW_HIDE);
        else if (id == COPY_TEXT) {
            SendMessageW(panel.text, EM_SETSEL, 0, -1);
            SendMessageW(panel.text, WM_COPY, 0, 0);
            SendMessageW(panel.text, EM_SETSEL, (WPARAM)-1, 0);
        } else if (id >= QUIT && id <= RESET_STATS) {
            if (id == SWITCH_VIEW) {
                panel.inventory = !panel.inventory;
                SetWindowTextW(panel.buttons[id], panel.inventory ? L"Sensors" : L"Inventory");
                SendMessageW(panel.text, EM_LINESCROLL, 0, -GetWindowTextLengthW(panel.text));
            }
            panel.action = id;
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        SetBkColor((HDC)wp, RGB(16,16,21));
        SetTextColor((HDC)wp, (HWND)lp == panel.header ? RGB(255,98,86) : RGB(232,231,238));
        return (LRESULT)panel.surface;
    }
    return DefWindowProcW(w,msg,wp,lp);
}

void bhwinfo_win_panel_close(void) {
    if (panel.installed) Shell_NotifyIconW(NIM_DELETE, &panel.icon);
    if (panel.window) DestroyWindow(panel.window);
    UnregisterClassW(L"BhwinfoMonitor", GetModuleHandleW(NULL));
    if (panel.body_font) DeleteObject(panel.body_font);
    if (panel.heading_font) DeleteObject(panel.heading_font);
    if (panel.surface) DeleteObject(panel.surface);
    ZeroMemory(&panel, sizeof(panel));
}

uint64_t bhwinfo_win_panel_open(uint64_t hidden) {
    HINSTANCE h = GetModuleHandleW(NULL);
    panel.surface = CreateSolidBrush(RGB(16,16,21));
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = panel_proc;
    wc.lpszClassName = L"BhwinfoMonitor";
    wc.hInstance = h;
    wc.hbrBackground = panel.surface;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(h, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL,MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc)) goto fail;
    panel.window = CreateWindowExW(0, wc.lpszClassName, L"bhwinfo  /  Sensor panel",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        1000, 664, NULL, NULL, h, NULL);
    if (!panel.window) goto fail;
    panel.body_font = CreateFontW(-16,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
    panel.heading_font = CreateFontW(-23,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    panel.header = CreateWindowExW(0,L"STATIC",L"bhwinfo",WS_VISIBLE|WS_CHILD|SS_NOPREFIX,
        20,14,930,36,panel.window,NULL,h,NULL);
    panel.text = CreateWindowExW(0,L"EDIT",L"",WS_VISIBLE|WS_CHILD|WS_VSCROLL|WS_HSCROLL|
        ES_MULTILINE|ES_AUTOVSCROLL|ES_AUTOHSCROLL|ES_READONLY|ES_NOHIDESEL,20,108,930,478,panel.window,NULL,h,NULL);
    if (!panel.text || !panel.header) goto fail;
    SendMessageW(panel.text,WM_SETFONT,(WPARAM)panel.body_font,FALSE);
    SendMessageW(panel.header,WM_SETFONT,(WPARAM)panel.heading_font,FALSE);
    const wchar_t *labels[] = {L"Pause",L"Rescan",L"Interval",L"Inventory",L"Reset",L"Copy",L"To tray"};
    for (int i=0; i<7; ++i) {
        int id = PAUSE + i;
        panel.buttons[id] = CreateWindowExW(0,L"BUTTON",labels[i],WS_VISIBLE|WS_CHILD|WS_TABSTOP,
            20+i*104,56,98,34,panel.window,(HMENU)(INT_PTR)id,h,NULL);
        SendMessageW(panel.buttons[id],WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),FALSE);
    }
    RECT rc;
    GetClientRect(panel.window, &rc);
    SendMessageW(panel.window,WM_SIZE,SIZE_RESTORED,MAKELPARAM(rc.right,rc.bottom));
    panel.icon.cbSize = sizeof(panel.icon);
    panel.icon.hWnd = panel.window;
    panel.icon.uID = 1;
    panel.icon.hIcon = wc.hIcon;
    panel.icon.uCallbackMessage = TRAY_MSG;
    panel.taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    add_icon();
    if (!hidden || !panel.installed) restore_panel();
    return 1;
fail:
    bhwinfo_win_panel_close();
    return 0;
}

static void set_utf8(HWND control, const uint8_t *bytes, size_t len) {
    if (!bytes || !len || len > 16*1024*1024) return;
    wchar_t *wide = malloc((len+1)*sizeof(*wide));
    if (!wide) return;
    int n = MultiByteToWideChar(CP_UTF8,0,(const char *)bytes,(int)len,wide,(int)len);
    wide[n] = 0;
    SetWindowTextW(control,wide);
    free(wide);
}

void bhwinfo_win_panel_show(const uint8_t *summary, size_t summary_len,
                            const uint8_t *body, size_t body_len, uint64_t flags) {
    panel.paused = (flags & 8) != 0;
    SetWindowTextW(panel.buttons[PAUSE], panel.paused ? L"Resume" : L"Pause");
    set_utf8(panel.header,summary,summary_len);
    unsigned active = (unsigned)flags & 7u;
    if (panel.installed) {
        GetWindowTextW(panel.header,panel.icon.szTip,ARRAYSIZE(panel.icon.szTip));
        panel.icon.uFlags = NIF_TIP;
        if (active & ~panel.alerts) {
            panel.icon.uFlags |= NIF_INFO;
            lstrcpynW(panel.icon.szInfoTitle,L"bhwinfo  /  Limit reached",ARRAYSIZE(panel.icon.szInfoTitle));
            lstrcpynW(panel.icon.szInfo,panel.icon.szTip,ARRAYSIZE(panel.icon.szInfo));
            panel.icon.dwInfoFlags = NIIF_WARNING;
        }
        Shell_NotifyIconW(NIM_MODIFY, &panel.icon);
    }
    panel.alerts = active;
    if (body_len && IsWindowVisible(panel.window)) {
        LRESULT first = SendMessageW(panel.text, EM_GETFIRSTVISIBLELINE, 0, 0);
        DWORD start = 0, end = 0;
        SendMessageW(panel.text, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
        SendMessageW(panel.text, WM_SETREDRAW, FALSE, 0);
        set_utf8(panel.text,body,body_len);
        SendMessageW(panel.text, EM_SETSEL,start,end);
        SendMessageW(panel.text, EM_LINESCROLL,0,first - SendMessageW(panel.text, EM_GETFIRSTVISIBLELINE, 0, 0));
        SendMessageW(panel.text, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(panel.text,NULL,FALSE);
    }
}

uint64_t bhwinfo_win_panel_poll(uint64_t ms) {
    ULONGLONG deadline = GetTickCount64() + ms;
    MSG msg;
    while (!panel.action) {
        while (!panel.action && PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
            if (msg.message == WM_QUIT) { panel.action = QUIT; break; }
            if (!IsDialogMessageW(panel.window,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        }
        ULONGLONG now = GetTickCount64();
        if (panel.action || now >= deadline) break;
        MsgWaitForMultipleObjectsEx(0,NULL,(DWORD)(deadline-now),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    int action = panel.action;
    panel.action = 0;
    return (uint64_t)action + (IsWindowVisible(panel.window) ? 0 : 256);
}

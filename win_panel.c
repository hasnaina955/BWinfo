// Native low-overhead Windows notification-area host. The sampler and view
// model stay in Blood. No GPU, webview, background service or driver needed.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

enum { QUIT=1, PAUSE, RESCAN, INTERVAL, SWITCH_VIEW, RESET_STATS, COPY_TEXT, HIDE_PANEL, SHOW_PANEL, HELPER };
static const UINT TRAY_MSG = WM_APP + 25;
static struct {
    HWND window, header, text, table, status, buttons[11];
    HFONT body_font, heading_font, ui_font;
    HBRUSH surface;
    NOTIFYICONDATAW icon;
    UINT taskbar_created;
    int action;
    unsigned alerts;
    BOOL installed, inventory, paused, bundled;
} panel;

static void layout_panel(int width, int height) {
    if (!panel.table) return;
    int row = panel.bundled ? 136 : 100;
    MoveWindow(panel.header, 20, 13, width-40, 34, TRUE);
    MoveWindow(panel.status, 20, 56, width-260, 26, TRUE);
    MoveWindow(panel.buttons[HELPER], width-224, 48, 204, 34, TRUE);
    int step = (width-32)/7;
    for (int i=0; i<7; i++)
        MoveWindow(panel.buttons[PAUSE+i], 20+i*step, row-44, step-8, 32, TRUE);
    MoveWindow(panel.text, 20, row, width-40, height-row-18, TRUE);
    MoveWindow(panel.table, 20, row, width-40, height-row-18, TRUE);
    int stat = width >= 940 ? 112 : 88, current = width >= 940 ? 190 : 152;
    ListView_SetColumnWidth(panel.table, 0, width-44-GetSystemMetrics(SM_CXVSCROLL)-3*stat-current);
    ListView_SetColumnWidth(panel.table, 1, current);
    for (int i=2; i<5; i++) ListView_SetColumnWidth(panel.table, i, stat);
}

static void draw_button(DRAWITEMSTRUCT *item) {
    wchar_t name[64];
    GetWindowTextW(item->hwndItem, name, ARRAYSIZE(name));
    BOOL primary = item->CtlID == HELPER;
    BOOL down = (item->itemState & ODS_SELECTED) != 0;
    SetDCBrushColor(item->hDC, primary ? (down ? RGB(150,39,36) : RGB(190,49,42))
        : (down ? RGB(65,65,76) : RGB(42,42,51)));
    FillRect(item->hDC, &item->rcItem, GetStockObject(DC_BRUSH));
    SetBkMode(item->hDC, TRANSPARENT);
    SetTextColor(item->hDC, RGB(249,249,250));
    DrawTextW(item->hDC, name, -1, &item->rcItem, DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    if (item->itemState & ODS_FOCUS) DrawFocusRect(item->hDC, &item->rcItem);
}

static LRESULT draw_table(NMCUSTOMDRAW *draw) {
    if (draw->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (draw->hdr.hwndFrom == panel.table) {
        NMLVCUSTOMDRAW *item = (NMLVCUSTOMDRAW *)draw;
        if (draw->dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
        if (draw->dwDrawStage == (CDDS_ITEMPREPAINT|CDDS_SUBITEM)) {
            item->clrTextBk = (draw->dwItemSpec & 1) ? RGB(28,28,35) : RGB(22,22,28);
            item->clrText = item->iSubItem == 1 ? RGB(117,222,185) :
                item->iSubItem == 0 ? RGB(241,241,245) : RGB(191,191,205);
        }
    } else if (draw->hdr.hwndFrom == ListView_GetHeader(panel.table) && draw->dwDrawStage == CDDS_ITEMPREPAINT) {
        wchar_t name[48] = {0};
        LVCOLUMNW col = {0};
        col.mask = LVCF_TEXT;
        col.pszText = name;
        col.cchTextMax = ARRAYSIZE(name);
        SendMessageW(panel.table, LVM_GETCOLUMNW, draw->dwItemSpec, (LPARAM)&col);
        RECT rect = draw->rc;
        SetDCBrushColor(draw->hdc, RGB(42,42,51));
        FillRect(draw->hdc, &rect, GetStockObject(DC_BRUSH));
        SetBkMode(draw->hdc, TRANSPARENT);
        SetTextColor(draw->hdc, RGB(223,223,232));
        InflateRect(&rect, -6, 0);
        DrawTextW(draw->hdc, name, -1, &rect, DT_SINGLELINE|DT_VCENTER|(draw->dwItemSpec ? DT_RIGHT : DT_LEFT));
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_DODEFAULT;
}

// Header notifications go to the list control, not the top-level window.
static LRESULT CALLBACK table_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                  UINT_PTR id, DWORD_PTR ref) {
    (void)ref;
    if (msg == WM_NOTIFY && ((NMHDR *)lp)->code == NM_CUSTOMDRAW &&
        ((NMHDR *)lp)->hwndFrom == ListView_GetHeader(h))
        return draw_table((NMCUSTOMDRAW *)lp);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, table_proc, id);
    return DefSubclassProc(h, msg, wp, lp);
}

static void restore_panel(void) {
    ShowWindow(panel.window, SW_RESTORE);
    SetForegroundWindow(panel.window);
    panel.action = SHOW_PANEL;
}

static void add_icon(void) {
    panel.icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    panel.installed = Shell_NotifyIconW(NIM_ADD, &panel.icon);
    if (!panel.installed) restore_panel();
}

static void tray_menu(void) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, SHOW_PANEL, L"Show BWinfo");
    AppendMenuW(menu, MF_STRING, PAUSE, panel.paused ? L"Resume" : L"Pause");
    AppendMenuW(menu, MF_STRING, RESCAN, L"Rescan devices");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, QUIT, L"Exit");
    POINT p = {0};
    GetCursorPos(&p);
    SetForegroundWindow(panel.window);
    UINT action = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, panel.window, NULL);
    if (action == SHOW_PANEL) restore_panel();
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
        else layout_panel(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_NOTIFY:
        if (((NMHDR *)lp)->code == NM_CUSTOMDRAW) return draw_table((NMCUSTOMDRAW *)lp);
        break;
    case WM_DRAWITEM:
        draw_button((DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == HIDE_PANEL && panel.installed) ShowWindow(w, SW_HIDE);
        else if (id == HELPER) panel.action = HELPER;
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

void bwinfo_win_panel_close(void) {
    if (panel.installed) Shell_NotifyIconW(NIM_DELETE, &panel.icon);
    if (panel.window) DestroyWindow(panel.window);
    UnregisterClassW(L"BWinfoMonitor", GetModuleHandleW(NULL));
    if (panel.body_font) DeleteObject(panel.body_font);
    if (panel.heading_font) DeleteObject(panel.heading_font);
    if (panel.ui_font) DeleteObject(panel.ui_font);
    if (panel.surface) DeleteObject(panel.surface);
    ZeroMemory(&panel, sizeof(panel));
}

uint64_t bwinfo_win_panel_open(uint64_t hidden) {
    HINSTANCE h = GetModuleHandleW(NULL);
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&common)) return 0;
    panel.surface = CreateSolidBrush(RGB(16,16,21));
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = panel_proc;
    wc.lpszClassName = L"BWinfoMonitor";
    wc.hInstance = h;
    wc.hbrBackground = panel.surface;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(h, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL,MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc)) goto fail;
    panel.window = CreateWindowExW(0, wc.lpszClassName, L"BWinfo  /  Sensor panel",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        1000, 664, NULL, NULL, h, NULL);
    if (!panel.window) goto fail;
    panel.body_font = CreateFontW(-16,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
    panel.heading_font = CreateFontW(-23,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    panel.ui_font = CreateFontW(-16,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    panel.header = CreateWindowExW(0,L"STATIC",L"BWinfo",WS_VISIBLE|WS_CHILD|SS_NOPREFIX,
        20,14,930,36,panel.window,NULL,h,NULL);
    panel.text = CreateWindowExW(0,L"EDIT",L"",WS_VISIBLE|WS_CHILD|WS_VSCROLL|WS_HSCROLL|
        ES_MULTILINE|ES_AUTOVSCROLL|ES_AUTOHSCROLL|ES_READONLY|ES_NOHIDESEL,20,108,930,478,panel.window,NULL,h,NULL);
    panel.status = CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_NOPREFIX|SS_ENDELLIPSIS,
        0,0,0,0,panel.window,NULL,h,NULL);
    panel.buttons[HELPER] = CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
        0,0,0,0,panel.window,(HMENU)(INT_PTR)HELPER,h,NULL);
    panel.table = CreateWindowExW(0,WC_LISTVIEWW,L"Sensors",WS_CHILD|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS|LVS_NOSORTHEADER,
        0,0,0,0,panel.window,NULL,h,NULL);
    if (!panel.text || !panel.header || !panel.table || !panel.status || !panel.buttons[HELPER]) goto fail;
    SetWindowSubclass(panel.table, table_proc, 1, 0);
    SendMessageW(panel.text, EM_SETLIMITTEXT, 16*1024*1024, 0);
    SendMessageW(panel.status, WM_SETFONT, (WPARAM)panel.ui_font, FALSE);
    SendMessageW(panel.buttons[HELPER], WM_SETFONT, (WPARAM)panel.ui_font, FALSE);
    SendMessageW(panel.table, WM_SETFONT, (WPARAM)panel.ui_font, FALSE);
    ListView_SetExtendedListViewStyle(panel.table, LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
    ListView_SetBkColor(panel.table, RGB(22,22,28));
    ListView_SetTextBkColor(panel.table, RGB(22,22,28));
    ListView_SetTextColor(panel.table, RGB(235,235,242));
    const wchar_t *columns[] = {L"Sensor", L"Current", L"Minimum", L"Peak", L"Average"};
    for (int i=0; i<5; i++) {
        LVCOLUMNW col = {0};
        col.mask = LVCF_TEXT|LVCF_FMT|LVCF_WIDTH;
        col.pszText = (LPWSTR)columns[i];
        col.fmt = i ? LVCFMT_RIGHT : LVCFMT_LEFT;
        col.cx = 90;
        if (SendMessageW(panel.table, LVM_INSERTCOLUMNW, i, (LPARAM)&col) == -1) goto fail;
    }
    SendMessageW(panel.text,WM_SETFONT,(WPARAM)panel.body_font,FALSE);
    SendMessageW(panel.header,WM_SETFONT,(WPARAM)panel.heading_font,FALSE);
    const wchar_t *labels[] = {L"Pause",L"Rescan",L"Interval",L"Inventory",L"Reset",L"Copy",L"To tray"};
    for (int i=0; i<7; ++i) {
        int id = PAUSE + i;
        panel.buttons[id] = CreateWindowExW(0,L"BUTTON",labels[i],WS_VISIBLE|WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
            20+i*104,56,98,34,panel.window,(HMENU)(INT_PTR)id,h,NULL);
        SendMessageW(panel.buttons[id],WM_SETFONT,(WPARAM)panel.ui_font,FALSE);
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
    bwinfo_win_panel_close();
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

void bwinfo_win_panel_helper(const uint8_t *button, size_t n, const uint8_t *status, size_t len) {
    panel.bundled = len != 0;
    set_utf8(panel.status, status, len);
    set_utf8(panel.buttons[HELPER], button, n);
    RECT rc;
    GetClientRect(panel.window, &rc);
    layout_panel(rc.right, rc.bottom);
    ShowWindow(panel.status, len ? SW_SHOWNA : SW_HIDE);
    ShowWindow(panel.buttons[HELPER], n ? SW_SHOWNA : SW_HIDE);
}

// Reuse rows so polling preserves scroll and selection. The hidden text
// control keeps the original TSV for Copy, including all precision and units.
static void update_table(void) {
    int size = GetWindowTextLengthW(panel.text) + 1;
    wchar_t *data = malloc((size_t)size * sizeof(*data));
    if (!data) return;
    GetWindowTextW(panel.text, data, size);
    int row = 0, old = ListView_GetItemCount(panel.table);
    wchar_t *line = wcschr(data, L'\n');
    SendMessageW(panel.table, WM_SETREDRAW, FALSE, 0);
    while (line && *++line) {
        wchar_t *end = wcschr(line, L'\r');
        if (!end) break;
        *end = 0;
        for (int col=0; col<5; col++) {
            wchar_t *next = wcschr(line, L'\t');
            if (next) *next = 0;
            LVITEMW item = {0};
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.iSubItem = col;
            item.pszText = line;
            if (!col && row >= old) SendMessageW(panel.table, LVM_INSERTITEMW, 0, (LPARAM)&item);
            else SendMessageW(panel.table, LVM_SETITEMTEXTW, row, (LPARAM)&item);
            if (!next) break;
            line = next + 1;
        }
        row++;
        line = wcschr(end+1, L'\n');
    }
    while (old > row) ListView_DeleteItem(panel.table, --old);
    SendMessageW(panel.table, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(panel.table, NULL, FALSE);
    free(data);
}

void bwinfo_win_panel_show(const uint8_t *title, size_t title_len, const uint8_t *summary, size_t summary_len,
                            const uint8_t *body, size_t body_len, uint64_t flags) {
    if (title_len) set_utf8(panel.window, title, title_len);
    panel.paused = (flags & 8) != 0;
    SetWindowTextW(panel.buttons[PAUSE], panel.paused ? L"Resume" : L"Pause");
    set_utf8(panel.header,summary,summary_len);
    unsigned active = (unsigned)flags & 7u;
    if (panel.installed) {
        GetWindowTextW(panel.header,panel.icon.szTip,ARRAYSIZE(panel.icon.szTip));
        panel.icon.uFlags = NIF_TIP;
        if (active & ~panel.alerts) {
            panel.icon.uFlags |= NIF_INFO;
            lstrcpynW(panel.icon.szInfoTitle,L"BWinfo  /  Limit reached",ARRAYSIZE(panel.icon.szInfoTitle));
            lstrcpynW(panel.icon.szInfo,panel.icon.szTip,ARRAYSIZE(panel.icon.szInfo));
            panel.icon.dwInfoFlags = NIIF_WARNING;
        }
        Shell_NotifyIconW(NIM_MODIFY, &panel.icon);
    }
    panel.alerts = active;
    if (body_len && IsWindowVisible(panel.window)) {
        BOOL table = (flags & 16) != 0;
        if (table) {
            ShowWindow(panel.text, SW_HIDE);
            set_utf8(panel.text, body, body_len);
            update_table();
            ShowWindow(panel.table, SW_SHOWNA);
            return;
        }
        ShowWindow(panel.table, SW_HIDE);
        LRESULT first = SendMessageW(panel.text, EM_GETFIRSTVISIBLELINE, 0, 0);
        DWORD start = 0, end = 0;
        SendMessageW(panel.text, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
        SendMessageW(panel.text, WM_SETREDRAW, FALSE, 0);
        set_utf8(panel.text,body,body_len);
        SendMessageW(panel.text, EM_SETSEL,start,end);
        SendMessageW(panel.text, EM_LINESCROLL,0,first - SendMessageW(panel.text, EM_GETFIRSTVISIBLELINE, 0, 0));
        SendMessageW(panel.text, WM_SETREDRAW, TRUE, 0);
        ShowWindow(panel.text, SW_SHOWNA);
        InvalidateRect(panel.text,NULL,FALSE);
    }
}

uint64_t bwinfo_win_panel_poll(uint64_t ms) {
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

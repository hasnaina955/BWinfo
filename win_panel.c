// Native low-overhead Windows notification-area host. The sampler and view
// model stay in Blood. No GPU, webview, background service or driver needed.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

enum { QUIT=1, PAUSE, RESCAN, INTERVAL, SWITCH_VIEW, RESET_STATS, COPY_TEXT, HIDE_PANEL, SHOW_PANEL, HELPER, FILTER };
typedef struct { wchar_t *cell[5]; } SensorRow;
static const UINT TRAY_MSG = WM_APP + 25;
static struct {
    HWND window, header, text, table, status, buttons[11];
    HWND filter, filter_label, results;
    wchar_t *data;
    SensorRow *rows;
    int length, count;
    HFONT body_font, heading_font, ui_font;
    HBRUSH surface, field;
    NOTIFYICONDATAW icon;
    UINT taskbar_created;
    int action;
    unsigned alerts;
    BOOL installed, inventory, paused, bundled, showing_table;
} panel;

static void layout_panel(int width, int height) {
    if (!panel.table) return;
    int row = panel.bundled ? 160 : 124;
    MoveWindow(panel.header, 20, 10, width-40, 56, TRUE);
    MoveWindow(panel.status, 20, 80, width-260, 26, TRUE);
    MoveWindow(panel.buttons[HELPER], width-224, 72, 204, 34, TRUE);
    int step = (width-32)/7;
    for (int i=0; i<7; i++)
        MoveWindow(panel.buttons[PAUSE+i], 20+i*step, row-44, step-8, 32, TRUE);
    MoveWindow(panel.text, 20, row, width-40, height-row-18, TRUE);
    MoveWindow(panel.filter_label, 22, row+4, 96, 24, TRUE);
    MoveWindow(panel.filter, 118, row+1, width-370, 26, TRUE);
    MoveWindow(panel.results, width-244, row+4, 221, 24, TRUE);
    MoveWindow(panel.table, 20, row+36, width-40, height-row-54, TRUE);
    int stat = width >= 940 ? 112 : 82, current = width >= 940 ? 190 : 180;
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

// Reconstitute the original TSV only when the user asks to copy it.
static void copy_rows(void) {
    if (panel.showing_table) {
        size_t size = ((size_t)panel.length + 1) * sizeof(wchar_t);
        wchar_t *copy = malloc(size);
        if (!copy) return;
        memcpy(copy, panel.data, size);
        for (int i = 0; i < panel.length; i++)
            if (!copy[i]) copy[i] = copy[i+1] == L'\n' ? L'\r' : L'\t';
        SetWindowTextW(panel.text, copy);
        free(copy);
    }
    SendMessageW(panel.text, EM_SETSEL, 0, -1);
    SendMessageW(panel.text, WM_COPY, 0, 0);
    SendMessageW(panel.text, EM_SETSEL, (WPARAM)-1, 0);
    if (panel.showing_table) SetWindowTextW(panel.text, L"");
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
        if (((NMHDR *)lp)->hwndFrom == panel.table && ((NMHDR *)lp)->code == LVN_GETDISPINFOW) {
            LVITEMW *item = &((NMLVDISPINFOW *)lp)->item;
            if ((item->mask & LVIF_TEXT) && item->pszText && item->cchTextMax > 0) {
                const wchar_t *value = (unsigned)item->iItem < (unsigned)panel.count && (unsigned)item->iSubItem < 5
                    ? panel.rows[item->iItem].cell[item->iSubItem] : L"";
                // The next sample can replace our entire snapshot before a
                // delayed paint or label tip. Give the control its own copy.
                lstrcpynW(item->pszText, value, item->cchTextMax);
            }
            return 0;
        }
        if (((NMHDR *)lp)->code == LVN_ODFINDITEMW) return -1;
        if (((NMHDR *)lp)->code == NM_CUSTOMDRAW) return draw_table((NMCUSTOMDRAW *)lp);
        break;
    case WM_DRAWITEM:
        draw_button((DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == HIDE_PANEL && panel.installed) ShowWindow(w, SW_HIDE);
        else if (id == HELPER) panel.action = HELPER;
        else if (id == COPY_TEXT) copy_rows();
        else if (id == FILTER && HIWORD(wp) == EN_CHANGE) panel.action = FILTER;
        else if (id >= QUIT && id <= RESET_STATS) {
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
        if ((HWND)lp == panel.filter) {
            SetBkColor((HDC)wp, RGB(36,36,46));
            SetTextColor((HDC)wp, RGB(247,247,250));
            return (LRESULT)panel.field;
        }
        SetBkColor((HDC)wp, RGB(16,16,21));
        SetTextColor((HDC)wp, (HWND)lp == panel.header ? RGB(255,98,86) : RGB(232,231,238));
        return (LRESULT)panel.surface;
    }
    return DefWindowProcW(w,msg,wp,lp);
}

void bwinfo_win_panel_close(void) {
    if (panel.installed) Shell_NotifyIconW(NIM_DELETE, &panel.icon);
    if (panel.window) DestroyWindow(panel.window);
    free(panel.data);
    free(panel.rows);
    UnregisterClassW(L"BWinfoMonitor", GetModuleHandleW(NULL));
    if (panel.body_font) DeleteObject(panel.body_font);
    if (panel.heading_font) DeleteObject(panel.heading_font);
    if (panel.ui_font) DeleteObject(panel.ui_font);
    if (panel.surface) DeleteObject(panel.surface);
    if (panel.field) DeleteObject(panel.field);
    ZeroMemory(&panel, sizeof(panel));
}

uint64_t bwinfo_win_panel_open(uint64_t hidden) {
    HINSTANCE h = GetModuleHandleW(NULL);
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&common)) return 0;
    panel.surface = CreateSolidBrush(RGB(16,16,21));
    panel.field = CreateSolidBrush(RGB(36,36,46));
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
    panel.heading_font = CreateFontW(-19,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    panel.ui_font = CreateFontW(-16,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    panel.header = CreateWindowExW(0,L"STATIC",L"BWinfo",WS_VISIBLE|WS_CHILD|SS_NOPREFIX,
        20,14,930,36,panel.window,NULL,h,NULL);
    panel.text = CreateWindowExW(0,L"EDIT",L"",WS_VISIBLE|WS_CHILD|WS_VSCROLL|WS_HSCROLL|
        ES_MULTILINE|ES_AUTOVSCROLL|ES_AUTOHSCROLL|ES_READONLY|ES_NOHIDESEL,20,108,930,478,panel.window,NULL,h,NULL);
    panel.status = CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_NOPREFIX|SS_ENDELLIPSIS,
        0,0,0,0,panel.window,NULL,h,NULL);
    panel.buttons[HELPER] = CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
        0,0,0,0,panel.window,(HMENU)(INT_PTR)HELPER,h,NULL);
    panel.filter = CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,
        0,0,0,0,panel.window,(HMENU)(INT_PTR)FILTER,h,NULL);
    panel.filter_label = CreateWindowExW(0,L"STATIC",L"Find sensor",WS_CHILD|SS_NOPREFIX,0,0,0,0,panel.window,NULL,h,NULL);
    panel.results = CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_RIGHT|SS_NOPREFIX,0,0,0,0,panel.window,NULL,h,NULL);
    panel.table = CreateWindowExW(0,WC_LISTVIEWW,L"Sensors",WS_CHILD|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|LVS_SHOWSELALWAYS|LVS_NOSORTHEADER,
        0,0,0,0,panel.window,NULL,h,NULL);
    if (!panel.filter || !panel.filter_label || !panel.results || !panel.text || !panel.header || !panel.table || !panel.status || !panel.buttons[HELPER]) goto fail;
    SendMessageW(panel.filter, EM_SETLIMITTEXT, 120, 0);
    SendMessageW(panel.filter, WM_SETFONT, (WPARAM)panel.ui_font, FALSE);
    SendMessageW(panel.filter_label, WM_SETFONT, (WPARAM)panel.ui_font, FALSE);
    SendMessageW(panel.filter, EM_SETMARGINS, EC_LEFTMARGIN|EC_RIGHTMARGIN, MAKELPARAM(7,7));
    SendMessageW(panel.results, WM_SETFONT, (WPARAM)panel.ui_font, FALSE);
    SendMessageW(panel.filter, EM_SETCUEBANNER, TRUE, (LPARAM)L"Label, type or source");
    SendMessageW(panel.table, CCM_SETUNICODEFORMAT, TRUE, 0);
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

uint64_t bwinfo_win_panel_query(uint8_t *buf, size_t len) {
    wchar_t query[121];
    int n = GetWindowTextW(panel.filter, query, ARRAYSIZE(query));
    return n && buf && len >= 480 ? WideCharToMultiByte(CP_UTF8, 0, query, n, (char *)buf, 480, NULL, NULL) : 0;
}

// Decode once into an owned snapshot. Windows requests just the visible cells
// through LVN_GETDISPINFO, without copying every cell into the list control.
static BOOL update_table(const uint8_t *body, size_t len) {
    if (!body || !len || len > 16*1024*1024) return FALSE;
    wchar_t *data = malloc((len+1)*sizeof(*data));
    if (!data) return FALSE;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)body, (int)len, data, (int)len);
    data[n] = 0;
    wchar_t *line = wcschr(data, L'\n');
    if (!line) { free(data); return FALSE; }
    int count = 0;
    for (wchar_t *p = ++line; p < data+n; p++) if (*p == L'\n') count++;
    SensorRow *rows = count ? malloc((size_t)count * sizeof(*rows)) : NULL;
    if (count && !rows) { free(data); return FALSE; }
    for (int r = 0; r < count; r++) {
        for (int c = 0; c < 5; c++) {
            rows[r].cell[c] = line;
            while (*line && *line != L'\t' && *line != L'\r' && *line != L'\n') line++;
            if (*line != (c == 4 ? L'\r' : L'\t')) goto bad;
            *line++ = 0;
        }
        if (*line++ != L'\n') goto bad;
    }
    if (line != data+n) goto bad;
    BOOL resized = panel.count != count || !panel.showing_table;
    free(panel.rows);
    free(panel.data);
    panel.rows = rows;
    panel.data = data;
    panel.length = n;
    panel.count = count;
    if (resized) {
        wchar_t label[64];
        if (count) swprintf(label, ARRAYSIZE(label), L"%d sensor%s    ·    Ctrl+F", count, count == 1 ? L"" : L"s");
        else lstrcpyW(label, GetWindowTextLengthW(panel.filter) ? L"No matches    ·    Esc to clear" : L"No sensors available");
        SetWindowTextW(panel.results, label);
        ListView_SetItemCountEx(panel.table, count, LVSICF_NOSCROLL);
        InvalidateRect(panel.table, NULL, TRUE);
    } else if (count) {
        int first = ListView_GetTopIndex(panel.table);
        int last = first + ListView_GetCountPerPage(panel.table) + 1;
        ListView_RedrawItems(panel.table, first, last < count ? last : count-1);
    }
    return TRUE;
bad:
    free(rows);
    free(data);
    return FALSE;
}

void bwinfo_win_panel_show(const uint8_t *title, size_t title_len, const uint8_t *summary, size_t summary_len,
                            const uint8_t *body, size_t body_len, uint64_t flags) {
    if (title_len) set_utf8(panel.window, title, title_len);
    if (panel.paused != ((flags & 8) != 0)) {
        panel.paused = (flags & 8) != 0;
        SetWindowTextW(panel.buttons[PAUSE], panel.paused ? L"Resume" : L"Pause");
    }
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
        BOOL valid = !table || update_table(body, body_len);
        if (table && valid) {
            if (!panel.showing_table) {
                ShowWindow(panel.text, SW_HIDE);
                ShowWindow(panel.filter_label, SW_SHOWNA);
                ShowWindow(panel.filter, SW_SHOWNA);
                ShowWindow(panel.results, SW_SHOWNA);
                ShowWindow(panel.table, SW_SHOWNA);
                panel.showing_table = TRUE;
            }
            return;
        }
        if (panel.showing_table) {
            ShowWindow(panel.table, SW_HIDE);
            ShowWindow(panel.filter_label, SW_HIDE);
            ShowWindow(panel.filter, SW_HIDE);
            ShowWindow(panel.results, SW_HIDE);
            panel.showing_table = FALSE;
        }
        LRESULT first = SendMessageW(panel.text, EM_GETFIRSTVISIBLELINE, 0, 0);
        DWORD start = 0, end = 0;
        SendMessageW(panel.text, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
        SendMessageW(panel.text, WM_SETREDRAW, FALSE, 0);
        if (valid) set_utf8(panel.text,body,body_len);
        else SetWindowTextW(panel.text,L"Unable to display this sensor sample.");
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
            if (msg.message == WM_KEYDOWN && panel.showing_table) {
                if (msg.wParam == 'F' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                    SetFocus(panel.filter);
                    SendMessageW(panel.filter, EM_SETSEL, 0, -1);
                    continue;
                }
                if (msg.wParam == VK_ESCAPE && GetFocus() == panel.filter) {
                    SetWindowTextW(panel.filter, L"");
                    SetFocus(panel.table);
                    continue;
                }
            }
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

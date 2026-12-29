#define WIN32_LEAN_AND_MEAN
#define STRSAFE_NO_DEPRECATE
#include <windows.h>
#include <commdlg.h>
#include <strsafe.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <math.h>
#include "../audio/controller.h"
#include "../audio/telemetry.h"
#include "../client/locator.h"
#include "selection.h"
#include "../../resources/resource.h"

#define IDC_READ 1001
#define IDC_RATE 1002
#define IDC_APPLY 1003
#define IDC_HOLD 1004
#define IDC_CURRENT 1005
#define IDC_STATUS 1006
#define IDC_MINIMIZE 1007
#define IDC_CLOSE 1008
#define IDC_LOCATION 1009
#define IDC_CHOOSE_TT 1010
#define IDC_START_TT 1011
#define IDC_GAME 1012
#define IDC_ENTERTAINMENT 1013
#define IDC_MONO 1014
#define IDC_STEREO 1015
#define IDT_HOLD 1
#define IDT_METRIC 2
#define WM_WORK_DONE (WM_APP + 1)
#define WM_METRIC_DONE (WM_APP + 2)
#define WM_START_METRIC (WM_APP + 3)
#define WM_LOCATION_DONE (WM_APP + 4)
#define WM_START_LOCATION (WM_APP + 5)
#define TT_ERROR_ELEVATION_REQUIRED 740u
#define CHART_SAMPLES 31
#define IDC_INSTANCES 1016
#define IDC_SELECT_ALL 1017
#define IDC_SELECT_NONE 1018
#define IDC_REFRESH 1019
#define IDC_PICK 1020
#define IDC_LOCATE 1021
#define IDC_NOTE 1022
#define IDC_NAME 1023
#define IDC_STOP 1024
#define IDT_PICK 3
#define WINDOW_WIDTH 928
#define WINDOW_HEIGHT 713
#define LIST_LEFT 578
#define LIST_WIDTH 330
#define ROW_HEIGHT 70

typedef struct {
    TTInstance key;
    int desired;
    TTResult result;
    volatile LONG cancelled;
} Job;

typedef struct {
    HWND window;
    BOOL apply, automatic, keep;
    TTEdition edition;
    int channels;
    unsigned count;
    Job jobs[TT_MAX_INSTANCES];
} Work;

typedef struct {
    wchar_t path[TT_PATH_CAP];
    wchar_t input[16];
    wchar_t status[256];
    BOOL status_error;
    BOOL hold_checked;
    unsigned location_generation;
    ULONGLONG location_retry_after;
    TTRoster roster;
} EditionState;

static HWND g_list, g_summary, g_hint, g_note, g_stop, g_pick, g_locate;
static WNDPROC g_list_proc;
static ULONGLONG g_pick_until;
static BOOL g_reload;
static void reset_chart(void);
static void start_metric(void);
static void refresh_list(BOOL change_focus);
static void focus_row(int index, BOOL toggle);
static void stop_picking(void);
static void show_roster_status(void);
static BOOL CALLBACK find_windows(HWND wnd, LPARAM param);
static HWND g_window, g_rate, g_current, g_status, g_hold;
static HWND g_live, g_extrema, g_metric_state;
static HWND g_location, g_game, g_entertainment;
static HWND g_mono, g_stereo;
static HFONT g_font, g_title_font, g_big_font, g_small_font;
static HICON g_header_icon;
static HBRUSH g_background, g_edit_background;
static BOOL g_busy = FALSE;
static Work *g_running;
static TTInstance g_note_key;
static BOOL manual_busy(void) { return g_running && !g_running->automatic; }
static BOOL g_metric_busy = FALSE, g_closing = FALSE, g_has_live = FALSE;
static BOOL g_location_busy = FALSE;
static TTEdition g_edition = TT_EDITION_GAME;
static EditionState g_states[TT_EDITION_COUNT];
static unsigned g_metric_generation = 0;
static COLORREF g_status_color;
static TTMetric g_latest_metric;
static ULONGLONG g_latest_tick;
static double g_samples[CHART_SAMPLES];
static BOOL g_sample_valid[CHART_SAMPLES];

static void start_location(void);
static void finish_close_if_ready(HWND window);

static void status_for(TTEdition edition, const wchar_t *text, BOOL error) {
    EditionState *state = &g_states[edition];
    StringCchCopyW(state->status, sizeof(state->status) / sizeof(state->status[0]), text);
    state->status_error = error;
    if (edition != g_edition) return;
    g_status_color = error ? RGB(255, 151, 151) : RGB(171, 184, 211);
    SetWindowTextW(g_status, text);
    InvalidateRect(g_status, NULL, TRUE);
}

static void status_text(const wchar_t *text, BOOL error) { status_for(g_edition, text, error); }

static void show_active_config(void) {
    TTSlot *s = tt_focused(&g_states[g_edition].roster);
    if (!s || !s->has_config) {
        SetWindowTextW(g_current, s ? L"当前配置：尚未读取" : L"当前配置：等待选择 TT");
        return;
    }
    wchar_t text[105];
    StringCchPrintfW(text, 105, L"当前配置：%d kbps · %ls", s->config.bitrate,
                     s->config.channel == 2 ? L"双声道" : L"单声道");
    SetWindowTextW(g_current, text);
}

static void stop_selected(void) {
    TTRoster *r = &g_states[g_edition].roster;
    for (unsigned i = 0; i < r->count; ++i) {
        TTSlot *s = &r->slot[i];
        if (s->holding && s->checked) {
            if (g_running && g_running->automatic && g_running->edition == g_edition)
                for (unsigned j = 0; j < g_running->count; ++j)
                    if (tt_instance_equal(&g_running->jobs[j].key, &s->key))
                        InterlockedExchange(&g_running->jobs[j].cancelled, TRUE);
            tt_stop_slot(s);
            s->error = FALSE;
            StringCchCopyW(s->detail, 176, L"已停止保持，配置维持原值");
        }
    }
    refresh_list(FALSE);
}

static void explain_failure(TTSlot *s, const TTResult *r, BOOL channels) {
    const wchar_t *why = NULL;
    switch (r->code) {
        case TT_NO_TARGET: why = L"该窗口已退出，请重新选择"; break;
        case TT_NO_ENGINE: why = L"等待音频引擎，请先进入房间"; break;
        case TT_MULTIPLE_TARGETS: why = L"请勾选要操作的 TT 窗口"; break;
        case TT_ACCESS_DENIED: why = L"无法访问 TT，请检查运行权限是否一致"; break;
        case TT_ENGINE_UNSUPPORTED: why = channels ? L"当前音频引擎尚未适配声道切换" : L"当前 TT 音频接口尚未适配"; break;
        case TT_ENGINE_NOT_READY: why = L"请先进入语音房间并上麦"; break;
        case TT_REMOTE_TIMEOUT: why = L"响应超时，已停保持，请勿重复操作"; break;
        case TT_RESTORE_FAILED: why = L"恢复未确认，已停保持，请重启该 TT"; break;
        case TT_CHANNEL_NOT_EFFECTIVE: why = L"声道未生效，已恢复原设置"; break;
        case TT_OUT_OF_RANGE: why = L"请先把码率设为 6–192 kbps"; break;
        case TT_READBACK_MISMATCH: why = channels ? L"声道回读不符，已恢复原设置" : L"码率回读不符，未确认生效"; break;
        case TT_SDK_ERROR:
            if (r->system_error == 1003002) why = L"引擎拒绝该码率（1003002）。请降低码率，最高 192 kbps。";
            else if (r->system_error == 1000001) why = L"引擎尚未初始化（1000001）。请先进入语音房间。";
            else if (r->system_error == 1000002) why = L"尚未登录语音房间（1000002）。请先进房。";
            else {
                s->error = TRUE;
                StringCchPrintfW(s->detail, 176, L"TT 音频引擎返回错误码 %lu", r->system_error);
                return;
            }
            break;
        default: break;
    }
    s->error = TRUE;
    if (why) StringCchCopyW(s->detail, 176, why);
    else StringCchPrintfW(s->detail, 176, L"操作失败（%hs · %lu）", tt_code_name(r->code), r->system_error);
}

static DWORD WINAPI worker_main(LPVOID arg) {
    Work *w = (Work *)arg;
    for (unsigned i = 0; i < w->count; ++i) {
        Job *j = &w->jobs[i];
        if (InterlockedCompareExchange(&j->cancelled, 0, 0)) continue;
        j->result = w->channels ? tt_apply_instance_channels(w->edition, &j->key, w->channels) :
                    w->apply ? tt_apply_instance_bitrate(w->edition, &j->key, j->desired) :
                               tt_read_instance(w->edition, &j->key);
    }
    if (!PostMessageW(w->window, WM_WORK_DONE, 0, (LPARAM)w)) free(w);
    return 0;
}

static void lock_controls(BOOL busy) {
    g_busy = busy;
    if (!busy) g_running = NULL;
    const int ids[] = {IDC_READ,IDC_APPLY,IDC_GAME,IDC_ENTERTAINMENT,IDC_MONO,IDC_STEREO,
                       IDC_HOLD,IDC_RATE,IDC_SELECT_ALL,IDC_SELECT_NONE,IDC_STOP,IDC_PICK,IDC_NAME};
    for (size_t i = 0; i < sizeof(ids)/sizeof(ids[0]); ++i) {
        if (busy && !manual_busy() && i >= 7) continue;
        EnableWindow(GetDlgItem(g_window, ids[i]), !busy);
    }
}

static void start_operation(TTEdition edition, BOOL apply, int desired, BOOL automatic, int channels) {
    if (g_busy || g_closing) return;
    EditionState *state = &g_states[edition];
    TTRoster *r = &state->roster;
    ULONGLONG now = GetTickCount64();
    Work *w = (Work *)calloc(1, sizeof(*w));
    if (!w) { status_for(edition, L"内存不足，请稍后重试。", TRUE); return; }
    w->window = g_window;
    w->edition = edition;
    w->apply = apply;
    w->automatic = automatic;
    w->channels = channels;
    w->keep = state->hold_checked;
    for (unsigned i = 0; i < r->count; ++i) {
        TTSlot *s = &r->slot[i];
        if (automatic ? !s->holding || now < s->next_hold : !s->checked) continue;
        Job *j = &w->jobs[w->count++];
        j->key = s->key;
        j->desired = automatic ? s->held_rate : desired;
    }
    if (!w->count) {
        free(w);
        if (!automatic) {
            if (r->count) status_for(edition, L"请先在右侧勾选要增强的 TT 窗口。", TRUE);
            else { show_roster_status(); g_reload = TRUE; start_metric(); }
        }
        return;
    }
    if (!automatic) {
        r->preselected = FALSE;
        stop_picking();
    }
    g_running = w;
    lock_controls(TRUE);
    if (!automatic) {
        wchar_t hint[90];
        StringCchPrintfW(hint, 90, L"正在%ls %u 个窗口…", channels ? L"切换声道并核对" :
                         apply ? L"设置并回读" : L"读取", w->count);
        status_for(edition, hint, FALSE);
    }
    HANDLE worker = CreateThread(NULL, 0, worker_main, w, 0, NULL);
    if (!worker) {
        free(w);
        lock_controls(FALSE);
        status_for(edition, L"无法启动任务，请重试。", TRUE);
        return;
    }
    CloseHandle(worker);
}

static HWND make_control(DWORD extended, const wchar_t *kind, const wchar_t *text,
                         DWORD style, int x, int y, int width, int height, int id) {
    HWND control = CreateWindowExW(extended, kind, text, WS_CHILD | WS_VISIBLE | style,
                                   x, y, width, height, g_window, (HMENU)(INT_PTR)id,
                                   GetModuleHandleW(NULL), NULL);
    if (control) SendMessageW(control, WM_SETFONT, (WPARAM)g_font, TRUE);
    return control;
}

static void finish_work(Work *w) {
    if (g_closing) {
        g_running = NULL;
        g_busy = FALSE;
        free(w);
        finish_close_if_ready(g_window);
        return;
    }
    TTRoster *r = &g_states[w->edition].roster;
    unsigned ok = 0;
    wchar_t text[256] = {0};
    for (unsigned i = 0; i < w->count; ++i) {
        Job *job = &w->jobs[i];
        int pos = tt_slot_index(r, &job->key);
        if (pos < 0) continue;
        TTSlot *s = &r->slot[pos];
        if (w->automatic && !s->holding) { ++ok; continue; }
        TTResult *v = &job->result;
        if (w->automatic) s->next_hold = GetTickCount64() + 10000;
        if (v->code == TT_OK) {
            ++ok;
            s->has_config = TRUE;
            s->config = v->config;
            s->error = FALSE;
            s->auto_failures = 0;
            if (w->apply && !w->automatic) {
                tt_stop_slot(s);
                if (w->keep) {
                    s->holding = TRUE;
                    s->held_rate = job->desired;
                    s->next_hold = GetTickCount64() + 10000;
                }
            }
            StringCchPrintfW(s->detail, 176, L"%ls · %d kbps · %ls", w->channels ? L"声道已确认" :
                             w->apply ? L"已回读" : L"已读取", v->config.bitrate,
                             v->config.channel == 2 ? L"双声道" : L"单声道");
        } else {
            BOOL retry = v->code == TT_SDK_ERROR || v->code == TT_ACCESS_DENIED || v->code == TT_SYSTEM_ERROR;
            if (!w->automatic || !retry || ++s->auto_failures >= 3) {
                if (w->apply || v->code == TT_RESTORE_FAILED || v->code == TT_REMOTE_TIMEOUT)
                    tt_stop_slot(s);
            }
            if (v->code == TT_RESTORE_FAILED || v->code == TT_NO_TARGET || v->code == TT_REMOTE_TIMEOUT)
                s->has_config = FALSE;
            explain_failure(s, v, w->channels != 0);
        }
        if (w->count == 1)
            StringCchPrintfW(text, 256, L"PID %lu · %ls%ls", s->key.pid, s->detail,
                             s->holding ? L" · 正在保持" : L"");
    }
    lock_controls(FALSE);
    if (w->count > 1)
        StringCchPrintfW(text, 256, L"%ls完成：成功 %u / %u。%ls",
            w->channels ? L"切换声道" : w->apply ? L"设置码率" : L"读取配置", ok, w->count,
            ok == w->count ? L"各窗口结果见右侧。" : L"失败的窗口已标出，其他窗口独立运行。");
    if (!w->automatic || ok != w->count)
        status_for(w->edition, text, ok != w->count);
    if (w->edition == g_edition) show_active_config();
    refresh_list(FALSE);
    free(w);
    if (g_reload) start_metric();
}

typedef struct {
    HWND window;
    TTEdition edition;
    unsigned generation;
    TTMetric value;
    TTInstanceList fresh;
    TTTargetCode code;
    TTInstance watch;
} MetricWork;

static void update_extrema(void) {
    double low = 0.0, high = 0.0;
    BOOL any = FALSE;
    for (int i = 0; i < CHART_SAMPLES; ++i) {
        if (!g_sample_valid[i]) continue;
        if (!any || g_samples[i] < low) low = g_samples[i];
        if (!any || g_samples[i] > high) high = g_samples[i];
        any = TRUE;
    }
    wchar_t text[128];
    if (any)
        swprintf(text, sizeof(text) / sizeof(text[0]), L"谷值 %.2f     峰值 %.2f", low, high);
    else
        wcscpy(text, L"谷值 --     峰值 --");
    SetWindowTextW(g_extrema, text);
}

static void update_metric(TTMetric value) {
    if (!g_states[g_edition].path[0] && !g_location_busy && !g_closing &&
        value.code != TT_METRIC_NO_TT && value.code != TT_METRIC_MULTIPLE_TT &&
        value.code != TT_METRIC_ACCESS && GetTickCount64() >= g_states[g_edition].location_retry_after)
        start_location();
    g_latest_metric = value;
    g_latest_tick = GetTickCount64();
    g_has_live = value.code == TT_METRIC_ACTIVE;
    if (g_has_live) {
        wchar_t text[40];
        swprintf(text, sizeof(text) / sizeof(text[0]), L"%.2f", value.kbps);
        SetWindowTextW(g_live, text);
        SetWindowTextW(g_metric_state, L"推流状态：正在发送");
        return;
    }
    SetWindowTextW(g_live, L"--");
    switch (value.code) {
        case TT_METRIC_NO_TT:
            SetWindowTextW(g_metric_state, L"推流状态：请先打开 TT 语音"); break;
        case TT_METRIC_MULTIPLE_TT:
            SetWindowTextW(g_metric_state, L"推流状态：检测到多个 TT 进程"); break;
        case TT_METRIC_ACCESS:
            SetWindowTextW(g_metric_state, L"推流状态：无法读取，请检查运行权限"); break;
        case TT_METRIC_UNSUPPORTED:
            SetWindowTextW(g_metric_state, L"推流状态：当前引擎版本暂不支持实时曲线"); break;
        default:
            SetWindowTextW(g_metric_state, L"推流状态：等待进入房间并开始发送"); break;
    }
}

static DWORD WINAPI metric_worker(LPVOID argument) {
    MetricWork *work = (MetricWork *)argument;
    work->code = tt_list_instances(work->edition, &work->fresh);
    if (work->watch.pid)
        work->value = tt_read_instance_metric(work->edition, &work->watch);
    else work->value.code = work->code == TT_TARGET_NOT_RUNNING ? TT_METRIC_NO_TT : TT_METRIC_WAITING;
    if (!PostMessageW(work->window, WM_METRIC_DONE, 0, (LPARAM)work)) free(work);
    return 0;
}

static void finish_metric(MetricWork *w) {
    TTRoster *r = &g_states[g_edition].roster;
    if (g_busy) {
        g_reload = TRUE;
        if (w->watch.pid) update_metric(w->value);
        return;
    }
    BOOL changed = tt_sync_roster(r, &w->fresh, w->code);
    for (unsigned i = 0; i < r->count; ++i) {
        r->slot[i].window = NULL;
        r->slot[i].label[0] = 0;
    }
    EnumWindows(find_windows, (LPARAM)r);
    TTSlot *s = tt_focused(r);
    BOOL different = s ? !tt_instance_equal(&s->key, &w->watch) : (w->watch.pid != 0);
    if (different || changed) {
        if (changed && !different) SendMessageW(g_list, LB_SETCURSEL, (WPARAM)r->focus, 0);
        show_roster_status();
    }
    refresh_list(different);
    if (!different) update_metric(w->value);
}
static void start_metric(void) {
    if (g_metric_busy || g_closing) return;
    MetricWork *work = (MetricWork *)calloc(1, sizeof(*work));
    if (!work) return;
    work->window = g_window;
    work->edition = g_edition;
    work->generation = g_metric_generation;
    TTSlot *watch = tt_focused(&g_states[g_edition].roster);
    if (watch) work->watch = watch->key;
    g_reload = FALSE;
    g_metric_busy = TRUE;
    HANDLE thread = CreateThread(NULL, 0, metric_worker, work, 0, NULL);
    if (!thread) {
        g_metric_busy = FALSE;
        free(work);
        return;
    }
    CloseHandle(thread);
}

static void chart_tick(void) {
    memmove(g_samples, g_samples + 1, (CHART_SAMPLES - 1) * sizeof(g_samples[0]));
    memmove(g_sample_valid, g_sample_valid + 1, (CHART_SAMPLES - 1) * sizeof(g_sample_valid[0]));
    BOOL fresh = g_has_live && GetTickCount64() - g_latest_tick <= 2500;
    g_sample_valid[CHART_SAMPLES - 1] = fresh;
    if (fresh) {
        g_samples[CHART_SAMPLES - 1] = g_latest_metric.kbps;
    } else if (g_has_live) {
        g_has_live = FALSE;
        SetWindowTextW(g_live, L"--");
        SetWindowTextW(g_metric_state, L"推流状态：等待实时数据");
    }
    update_extrema();
    RECT area = {20, 165, 549, 332};
    InvalidateRect(g_window, &area, FALSE);
    start_metric();
}

static void paint_chart(HDC dc) {
    const int left = 20, right = 548, top = 166, bottom = 330;
    RECT graph = {left, top, right + 1, bottom + 1};
    HBRUSH fill = CreateSolidBrush(RGB(13, 16, 29));
    FillRect(dc, &graph, fill);
    DeleteObject(fill);

    SetBkMode(dc, TRANSPARENT);
    HPEN grid = CreatePen(PS_DOT, 1, RGB(40, 45, 66));
    HGDIOBJ old_pen = SelectObject(dc, grid);
    for (int i = 1; i < 6; ++i) {
        int x = left + (right - left) * i / 6;
        MoveToEx(dc, x, top, NULL); LineTo(dc, x, bottom);
    }
    for (int i = 1; i < 4; ++i) {
        int y = top + (bottom - top) * i / 4;
        MoveToEx(dc, left, y, NULL); LineTo(dc, right, y);
    }
    SelectObject(dc, old_pen);
    DeleteObject(grid);

    double maximum = 0.0;
    for (int i = 0; i < CHART_SAMPLES; ++i)
        if (g_sample_valid[i] && g_samples[i] > maximum) maximum = g_samples[i];
    double scale = ceil(maximum / 32.0) * 32.0;
    if (scale < 64.0) scale = 64.0;

    HPEN line = CreatePen(PS_SOLID, 2, RGB(155, 166, 255));
    old_pen = SelectObject(dc, line);
    BOOL preceding = FALSE;
    int last_x = 0, last_y = 0;
    for (int i = 0; i < CHART_SAMPLES; ++i) {
        if (!g_sample_valid[i]) { preceding = FALSE; continue; }
        int x = left + (right - left) * i / (CHART_SAMPLES - 1);
        int y = bottom - (int)((bottom - top - 5) * g_samples[i] / scale);
        if (!preceding) MoveToEx(dc, x, y, NULL);
        else LineTo(dc, x, y);
        preceding = TRUE;
        last_x = x; last_y = y;
    }
    if (g_sample_valid[CHART_SAMPLES - 1]) {
        HBRUSH point = CreateSolidBrush(RGB(144, 157, 255));
        HGDIOBJ old_brush = SelectObject(dc, point);
        Ellipse(dc, last_x - 4, last_y - 4, last_x + 5, last_y + 5);
        SelectObject(dc, old_brush);
        DeleteObject(point);
    }
    SelectObject(dc, old_pen);
    DeleteObject(line);
}

static void draw_button(const DRAWITEMSTRUCT *item) {
    BOOL title_button = item->CtlID == IDC_MINIMIZE || item->CtlID == IDC_CLOSE;
    BOOL enabled = !(item->itemState & ODS_DISABLED);
    BOOL version_selected = (item->CtlID == IDC_GAME && g_edition == TT_EDITION_GAME) ||
                            (item->CtlID == IDC_ENTERTAINMENT && g_edition == TT_EDITION_ENTERTAINMENT);
    COLORREF fill = title_button ? RGB(10, 12, 21) :
                    (item->CtlID == IDC_APPLY || version_selected) ? RGB(92, 102, 194) : RGB(31, 37, 57);
    if (item->itemState & ODS_SELECTED)
        fill = title_button ? RGB(40, 44, 61) : RGB(66, 75, 134);
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN border = CreatePen(PS_SOLID, 1, title_button ? fill : RGB(66, 74, 105));
    HGDIOBJ old_brush = SelectObject(item->hDC, brush);
    HGDIOBJ old_pen = SelectObject(item->hDC, border);
    RoundRect(item->hDC, item->rcItem.left, item->rcItem.top,
              item->rcItem.right, item->rcItem.bottom, 9, 9);
    SelectObject(item->hDC, old_pen);
    SelectObject(item->hDC, old_brush);
    DeleteObject(border);
    DeleteObject(brush);
    wchar_t text[80];
    GetWindowTextW(item->hwndItem, text, (int)(sizeof(text) / sizeof(text[0])));
    SetBkMode(item->hDC, TRANSPARENT);
    SetTextColor(item->hDC, enabled ? RGB(236, 239, 250) : RGB(113, 121, 142));
    HGDIOBJ old_font = SelectObject(item->hDC, title_button ? g_title_font : g_font);
    RECT rect = item->rcItem;
    DrawTextW(item->hDC, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(item->hDC, old_font);
    if ((item->itemState & ODS_FOCUS) && !title_button) {
        InflateRect(&rect, -4, -4);
        DrawFocusRect(item->hDC, &rect);
    }
}

static void set_font(HWND control, HFONT font) {
    if (control) SendMessageW(control, WM_SETFONT, (WPARAM)font, TRUE);
}

typedef struct {
    HWND window;
    TTEdition edition;
    unsigned generation;
    TTLocation location;
} LocationWork;

static void finish_close_if_ready(HWND window) {
    if (g_closing && !g_busy && !g_metric_busy && !g_location_busy) DestroyWindow(window);
}

static void show_location(const wchar_t *path) {
    wchar_t text[TT_PATH_CAP + 16];
    StringCchPrintfW(text, sizeof(text) / sizeof(text[0]), L"TT：%ls", path);
    SetWindowTextW(g_location, text);
}

static DWORD WINAPI location_worker(LPVOID argument) {
    LocationWork *work = (LocationWork *)argument;
    work->location = tt_location_find_for(work->edition);
    if (!PostMessageW(work->window, WM_LOCATION_DONE, 0, (LPARAM)work)) free(work);
    return 0;
}

static void start_location(void) {
    if (g_location_busy || g_closing) return;
    LocationWork *work = (LocationWork *)calloc(1, sizeof(*work));
    if (!work) return;
    work->window = g_window;
    work->edition = g_edition;
    work->generation = g_states[g_edition].location_generation;
    g_location_busy = TRUE;
    g_states[g_edition].location_retry_after = GetTickCount64() + 10000;
    HANDLE thread = CreateThread(NULL, 0, location_worker, work, 0, NULL);
    if (!thread) {
        free(work);
        g_location_busy = FALSE;
        SetWindowTextW(g_location, L"TT：无法自动查找，请手动选择");
        return;
    }
    CloseHandle(thread);
}

static void choose_tt(void) {
    EditionState *state = &g_states[g_edition];
    wchar_t selected[TT_PATH_CAP] = {0}, normalized[TT_PATH_CAP];
    if (state->path[0]) StringCchCopyW(selected, TT_PATH_CAP, state->path);
    OPENFILENAMEW dialog;
    memset(&dialog, 0, sizeof(dialog));
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = g_window;
    dialog.lpstrFilter = g_edition == TT_EDITION_GAME ?
        L"开黑版程序 (TTVoice.exe)\0TTVoice.exe\0可执行文件 (*.exe)\0*.exe\0\0" :
        L"娱乐版程序 (TT语音娱乐版.exe)\0TT语音娱乐版.exe\0可执行文件 (*.exe)\0*.exe\0\0";
    dialog.lpstrFile = selected;
    dialog.nMaxFile = TT_PATH_CAP;
    dialog.lpstrTitle = g_edition == TT_EDITION_GAME ? L"选择开黑版 TTVoice.exe" : L"选择 TT语音娱乐版.exe";
    dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) {
        if (CommDlgExtendedError()) status_text(L"无法打开文件选择窗口，请重试。", TRUE);
        return;
    }
    if (!tt_location_validate_for(g_edition, selected, normalized)) {
        status_text(g_edition == TT_EDITION_GAME ? L"请选择开黑版 TTVoice.exe。" :
                    L"请选择 TT语音娱乐版.exe。", TRUE);
        return;
    }
    ++state->location_generation;
    StringCchCopyW(state->path, TT_PATH_CAP, normalized);
    show_location(state->path);
    if (tt_location_save_for(g_edition, state->path)) status_text(L"已选择并记住当前版本的位置。", FALSE);
    else status_text(L"已选择 TT，但无法保存位置；下次可能需要重新选择。", TRUE);
}

static void start_tt(void) {
    EditionState *state = &g_states[g_edition];
    TTLaunch result = tt_location_start_for(g_edition, state->path);
    if (result.code == TT_LAUNCH_STARTED) {
        status_text(L"已启动当前版本，请进入语音房间并上麦。", FALSE);
    } else if (result.code == TT_LAUNCH_ALREADY_RUNNING) {
        status_text(L"当前版本已经打开，请进入语音房间并上麦。", FALSE);
    } else if (!state->path[0] && result.system_error == ERROR_FILE_NOT_FOUND) {
        status_text(L"还没找到当前版本，请先点击“选择 TT”。", TRUE);
    } else if (result.system_error == TT_ERROR_ELEVATION_REQUIRED) {
        status_text(L"TT 需要管理员权限，请以管理员身份运行工具或手动打开 TT。", TRUE);
    } else if (result.system_error == ERROR_FILE_NOT_FOUND || result.system_error == ERROR_PATH_NOT_FOUND) {
        status_text(L"TT 程序不存在或不是所选版本，请重新选择。", TRUE);
    } else {
        wchar_t text[120];
        swprintf(text, sizeof(text) / sizeof(text[0]), L"启动 TT 失败（系统代码 %lu）。",
                 (unsigned long)result.system_error);
        status_text(text, TRUE);
    }
}

static void reset_chart(void) {
    ++g_metric_generation;
    memset(g_sample_valid, 0, sizeof(g_sample_valid));
    memset(g_samples, 0, sizeof(g_samples));
    g_has_live = FALSE;
    g_latest_tick = 0;
    SetWindowTextW(g_live, L"--");
    TTSlot *s = tt_focused(&g_states[g_edition].roster);
    wchar_t label[96] = L"最近 30 秒 · 等待 TT 窗口";
    if (s) StringCchPrintfW(label, 96, L"最近 30 秒 · 当前窗口 PID %lu", s->key.pid);
    SetWindowTextW(GetDlgItem(g_window, 1025), label);
    SetWindowTextW(g_metric_state, s ? L"推流状态：正在检测" : L"推流状态：等待 TT");
    update_extrema();
    RECT area = {20, 165, 549, 332};
    InvalidateRect(g_window, &area, FALSE);
    PostMessageW(g_window, WM_START_METRIC, 0, 0);
}

static BOOL same_window(HWND window, const TTInstance *key) {
    DWORD pid = 0;
    if (!window || !GetWindowThreadProcessId(window, &pid) || pid != key->pid) return FALSE;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return FALSE;
    FILETIME created, end, kernel, user;
    BOOL ok = GetProcessTimes(process, &created, &end, &kernel, &user) &&
              CompareFileTime(&created, &key->created) == 0;
    CloseHandle(process);
    return ok;
}

static BOOL CALLBACK find_windows(HWND wnd, LPARAM param) {
    TTRoster *r = (TTRoster *)param;
    DWORD pid = 0;
    GetWindowThreadProcessId(wnd, &pid);
    for (unsigned i = 0; i < r->count; ++i) {
        TTSlot *s = &r->slot[i];
        if (pid != s->owner.pid || !IsWindowVisible(wnd) || GetWindow(wnd, GW_OWNER) ||
            (GetWindowLongPtrW(wnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) continue;
        if ((!s->window || GetForegroundWindow() == wnd) && same_window(wnd, &s->owner)) {
            s->window = wnd;
            GetWindowTextW(wnd, s->label, (int)(sizeof(s->label) / sizeof(*s->label)));
        }
    }
    return TRUE;
}

static void show_roster_status(void) {
    TTRoster *r = &g_states[g_edition].roster;
    if (r->incomplete) status_text(L"部分窗口暂时不可访问。请检查 TT 和工具的运行权限，再刷新。", TRUE);
    else if (!r->count) status_text(r->scan == TT_TARGET_NO_ENGINE ?
         L"已找到 TT，等待音频引擎。请进入房间并上麦。" : L"请打开所选版本的 TT，进入房间并上麦。", FALSE);
    else if (!tt_checked(r)) status_text(L"请在右侧勾选要增强的窗口，支持多选。", FALSE);
    else status_text(L"已识别 TT。先读取配置，再应用码率或切换声道。", FALSE);
}

static void refresh_list(BOOL change_focus) {
    TTRoster *r = &g_states[g_edition].roster;
    unsigned holding = 0;
    for (unsigned i = 0; i < r->count; ++i) holding += !!r->slot[i].holding;
    wchar_t text[100];
    StringCchPrintfW(text, 100, L"%u 个窗口   ·   已选 %u   ·   保持中 %u", r->count, tt_checked(r), holding);
    SetWindowTextW(g_summary, text);
    if ((unsigned)SendMessageW(g_list, LB_GETCOUNT, 0, 0) != r->count)
        SendMessageW(g_list, LB_SETCOUNT, r->count, 0);
    TTSlot *s = tt_focused(r);
    if (change_focus) {
        SendMessageW(g_list, LB_SETCURSEL, (WPARAM)r->focus, 0);
        g_note_key = s ? s->key : (TTInstance){0};
        SetWindowTextW(g_note, s ? s->note : L"");
        show_active_config();
        reset_chart();
    }
    if (!g_pick_until)
        SetWindowTextW(g_hint, r->incomplete ? L"部分窗口暂不可用，请检查权限后刷新" :
            !r->count ? L"进入语音房间后，窗口会自动出现在这里" :
            L"点方框勾选，点行查看曲线。可给当前号起备注。");
    EnableWindow(g_locate, s && s->window);
    EnableWindow(g_note, !!s);
    EnableWindow(GetDlgItem(g_window, IDC_NAME), s && !manual_busy());
    EnableWindow(g_stop, tt_checked(r) && !manual_busy());
    InvalidateRect(g_list, NULL, TRUE);
}

static void focus_row(int index, BOOL toggle) {
    TTRoster *r = &g_states[g_edition].roster;
    if (index < 0 || (unsigned)index >= r->count || manual_busy() || g_closing) return;
    BOOL changed = index != r->focus;
    r->focus = index;
    TTSlot *s = &r->slot[index];
    if (toggle) { r->preselected = FALSE; s->checked = !s->checked; }
    refresh_list(changed);
    if (s->detail[0] && !toggle) status_text(s->detail, s->error);
    else if (s->holding && !s->checked) status_text(L"取消勾选不会停止已开启的保持。要停止，请勾选后点“停止所选保持”。", FALSE);
    else if (toggle) {
        wchar_t text[130];
        StringCchPrintfW(text, 130, L"已勾选 %u 个窗口。设置仅应用到勾选项。", tt_checked(r));
        status_text(text, FALSE);
    } else show_roster_status();
}

static LRESULT CALLBACK list_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        if (manual_busy() || msg == WM_LBUTTONDBLCLK) return 0;
        DWORD hit = (DWORD)SendMessageW(wnd, LB_ITEMFROMPOINT, 0, lp);
        if (!HIWORD(hit) && LOWORD(hit) < g_states[g_edition].roster.count) {
            SetFocus(wnd);
            focus_row(LOWORD(hit), (short)LOWORD(lp) < 48);
        }
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_SPACE) {
        focus_row((int)SendMessageW(wnd, LB_GETCURSEL, 0, 0), TRUE);
        return 0;
    }
    if (msg == WM_KEYDOWN && manual_busy()) return 0;
    if (msg == WM_CHAR && wp == L' ') return 0;
    return CallWindowProcW(g_list_proc, wnd, msg, wp, lp);
}

static void stop_picking(void) {
    if (!g_pick_until) return;
    g_pick_until = 0;
    KillTimer(g_window, IDT_PICK);
    SetWindowTextW(g_pick, L"点窗口选号");
    refresh_list(FALSE);
}

static void pick_window(void) {
    if (GetTickCount64() >= g_pick_until) {
        stop_picking();
        status_text(L"未选到 TT 窗口，可重试或直接勾选。", FALSE);
        return;
    }
    HWND wnd = GetForegroundWindow();
    if (!wnd || wnd == g_window) return;
    TTRoster *r = &g_states[g_edition].roster;
    for (unsigned i = 0; i < r->count; ++i) {
        if (same_window(wnd, &r->slot[i].owner)) {
            stop_picking();
            r->preselected = FALSE;
            for (unsigned j = 0; j < r->count; ++j) r->slot[j].checked = (i == j);
            r->focus = (int)i;
            refresh_list(TRUE);
            status_text(L"已单独选中刚才的 TT 窗口。还可以勾选其他号一起增强。", FALSE);
            FlashWindow(g_window, TRUE);
            return;
        }
    }
}

static void row_text(HDC dc, const wchar_t *s, int x, int y, int width, HFONT font, COLORREF color) {
    RECT rc = {x, y, x + width, y + 20};
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &rc, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

static void draw_slot(const DRAWITEMSTRUCT *it) {
    TTRoster *r = &g_states[g_edition].roster;
    if (it->itemID >= r->count) return;
    TTSlot *s = &r->slot[it->itemID];
    BOOL current = (int)it->itemID == r->focus;
    RECT rc = it->rcItem;
    HDC dc = it->hDC;
    SetBkMode(dc, TRANSPARENT);
    FillRect(dc, &rc, g_background);
    rc.bottom -= 4;
    HBRUSH brush = CreateSolidBrush(current ? RGB(36,43,77) : RGB(22,26,42));
    HPEN pen = CreatePen(PS_SOLID, 1, current ? RGB(112,124,217) : RGB(41,47,71));
    HGDIOBJ p = SelectObject(dc, pen), b = SelectObject(dc, brush);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, 10, 10);
    SelectObject(dc, p); SelectObject(dc, b);
    DeleteObject(brush); DeleteObject(pen);
    int x = rc.left + 12, y = rc.top + 23;
    pen = CreatePen(PS_SOLID, 1, s->checked ? RGB(141,155,255) : RGB(119,129,157));
    brush = CreateSolidBrush(s->checked ? RGB(98,109,210) : RGB(15,19,32));
    p = SelectObject(dc, pen); b = SelectObject(dc, brush);
    RoundRect(dc, x, y, x + 20, y + 20, 5, 5);
    SelectObject(dc, p); SelectObject(dc, b);
    DeleteObject(brush); DeleteObject(pen);
    if (s->checked) {
        HPEN tick = CreatePen(PS_SOLID, 2, RGB(255,255,255));
        p = SelectObject(dc, tick);
        MoveToEx(dc, x + 4, y + 10, NULL);
        LineTo(dc, x + 9, y + 15); LineTo(dc, x + 16, y + 5);
        SelectObject(dc, p); DeleteObject(tick);
    }
    x = rc.left + 44; y = rc.top;
    int width = rc.right - x - 6;
    wchar_t line[150];
    const wchar_t *name = s->note[0] ? s->note : s->label[0] ? s->label : L"TT 语音";
    StringCchPrintfW(line, 150, L"%02u   %ls", it->itemID + 1, name);
    row_text(dc, line, x, y + 3, width - (s->holding ? 90 : 0), g_font, RGB(238,241,255));
    if (s->holding) {
        StringCchPrintfW(line, 150, L"保持 %d kbps", s->held_rate);
        row_text(dc, line, rc.right - 97, y + 3, 94, g_small_font, RGB(101,229,190));
    }
    FILETIME local;
    SYSTEMTIME birth = {0};
    if (FileTimeToLocalFileTime(&s->key.created, &local)) FileTimeToSystemTime(&local, &birth);
    StringCchPrintfW(line, 150, L"PID %lu    ·    %02u:%02u:%02u 启动", s->key.pid,
                     (unsigned)birth.wHour, (unsigned)birth.wMinute, (unsigned)birth.wSecond);
    row_text(dc, line, x, y + 23, width, g_small_font, RGB(161,173,204));
    row_text(dc, s->detail[0] ? s->detail : L"已找到音频引擎", x, y + 43, width, g_small_font,
             s->error ? RGB(255,155,155) : RGB(189,204,236));
}

static void create_roster(void) {
    HWND label = make_control(0, L"STATIC", L"增强窗口", 0, LIST_LEFT, 56, 124, 26, 0);
    set_font(label, g_title_font);
    make_control(0, L"BUTTON", L"刷新", BS_OWNERDRAW | WS_TABSTOP, 840, 50, 68, 32, IDC_REFRESH);
    g_summary = make_control(0, L"STATIC", L"正在查找 TT 窗口…", 0, LIST_LEFT, 94, LIST_WIDTH, 24, 0);
    make_control(0, L"BUTTON", L"全选", BS_OWNERDRAW | WS_TABSTOP, LIST_LEFT, 121, 70, 33, IDC_SELECT_ALL);
    make_control(0, L"BUTTON", L"清空", BS_OWNERDRAW | WS_TABSTOP, 655, 121, 70, 33, IDC_SELECT_NONE);
    g_pick = make_control(0, L"BUTTON", L"点窗口选号", BS_OWNERDRAW | WS_TABSTOP, 732, 121, 176, 33, IDC_PICK);
    g_list = make_control(0, L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NODATA |
              LBS_OWNERDRAWFIXED | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, LIST_LEFT, 166, LIST_WIDTH, 5*ROW_HEIGHT, IDC_INSTANCES);
    SendMessageW(g_list, LB_SETITEMHEIGHT, 0, ROW_HEIGHT);
    g_list_proc = (WNDPROC)SetWindowLongPtrW(g_list, GWLP_WNDPROC, (LONG_PTR)list_proc);
    g_hint = make_control(0, L"STATIC", L"", 0, LIST_LEFT, 520, LIST_WIDTH, 25, 0);
    set_font(g_hint, g_small_font);
    g_note = make_control(0, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, LIST_LEFT, 551, 216, 29, IDC_NOTE);
    SendMessageW(g_note, EM_SETLIMITTEXT, 32, 0);
    make_control(0, L"BUTTON", L"备注当前号", BS_OWNERDRAW | WS_TABSTOP, 800, 548, 108, 34, IDC_NAME);
    g_locate = make_control(0, L"BUTTON", L"定位当前窗口", BS_OWNERDRAW | WS_TABSTOP, LIST_LEFT, 597, 156, 36, IDC_LOCATE);
    g_stop = make_control(0, L"BUTTON", L"停止所选保持", BS_OWNERDRAW | WS_TABSTOP, 742, 597, 166, 36, IDC_STOP);
    label = make_control(0, L"STATIC", L"勾选决定批量操作范围，已开启的保持独立运行。\n窗口退出后会移除备注和保持。", 0, LIST_LEFT, 648, LIST_WIDTH, 54, 0);
    set_font(label, g_small_font);
    refresh_list(TRUE);
}

static BOOL panel_command(int id, int notice) {
    TTRoster *r = &g_states[g_edition].roster;
    if (id == IDC_INSTANCES && notice == LBN_SELCHANGE) {
        focus_row((int)SendMessageW(g_list, LB_GETCURSEL, 0, 0), FALSE);
        return TRUE;
    }
    if (notice != BN_CLICKED || id < IDC_SELECT_ALL || id > IDC_STOP) return FALSE;
    TTSlot *s = tt_focused(r);
    if (id == IDC_REFRESH) { g_reload = TRUE; start_metric(); return TRUE; }
    if (manual_busy() || g_closing) return TRUE;
    if (id == IDC_PICK) {
        if (g_pick_until) { stop_picking(); return TRUE; }
        g_pick_until = GetTickCount64() + 15000;
        SetTimer(g_window, IDT_PICK, 150, NULL);
        SetWindowTextW(g_pick, L"取消选号");
        SetWindowTextW(g_hint, L"15 秒内点一下目标 TT 窗口，将只勾选该号");
        return TRUE;
    }
    stop_picking();
    if (id == IDC_SELECT_ALL || id == IDC_SELECT_NONE) {
        r->preselected = FALSE;
        for (unsigned i = 0; i < r->count; ++i) r->slot[i].checked = (id == IDC_SELECT_ALL);
        refresh_list(FALSE);
        status_text(id == IDC_SELECT_ALL ? L"已勾选列表中的全部窗口。" : L"已清空勾选，之前的保持不受影响。", FALSE);
    } else if (id == IDC_STOP) {
        stop_selected();
        status_text(L"所选窗口已停止自动保持，当前设置不回退。", FALSE);
    } else if (id == IDC_NAME && s && tt_instance_equal(&g_note_key, &s->key)) {
        GetWindowTextW(g_note, s->note, 33);
        InvalidateRect(g_list, NULL, TRUE);
        status_text(L"备注仅在这个 TT 窗口存活期间使用。", FALSE);
    } else if (id == IDC_LOCATE && s) {
        if (same_window(s->window, &s->owner)) {
            if (IsIconic(s->window)) ShowWindowAsync(s->window, SW_RESTORE);
            SetForegroundWindow(s->window);
            FlashWindow(s->window, TRUE);
        } else status_text(L"没有对应的可见主窗口，请从托盘打开后刷新。", TRUE);
    }
    return TRUE;
}

static void select_edition(TTEdition edition) {
    if (g_busy || edition == g_edition || edition < TT_EDITION_GAME || edition >= TT_EDITION_COUNT) return;
    EditionState *previous = &g_states[g_edition];
    GetWindowTextW(g_rate, previous->input, (int)(sizeof(previous->input) / sizeof(previous->input[0])));
    previous->hold_checked = SendMessageW(g_hold, BM_GETCHECK, 0, 0) == BST_CHECKED;
    stop_picking();
    g_edition = edition;
    EnableWindow(g_mono, TRUE);
    EnableWindow(g_stereo, TRUE);
    EditionState *state = &g_states[edition];
    ++g_metric_generation;
    InvalidateRect(g_game, NULL, TRUE); InvalidateRect(g_entertainment, NULL, TRUE);
    SetWindowTextW(g_rate, state->input);
    SendMessageW(g_hold, BM_SETCHECK, state->hold_checked ? BST_CHECKED : BST_UNCHECKED, 0);
    refresh_list(TRUE);
    wchar_t saved_status[256];
    StringCchCopyW(saved_status, sizeof(saved_status) / sizeof(saved_status[0]), state->status);
    status_for(edition, saved_status, state->status_error);
    if (state->path[0]) show_location(state->path);
    else {
        SetWindowTextW(g_location, L"TT：正在自动查找…");
        start_location();
    }
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CREATE: {
            g_window = window;
            for (int i = 0; i < TT_EDITION_COUNT; ++i) {
                g_states[i].roster.focus = -1;
                g_states[i].hold_checked = TRUE;
                StringCchCopyW(g_states[i].input, 16, L"192");
                StringCchCopyW(g_states[i].status, 256, L"等待操作。");
            }
            g_background = CreateSolidBrush(RGB(10, 12, 21));
            g_edit_background = CreateSolidBrush(RGB(27, 32, 49));
            g_status_color = RGB(171, 184, 211);
            g_font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
            g_title_font = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
            g_big_font = CreateFontW(-44, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            g_small_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
            g_header_icon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP_ICON),
                                            IMAGE_ICON, 28, 28, LR_DEFAULTCOLOR);
            HWND avatar = make_control(0, L"STATIC", L"", SS_ICON | SS_CENTERIMAGE, 20, 10, 28, 28, 0);
            if (avatar && g_header_icon) SendMessageW(avatar, STM_SETICON, (WPARAM)g_header_icon, 0);
            HWND title = make_control(0, L"STATIC", L"克克咪 TT语音增强", 0, 56, 14, 374, 28, 0);
            set_font(title, g_title_font);
            make_control(0, L"BUTTON", L"—", WS_TABSTOP | BS_OWNERDRAW, 848, 8, 35, 32, IDC_MINIMIZE);
            make_control(0, L"BUTTON", L"×", WS_TABSTOP | BS_OWNERDRAW, 887, 8, 32, 32, IDC_CLOSE);
            HWND caption = make_control(0, L"STATIC", L"实时上行码率", 0, 22, 55, 200, 22, 0);
            set_font(caption, g_small_font);
            HWND edition_label = make_control(0, L"STATIC", L"版本", 0, 282, 59, 43, 20, 0);
            set_font(edition_label, g_small_font);
            g_game = make_control(0, L"BUTTON", L"开黑版", WS_TABSTOP | BS_OWNERDRAW, 326, 50, 105, 32, IDC_GAME);
            g_entertainment = make_control(0, L"BUTTON", L"娱乐版", WS_TABSTOP | BS_OWNERDRAW, 438, 50, 105, 32, IDC_ENTERTAINMENT);
            g_live = make_control(0, L"STATIC", L"--", SS_LEFT, 18, 74, 205, 60, 0);
            set_font(g_live, g_big_font);
            HWND unit = make_control(0, L"STATIC", L"Kbps", 0, 220, 105, 60, 20, 0);
            set_font(unit, g_small_font);
            g_extrema = make_control(0, L"STATIC", L"谷值 --     峰值 --", SS_RIGHT, 294, 105, 250, 22, 0);
            set_font(g_extrema, g_small_font);
            HWND graph_label = make_control(0, L"STATIC", L"最近 30 秒 · 实时音频发送", 0, 22, 140, 490, 22, 1025);
            set_font(graph_label, g_small_font);
            HWND from = make_control(0, L"STATIC", L"30 秒前", 0, 20, 337, 100, 20, 0);
            HWND now = make_control(0, L"STATIC", L"现在", SS_RIGHT, 488, 337, 60, 20, 0);
            set_font(from, g_small_font); set_font(now, g_small_font);
            g_metric_state = make_control(0, L"STATIC", L"推流状态：正在检测", 0, 24, 365, 500, 24, 0);

            g_current = make_control(0, L"STATIC", L"当前配置：尚未读取", 0, 24, 406, 335, 25, IDC_CURRENT);
            make_control(0, L"BUTTON", L"读取当前配置", WS_TABSTOP | BS_OWNERDRAW,
                                  397, 399, 146, 36, IDC_READ);
            make_control(0, L"STATIC", L"目标码率", 0, 24, 454, 80, 25, 0);
            g_rate = make_control(0, L"EDIT", L"192",
                                  WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                  110, 447, 95, 31, IDC_RATE);
            SendMessageW(g_rate, EM_SETLIMITTEXT, 3, 0);
            make_control(0, L"STATIC", L"kbps（6–192）", 0, 216, 454, 150, 25, 0);
            make_control(0, L"BUTTON", L"应用码率", WS_TABSTOP | BS_OWNERDRAW,
                                   397, 445, 146, 36, IDC_APPLY);
            g_hold = make_control(0, L"BUTTON", L"应用后自动保持勾选窗口的码率",
                                  WS_TABSTOP | BS_AUTOCHECKBOX, 24, 492, 465, 27, IDC_HOLD);
            SendMessageW(g_hold, BM_SETCHECK, BST_CHECKED, 0);
            make_control(0, L"STATIC", L"声道（保持码率）", 0, 24, 541, 180, 25, 0);
            g_mono = make_control(0, L"BUTTON", L"设为单声道", WS_TABSTOP | BS_OWNERDRAW,
                                  246, 530, 141, 36, IDC_MONO);
            g_stereo = make_control(0, L"BUTTON", L"设为双声道", WS_TABSTOP | BS_OWNERDRAW,
                                    397, 530, 146, 36, IDC_STEREO);
            g_status = make_control(0, L"STATIC", L"等待操作。", SS_LEFT, 24, 584, 520, 46, IDC_STATUS);
            g_location = make_control(0, L"STATIC", L"TT：正在自动查找…", SS_PATHELLIPSIS | SS_NOPREFIX,
                                      24, 638, 318, 24, IDC_LOCATION);
            set_font(g_location, g_small_font);
            make_control(0, L"BUTTON", L"选择 TT", WS_TABSTOP | BS_OWNERDRAW,
                         347, 629, 93, 35, IDC_CHOOSE_TT);
            make_control(0, L"BUTTON", L"启动 TT", WS_TABSTOP | BS_OWNERDRAW,
                         448, 629, 95, 35, IDC_START_TT);
            HWND note = make_control(0, L"STATIC", L"曲线显示最近 30 秒的实际发送值，可能与目标值不同。",
                                     0, 24, 680, 520, 22, 0);
            set_font(note, g_small_font);
            create_roster();
            if (!SetTimer(window, IDT_HOLD, 1000, NULL)) {
                for (int i = 0; i < TT_EDITION_COUNT; ++i) g_states[i].hold_checked = FALSE;
                SendMessageW(g_hold, BM_SETCHECK, BST_UNCHECKED, 0);
                status_text(L"无法启动自动保持计时器。", TRUE);
            }
            SetTimer(window, IDT_METRIC, 1000, NULL);
            PostMessageW(window, WM_START_METRIC, 0, 0);
            PostMessageW(window, WM_START_LOCATION, 0, 0);
            return 0;
        }
        case WM_COMMAND:
            if (g_closing || panel_command(LOWORD(wparam), HIWORD(wparam))) return 0;
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_GAME) {
                select_edition(TT_EDITION_GAME); return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_ENTERTAINMENT) {
                select_edition(TT_EDITION_ENTERTAINMENT); return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_MINIMIZE) {
                ShowWindow(window, SW_MINIMIZE); return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_CLOSE) {
                SendMessageW(window, WM_CLOSE, 0, 0); return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_CHOOSE_TT) {
                choose_tt(); return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_START_TT) {
                start_tt(); return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_READ) {
                start_operation(g_edition, FALSE, 0, FALSE, 0); return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && (LOWORD(wparam) == IDC_MONO || LOWORD(wparam) == IDC_STEREO)) {
                start_operation(g_edition, FALSE, 0, FALSE, LOWORD(wparam) == IDC_STEREO ? 2 : 1);
                return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_APPLY) {
                wchar_t input[16], *end = NULL;
                GetWindowTextW(g_rate, input, (int)(sizeof(input) / sizeof(input[0])));
                long rate = wcstol(input, &end, 10);
                if (!input[0] || !end || *end || rate < TT_MIN_KBPS || rate > TT_MAX_KBPS) {
                    status_text(L"请输入 6–192 之间的整数码率。", TRUE);
                    return 0;
                }
                start_operation(g_edition, TRUE, (int)rate, FALSE, 0);
                return 0;
            }
            if (HIWORD(wparam) == BN_CLICKED && LOWORD(wparam) == IDC_HOLD) {
                g_states[g_edition].hold_checked = SendMessageW(g_hold, BM_GETCHECK, 0, 0) == BST_CHECKED;
                if (!g_states[g_edition].hold_checked) {
                    stop_selected();
                    status_text(L"所选窗口的自动保持已关闭。其他窗口继续保持。", FALSE);
                } else {
                    status_text(L"点击“应用码率”后开始自动保持。", FALSE);
                }
                return 0;
            }
            break;
        case WM_TIMER:
            if (wparam == IDT_PICK && g_pick_until) { pick_window(); return 0; }
            if (wparam == IDT_HOLD && !g_busy && !g_closing && !g_pick_until) {
                ULONGLONG now = GetTickCount64();
                for (int i = 0; i < TT_EDITION_COUNT && !g_busy; ++i) {
                    TTRoster *r = &g_states[i].roster;
                    for (unsigned j = 0; j < r->count; ++j) {
                        if (r->slot[j].holding && now >= r->slot[j].next_hold) {
                            start_operation((TTEdition)i, TRUE, 0, TRUE, 0);
                            break;
                        }
                    }
                }
            } else if (wparam == IDT_METRIC && !g_closing) chart_tick();
            return 0;
        case WM_START_METRIC:
            start_metric(); return 0;
        case WM_START_LOCATION:
            start_location(); return 0;
        case WM_METRIC_DONE: {
            MetricWork *work = (MetricWork *)lparam;
            g_metric_busy = FALSE;
            if (!g_closing && work->edition == g_edition && work->generation == g_metric_generation)
                finish_metric(work);
            else if (!g_closing)
                PostMessageW(window, WM_START_METRIC, 0, 0);
            free(work);
            finish_close_if_ready(window);
            return 0;
        }
        case WM_LOCATION_DONE: {
            LocationWork *work = (LocationWork *)lparam;
            TTEdition edition = work->edition;
            EditionState *state = &g_states[edition];
            g_location_busy = FALSE;
            if (!g_closing && work->generation == state->location_generation) {
                wchar_t normalized[TT_PATH_CAP];
                if (work->location.code == TT_LOCATION_FOUND &&
                    tt_location_validate_for(edition, work->location.path, normalized)) {
                    StringCchCopyW(state->path, TT_PATH_CAP, normalized);
                    if (edition == g_edition) show_location(state->path);
                    if (work->location.source != TT_LOCATION_SAVED && !tt_location_save_for(edition, state->path))
                        status_for(edition, L"已找到 TT，但无法保存位置；下次可能需要重新选择。", TRUE);
                } else if (edition == g_edition) {
                    if (work->location.code == TT_LOCATION_MULTIPLE)
                        SetWindowTextW(g_location, L"TT：找到多个候选，请手动选择");
                    else if (work->location.code == TT_LOCATION_INCOMPLETE)
                        SetWindowTextW(g_location, L"TT：自动查找未完成，请手动选择");
                    else SetWindowTextW(g_location, L"TT：未找到，请手动选择");
                }
            }
            free(work);
            if (!g_closing && edition != g_edition && !g_states[g_edition].path[0]) start_location();
            finish_close_if_ready(window);
            return 0;
        }
        case WM_WORK_DONE:
            finish_work((Work *)lparam); return 0;
        case WM_MEASUREITEM:
            if (wparam == IDC_INSTANCES) { ((MEASUREITEMSTRUCT *)lparam)->itemHeight = ROW_HEIGHT; return TRUE; }
            break;
        case WM_CTLCOLORLISTBOX: return (LRESULT)g_background;
        case WM_DRAWITEM:
            if (wparam == IDC_INSTANCES) { draw_slot((const DRAWITEMSTRUCT *)lparam); return TRUE; }
            draw_button((const DRAWITEMSTRUCT *)lparam); return TRUE;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            SetBkColor((HDC)wparam, RGB(10, 12, 21));
            SetTextColor((HDC)wparam, (HWND)lparam == g_status ? g_status_color :
                         (HWND)lparam == g_live ? RGB(249, 250, 255) : RGB(180, 193, 217));
            return (LRESULT)g_background;
        case WM_CTLCOLOREDIT:
            SetBkColor((HDC)wparam, RGB(27, 32, 49));
            SetTextColor((HDC)wparam, RGB(240, 243, 255));
            return (LRESULT)g_edit_background;
        case WM_NCHITTEST: {
            POINT point = {(short)LOWORD(lparam), (short)HIWORD(lparam)};
            ScreenToClient(window, &point);
            if (point.y >= 0 && point.y < 44 && point.x >= 0 && point.x < 840) return HTCAPTION;
            break;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(window, &ps);
            paint_chart(dc);
            RECT divider = {561, 52, 562, 689};
            FillRect(dc, &divider, g_edit_background);
            EndPaint(window, &ps);
            return 0;
        }
        case WM_ERASEBKGND: {
            RECT rect;
            GetClientRect(window, &rect);
            FillRect((HDC)wparam, &rect, g_background);
            return 1;
        }
        case WM_CLOSE:
            if (g_running) {
                for (unsigned i = 0; i < g_running->count; ++i)
                    InterlockedExchange(&g_running->jobs[i].cancelled, TRUE);
                status_text(L"已取消排队操作，当前窗口处理完后关闭。", FALSE);
            }
            KillTimer(window, IDT_HOLD);
            KillTimer(window, IDT_PICK);
            g_closing = TRUE;
            KillTimer(window, IDT_METRIC);
            finish_close_if_ready(window);
            return 0;
        case WM_DESTROY:
            if (g_header_icon) DestroyIcon(g_header_icon);
            if (g_font) DeleteObject(g_font);
            if (g_title_font) DeleteObject(g_title_font);
            if (g_big_font) DeleteObject(g_big_font);
            if (g_small_font) DeleteObject(g_small_font);
            if (g_background) DeleteObject(g_background);
            if (g_edit_background) DeleteObject(g_edit_background);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command_line, int show) {
    (void)previous; (void)command_line;
    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP_ICON));
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"TTBitrateControllerWindow";
    if (!RegisterClassW(&wc)) return 1;
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int x = work.left + ((work.right - work.left) - WINDOW_WIDTH) / 2;
    int y = work.top + ((work.bottom - work.top) - WINDOW_HEIGHT) / 2;
    HWND window = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"克克咪 TT语音增强",
                                  WS_POPUP | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                                  x, y, WINDOW_WIDTH, WINDOW_HEIGHT,
                                  NULL, NULL, instance, NULL);
    if (!window) return 1;
    HRGN region = CreateRoundRectRgn(0, 0, WINDOW_WIDTH + 1, WINDOW_HEIGHT + 1, 20, 20);
    if (region && !SetWindowRgn(window, region, TRUE)) DeleteObject(region);
    ShowWindow(window, show);
    UpdateWindow(window);
    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return (int)message.wParam;
}

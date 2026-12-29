/* Build ONLY with -DTT_FAKE_TARGET. No desktop interaction, saved settings or live TT. */
#ifndef TT_FAKE_TARGET
#error This test requires the isolated TT fixtures
#endif
#include "../../src/ui/ui.c"
#include <assert.h>
#include "../../src/client/window_link.h"

/* Avoid any client discovery or writes outside the fixtures. */
TTLocation tt_location_find_for(TTEdition ed) { (void)ed; return (TTLocation){0}; }
BOOL tt_location_validate_for(TTEdition ed, const wchar_t *path, wchar_t *dst) {
    (void)ed; (void)path; (void)dst; return FALSE;
}
BOOL tt_location_save_for(TTEdition ed, const wchar_t *path) {
    (void)ed; (void)path; abort();
}
TTLaunch tt_location_start_for(TTEdition ed, const wchar_t *path) {
    (void)ed; (void)path; abort();
}

static void pump(void) {
    ULONGLONG end = GetTickCount64() + 15000;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g_busy && !g_metric_busy && !g_location_busy) return;
        if (GetTickCount64() > end) { puts("Worker timeout"); exit(2); }
        Sleep(5);
    }
}
#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr,"Fail %d: %s\n",__LINE__,#test); exit(1); } } while(0)
static void click(int id) {
    SendMessageW(g_window,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),(LPARAM)GetDlgItem(g_window,id));
    pump();
}
static void row(int index, int x) {
    SendMessageW(g_list,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,ROW_HEIGHT*index+30));
    pump();
}
static void apply(const wchar_t *value) {
    SetWindowTextW(g_rate,value);
    click(IDC_APPLY);
}
static int read_rate(TTEdition ed, TTSlot *s) {
    TTResult result = tt_read_instance(ed, &s->key);
    if (result.code != TT_OK) fprintf(stderr,"read error %s %lu\n",tt_code_name(result.code),result.system_error);
    CHECK(result.code == TT_OK);
    return result.config.bitrate;
}
static void owner_checks(void) {
    TTTree tree = {.count=4,.node={
        {{10,{1,0}},0,TRUE,FALSE},{{11,{2,0}},10,FALSE,FALSE},
        {{12,{3,0}},11,FALSE,FALSE},{{13,{4,0}},10,FALSE,FALSE}
    }};
    TTInstanceList l = {.count=1,.processes=4,.rows={{12,{3,0}}}};
    TTRoster r={0};
    tt_link_windows(&tree,&l);
    tt_sync_roster(&r,&l,TT_TARGET_FOUND);
    CHECK(l.clients==1 && r.slot[0].owner.pid==10 && tt_checked(&r)==1);
    tree.node[1].hidden_main=TRUE;
    tt_link_windows(&tree,&l);
    CHECK(!l.owners[0].pid && l.clients==2);
    tree.node[1].hidden_main=FALSE;
    l.incomplete=TRUE;
    tt_link_windows(&tree,&l);
    CHECK(!l.owners[0].pid);
    l.incomplete=FALSE;
    r.slot[0].window=(HWND)(uintptr_t)1;
    r.slot[0].label[0]=L'A';
    CHECK(tt_sync_roster(&r,&l,TT_TARGET_SYSTEM));
    CHECK(!r.slot[0].owner.pid && !r.slot[0].window && !r.slot[0].label[0] && !tt_checked(&r));
    r=(TTRoster){0};
    tt_link_windows(&tree,&l);
    tt_sync_roster(&r,&l,TT_TARGET_FOUND);
    tree.node[3].visible=TRUE;
    tree.node[3].parent=0;
    tt_link_windows(&tree,&l);
    tt_sync_roster(&r,&l,TT_TARGET_FOUND);
    CHECK(l.clients==2 && tt_checked(&r)==0);
    l.count=2; l.rows[1]=tree.node[3].key;
    tt_link_windows(&tree,&l);
    CHECK(l.owners[0].pid==10 && l.owners[1].pid==13);
    tree.node[3].visible=FALSE; tree.node[3].parent=10;
    tt_link_windows(&tree,&l);
    CHECK(!l.owners[0].pid && !l.owners[1].pid);
    l.count=1; tree.node[0].key.created.dwLowDateTime=5;
    tt_link_windows(&tree,&l);
    CHECK(!l.owners[0].pid);
    puts("PASS direct, child and grandchild windows, separate roots, shared host ambiguity and reused parent PID");
}
static void roster_checks(void) {
    TTRoster r = {0};
    TTInstanceList sample = {.count=2, .processes=2, .rows={{900,{4,0}},{901,{2,0}}}};
    CHECK(tt_sync_roster(&r,&sample,TT_TARGET_MULTIPLE));
    CHECK(tt_checked(&r)==0 && r.slot[0].key.pid==901);
    r.slot[0].checked=r.slot[0].holding=TRUE;
    r.slot[0].note[0]=L'A';
    TTInstance old = r.slot[0].key;
    TTInstanceList partial = { .count=1, .processes=2, .rows={{900,{4,0}}},
        .incomplete=TRUE, .unavailable_count=1, .unavailable={901} };
    tt_sync_roster(&r,&partial,TT_TARGET_ACCESS);
    CHECK(r.count==2 && r.slot[0].checked && r.slot[0].holding && r.slot[0].note[0]==L'A');
    TTRoster single={0};
    TTInstanceList one={.count=1,.processes=1,.rows={{900,{4,0}}}};
    tt_sync_roster(&single,&one,TT_TARGET_FOUND);
    CHECK(tt_checked(&single)==1);
    one.processes++;
    tt_sync_roster(&single,&one,TT_TARGET_FOUND);
    CHECK(!tt_checked(&single));
    puts("PASS incomplete scan retains identity and arrival of another process cancels preselection");
    sample.rows[1].created.dwLowDateTime++;
    CHECK(tt_sync_roster(&r,&sample,TT_TARGET_MULTIPLE));
    CHECK(tt_slot_index(&r,&old)==-1 && !tt_checked(&r) && !r.slot[0].holding && !r.slot[0].note[0]);
    sample.count=1;
    tt_sync_roster(&r,&sample,TT_TARGET_FOUND);
    CHECK(!tt_checked(&r));
    puts("PASS replacement PID, restart and removal do not inherit selection, hold or label");
}
int main(int argc, char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);
    CHECK(argc==4 && wcscmp(tt_edition_executable(TT_EDITION_GAME),L"TTVoiceTest.exe")==0);
    owner_checks();
    roster_checks();
    WNDCLASSW wc={0};
    wc.lpfnWndProc=window_proc;
    wc.hInstance=GetModuleHandleW(NULL);
    wc.lpszClassName=L"KekemiHiddenRosterTest";
    CHECK(RegisterClassW(&wc));
    CHECK(CreateWindowExW(0,wc.lpszClassName,L"Test",WS_POPUP | WS_CLIPCHILDREN,0,0,
                          WINDOW_WIDTH,WINDOW_HEIGHT,NULL,NULL,wc.hInstance,NULL));
    CHECK(!IsWindowVisible(g_window));
    KillTimer(g_window,IDT_METRIC);
    KillTimer(g_window,IDT_HOLD);
    pump();
    TTRoster *a=&g_states[TT_EDITION_GAME].roster, *b=&g_states[TT_EDITION_ENTERTAINMENT].roster;
    printf("rows=%u selected=%u\n",a->count,tt_checked(a));
    CHECK(a->count==2 && tt_checked(a)==0 && SendMessageW(g_list,LB_GETCOUNT,0,0)==2);
    CHECK(a->slot[0].key.pid==strtoul(argv[1],NULL,10) && a->slot[1].key.pid==strtoul(argv[2],NULL,10));
    CHECK(read_rate(TT_EDITION_GAME,&a->slot[0])==64 && read_rate(TT_EDITION_GAME,&a->slot[1])==96);
    apply(L"180");
    CHECK(!a->slot[0].has_config && !a->slot[1].has_config);
    row(1,20);
    CHECK(a->focus==1 && tt_checked(a)==1 && a->slot[1].checked);
    SetWindowTextW(g_note,L"测试二号");
    click(IDC_NAME);
    row(0,80);
    CHECK(a->focus==0 && tt_checked(a)==1 && a->slot[1].checked);
    apply(L"128");
    CHECK(!a->slot[0].holding && a->slot[1].holding && a->slot[1].held_rate==128);
    CHECK(read_rate(TT_EDITION_GAME,&a->slot[0])==64 && read_rate(TT_EDITION_GAME,&a->slot[1])==128);
    puts("PASS no selection, second-only, preview does not retarget");
    click(IDC_SELECT_ALL);
    CHECK(tt_checked(a)==2);
    apply(L"160");
    CHECK(a->slot[0].holding && a->slot[1].holding);
    CHECK(read_rate(TT_EDITION_GAME,&a->slot[0])==160 && read_rate(TT_EDITION_GAME,&a->slot[1])==160);
    puts("PASS two same-edition clients configured and read back");
    click(IDC_ENTERTAINMENT);
    CHECK(b->count==1 && tt_checked(b)==0 && b->slot[0].key.pid==strtoul(argv[3],NULL,10));
    CHECK(read_rate(TT_EDITION_ENTERTAINMENT,&b->slot[0])==48);
    row(0,20);
    apply(L"112");
    CHECK(b->slot[0].holding);
    Sleep(1800);
    CHECK(read_rate(TT_EDITION_GAME,&a->slot[0])==64 && read_rate(TT_EDITION_GAME,&a->slot[1])==96);
    CHECK(read_rate(TT_EDITION_ENTERTAINMENT,&b->slot[0])==48);
    for (int i=0;i<2;++i) a->slot[i].next_hold=0;
    b->slot[0].next_hold=0;
    for (int i=0;i<2;++i) { SendMessageW(g_window,WM_TIMER,IDT_HOLD,0); pump(); }
    CHECK(read_rate(TT_EDITION_GAME,&a->slot[0])==160 && read_rate(TT_EDITION_GAME,&a->slot[1])==160);
    CHECK(read_rate(TT_EDITION_ENTERTAINMENT,&b->slot[0])==112);
    puts("PASS simulated client resets, all three holds independently restored");
    click(IDC_GAME);
    CHECK(a->slot[1].note[0] && tt_checked(a)==2);
    click(IDC_SELECT_NONE);
    row(0,18);
    click(IDC_STOP);
    CHECK(!a->slot[0].holding && a->slot[1].holding && b->slot[0].holding);
    /* Simulate loss of the first row between UI scan and click. */
    a->slot[0].key.created.dwLowDateTime++;
    click(IDC_SELECT_ALL);
    apply(L"144");
    CHECK(a->slot[0].error && !a->slot[0].holding && a->slot[1].holding && a->slot[1].held_rate==144);
    click(IDC_REFRESH);
    CHECK(tt_checked(a)==1 && !a->slot[0].checked && !a->slot[0].holding && a->slot[1].checked);
    CHECK(read_rate(TT_EDITION_GAME,&a->slot[0])==160 && read_rate(TT_EDITION_GAME,&a->slot[1])==144);
    CHECK(read_rate(TT_EDITION_ENTERTAINMENT,&b->slot[0])==112);
    puts("PASS stop one only, reject stale identity, continue valid rows, refresh");
    Work *batch=calloc(1,sizeof(*batch));
    CHECK(batch);
    batch->window=g_window;
    batch->count=2;
    batch->apply=TRUE;
    for (int i=0;i<2;++i) { batch->jobs[i].key=a->slot[i].key; batch->jobs[i].desired=98; }
    g_running=batch;
    lock_controls(TRUE);
    SendMessageW(g_window,WM_CLOSE,0,0);
    CHECK(IsWindow(g_window) && g_closing && batch->jobs[0].cancelled && batch->jobs[1].cancelled);
    worker_main(batch);
    pump();
    CHECK(!IsWindow(g_window));
    CHECK(read_rate(TT_EDITION_GAME,&a->slot[0])==160 && read_rate(TT_EDITION_GAME,&a->slot[1])==144);
    puts("PASS close cancels pending writes and waits for worker exit");
    return 0;
}

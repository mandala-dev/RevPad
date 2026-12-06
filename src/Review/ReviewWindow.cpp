#include "Scanner.h"
#include "ProjectTools.h"
#include "ReviewIds.h"
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace
{
struct State
{
    fs::path             root, engine, active;
    bool build = false;
    HWND                 editor{}, dlg{}, list{};
    bool                 dark = false, high = false, complete = false, inGit = false;
    COLORREF             background{}, surface{}, text{}, muted{}, border{};
    HBRUSH               bgBrush{}, surfaceBrush{};
    std::vector<Finding> findings, pending;
    std::wstring         progress = L"Starting workspace review...";
    std::mutex           mutex;
    std::atomic_bool     stop{false};
    std::thread          worker;
    bool                 done = false;
    int                  scale(int px) const { return MulDiv(px, GetDpiForWindow(dlg), 96); }
    bool                 all() const { return IsDlgButtonChecked(dlg, IDC_ALL) == BST_CHECKED; }
    Finding*             selected()
    {
        int     index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        LVITEMW item{LVIF_PARAM};
        item.iItem = index;
        return index >= 0 && ListView_GetItem(list, &item) ? &findings.at(item.lParam) : nullptr;
    }
    void add(size_t index)
    {
        auto& f = findings[index];
        if (!build && !all() && !f.first.changed && !f.other.changed)
            return;
        LVITEMW item{LVIF_TEXT | LVIF_PARAM};
        item.iItem   = ListView_GetItemCount(list);
        item.pszText = f.kind.data();
        item.lParam  = index;
        int  row     = ListView_InsertItem(list, &item);
        auto path    = [](const Spot& s) { return s.file.generic_wstring() + L":" + std::to_wstring(s.line); };
        auto first   = f.first.file.empty() ? std::wstring{} : path(f.first);
        ListView_SetItemText(list, row, 1, f.detail.data());
        ListView_SetItemText(list, row, 2, first.data());
        if (!f.other.file.empty())
        {
            auto second = path(f.other);
            ListView_SetItemText(list, row, 3, second.data());
        }
    }
    void selection()
    {
        auto f = selected();
        EnableWindow(GetDlgItem(dlg, IDC_OPEN), f && !f->first.file.empty());
        EnableWindow(GetDlgItem(dlg, IDC_OTHER), f && !f->other.file.empty());
        std::wstring preview = build && f ? f->detail + L"\r\n" : L"";
        if (f)
            for (auto s : {&f->first, &f->other})
                if (!s->file.empty())
                {
                    preview += s->file.generic_wstring() + L":" + std::to_wstring(s->line) + L"\r\n";
                    std::ifstream in(root / s->file);
                    std::string   line;
                    for (int i = 1; i <= std::min(s->end, s->line + 3) && std::getline(in, line); ++i)
                        if (i >= s->line)
                            preview += Wide(line) + L"\r\n";
                }
        SetDlgItemTextW(dlg, IDC_PREVIEW, preview.c_str());
    }
    void refresh(bool rebuild)
    {
        std::wstring         label;
        std::vector<Finding> batch;
        bool                 finished, git = false;
        {
            std::lock_guard lock(mutex);
            batch.swap(pending);
            label    = progress;
            finished = done;
            if (done)
                git = inGit;
        }
        if (finished && !complete)
        {
            complete = true;
            if (!git)
            {
                CheckDlgButton(dlg, IDC_ALL, BST_CHECKED);
                EnableWindow(GetDlgItem(dlg, IDC_ALL), FALSE);
                rebuild = true;
            }
            KillTimer(dlg, 1);
        }
        size_t first = findings.size();
        for (auto& f : batch)
            findings.push_back(std::move(f));
        if (rebuild)
        {
            ListView_DeleteAllItems(list);
            first = 0;
        }
        for (size_t i = first; i < findings.size(); ++i)
            add(i);
        if (!build) label += L"   |   " + std::to_wstring(ListView_GetItemCount(list)) + L" of " + std::to_wstring(findings.size()) + L" findings";
        SetDlgItemTextW(dlg, IDC_STATUS, label.c_str());
    }
    void open(bool other)
    {
        auto f = selected();
        if (!f)
            return;
        auto& s = other ? f->other : f->first;
        if (s.file.empty() || !IsWindow(editor))
            return;
        auto           cmd = L"/path:\"" + (root / s.file).wstring() + L"\" /line:" + std::to_wstring(s.line);
        COPYDATASTRUCT data{101, static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)), cmd.data()};
        SendMessageW(editor, WM_COPYDATA, reinterpret_cast<WPARAM>(dlg), reinterpret_cast<LPARAM>(&data));
        SetForegroundWindow(editor);
    }
    void layout(int w, int h)
    {
        int pad = scale(10), top = scale(46), bottom = h - scale(32), preview = std::min(scale(125), h / 4);
        MoveWindow(list, pad, top, w - 2 * pad, std::max(1, bottom - preview - top - pad), TRUE);
        MoveWindow(GetDlgItem(dlg, IDC_PREVIEW), pad, bottom - preview, w - 2 * pad, preview, TRUE);
        MoveWindow(GetDlgItem(dlg, IDC_STATUS), pad, bottom + scale(4), w - 2 * pad, scale(24), TRUE);
        int width = std::max(300, w - 2 * pad - scale(20));
        int col   = 0;
        for (int percent : {17, 35, 24, 24})
        {
            int buildWidths[] = {0, 76, 24, 0};
            ListView_SetColumnWidth(list, col, width * (build ? buildWidths[col] : percent) / 100);
            ++col;
        }
    }
};
void paintButton(State& s, const DRAWITEMSTRUCT& d)
{
    bool     disabled = (d.itemState & ODS_DISABLED) != 0, pressed = (d.itemState & ODS_SELECTED) != 0;
    COLORREF fill = s.dark ? (disabled ? RGB(42, 45, 49) : pressed ? RGB(62, 74, 89)
                                                                   : RGB(56, 63, 72))
                           : GetSysColor(COLOR_BTNFACE);
    COLORREF ink  = disabled ? s.muted : s.text;
    auto     dc   = d.hDC;
    auto     rc   = d.rcItem;
    SetDCBrushColor(dc, fill);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, s.border);
    FrameRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
    wchar_t label[80];
    GetWindowTextW(d.hwndItem, label, 80);
    SetTextColor(dc, ink);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (d.itemState & ODS_FOCUS)
    {
        InflateRect(&rc, -3, -3);
        DrawFocusRect(dc, &rc);
    }
}
INT_PTR CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    auto s = reinterpret_cast<State*>(GetWindowLongPtrW(h, DWLP_USER));
    if (msg == WM_INITDIALOG)
    {
        s = reinterpret_cast<State*>(lp);
        SetWindowLongPtrW(h, DWLP_USER, lp);
        s->dlg  = h;
        s->list = GetDlgItem(h, IDC_LIST);
        HIGHCONTRASTW hc{sizeof(hc)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
        s->high = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
        s->dark &= !s->high;
        s->background   = s->dark ? RGB(32, 34, 37) : GetSysColor(COLOR_BTNFACE);
        s->surface      = s->dark ? RGB(38, 41, 46) : GetSysColor(COLOR_WINDOW);
        s->text         = s->dark ? RGB(242, 244, 246) : GetSysColor(COLOR_WINDOWTEXT);
        s->muted        = s->dark ? RGB(190, 197, 205) : GetSysColor(COLOR_GRAYTEXT);
        s->border       = s->dark ? RGB(133, 144, 157) : GetSysColor(COLOR_BTNSHADOW);
        s->bgBrush      = CreateSolidBrush(s->background);
        s->surfaceBrush = CreateSolidBrush(s->surface);
        if (s->dark)
        {
            SetWindowTheme(GetDlgItem(h, IDC_ALL), L"", L"");
            SetWindowTheme(s->list, L"DarkMode_Explorer", nullptr);
        }
        ListView_SetExtendedListViewStyle(s->list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(s->list, s->surface);
        ListView_SetTextBkColor(s->list, s->surface);
        ListView_SetTextColor(s->list, s->text);
        int i = 0;
        for (auto title : {L"Finding", L"Details", L"Location", L"Other copy"})
        {
            LVCOLUMNW col{LVCF_TEXT | LVCF_WIDTH};
            col.pszText = const_cast<wchar_t*>(title);
            col.cx      = 100;
            ListView_InsertColumn(s->list, i++, &col);
        }
        if (s->build)
        {
            ShowWindow(GetDlgItem(h, IDC_ALL), SW_HIDE);
            ShowWindow(GetDlgItem(h, IDC_OTHER), SW_HIDE);
            s->progress = L"Starting build...";
        }
        SetWindowTextW(h, ((s->build ? L"Build Output - " : L"Code Review - ") + s->root.wstring()).c_str());
        s->selection();
        RECT rc;
        GetClientRect(h, &rc);
        s->layout(rc.right, rc.bottom);
        s->worker = std::thread([s] {
            bool         git = false;
            std::wstring result;
            try
            {
                auto report = [s](Finding f) { std::lock_guard lock(s->mutex); s->pending.push_back(std::move(f)); };
                auto status = [s](std::wstring text) { std::lock_guard lock(s->mutex); s->progress = std::move(text); };
                result = s->build ? BuildProject(s->root, s->active, s->stop, report, status) :
                                    Scan(s->root, s->engine, s->stop, git, report, status);
            }
            catch (const std::exception& e)
            {
                result = Wide(e.what());
            }
            std::lock_guard lock(s->mutex);
            s->inGit    = git;
            s->progress = std::move(result);
            s->done     = true;
        });
        SetTimer(h, 1, 125, nullptr);
        return TRUE;
    }
    if (!s)
        return FALSE;
    switch (msg)
    {
        case WM_TIMER:
            s->refresh(false);
            return TRUE;
        case WM_SIZE:
            s->layout(LOWORD(lp), HIWORD(lp));
            return TRUE;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {s->scale(540), s->scale(320)};
            return TRUE;
        case WM_CTLCOLORDLG:
            return reinterpret_cast<INT_PTR>(s->bgBrush);
        case WM_CTLCOLORBTN:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        {
            auto dc      = reinterpret_cast<HDC>(wp);
            auto control = reinterpret_cast<HWND>(lp);
            bool edit    = GetDlgCtrlID(control) == IDC_PREVIEW;
            SetBkColor(dc, edit ? s->surface : s->background);
            SetTextColor(dc, IsWindowEnabled(control) ? s->text : s->muted);
            return reinterpret_cast<INT_PTR>(edit ? s->surfaceBrush : s->bgBrush);
        }
        case WM_DRAWITEM:
            paintButton(*s, *reinterpret_cast<DRAWITEMSTRUCT*>(lp));
            return TRUE;
        case WM_NOTIFY:
        {
            auto hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr->hwndFrom == s->list)
            {
                if (hdr->code == LVN_ITEMCHANGED)
                    s->selection();
                if (hdr->code == NM_DBLCLK)
                    s->open(reinterpret_cast<NMITEMACTIVATE*>(lp)->iSubItem == 3);
                if (hdr->code == LVN_KEYDOWN && reinterpret_cast<NMLVKEYDOWN*>(lp)->wVKey == VK_RETURN)
                    s->open(GetKeyState(VK_SHIFT) < 0);
            }
            break;
        }
        case WM_COMMAND:
            switch (LOWORD(wp))
            {
                case IDC_ALL:
                    s->refresh(true);
                    return TRUE;
                case IDC_OPEN:
                    s->open(false);
                    return TRUE;
                case IDC_OTHER:
                    s->open(true);
                    return TRUE;
                case IDOK:
                    s->open(GetKeyState(VK_SHIFT) < 0);
                    return TRUE;
                case IDCANCEL:
                    SendMessageW(h, WM_CLOSE, 0, 0);
                    return TRUE;
            }
            break;
        case WM_CLOSE:
            s->stop = true;
            ShowWindow(h, SW_HIDE);
            EndDialog(h, 0);
            return TRUE;
    }
    return FALSE;
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    int  argc;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 4 || argc > 6)
        return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX init{sizeof(init), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&init);
    State state;
    state.root   = fs::absolute(argv[1]).lexically_normal();
    state.engine = fs::path(argv[0]).parent_path() / L"cppcheck/cppcheck.exe";
    state.editor = reinterpret_cast<HWND>(_wcstoui64(argv[2], nullptr, 10));
    state.dark   = wcscmp(argv[3], L"dark") == 0;
    std::wstring mode = argc >= 5 ? argv[4] : L"review";
    state.build = mode.starts_with(L"build");
    if (argc == 6) state.active = argv[5];
    if (mode.ends_with(L"-file") && !state.active.empty())
        try { state.root = ProjectFolderForFile(state.active); } catch (const std::exception&) {}
    LocalFree(argv);
    auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_REVIEW), nullptr, proc, reinterpret_cast<LPARAM>(&state));
    state.stop  = true;
    if (state.worker.joinable())
        state.worker.join();
    DeleteObject(state.bgBrush);
    DeleteObject(state.surfaceBrush);
    return result == -1;
}

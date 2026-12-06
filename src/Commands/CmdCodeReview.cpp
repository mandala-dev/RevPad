#include "stdafx.h"
#include "CmdCodeReview.h"
#include "MainWindow.h"
#include "PathUtils.h"
#include "Theme.h"
#include <filesystem>

bool CCmdCodeReview::Execute()
{
    namespace fs = std::filesystem;
    fs::path root = GetFileTreePath();
    const bool inferProject = root.empty();
    if (root.empty() && HasActiveDocument())
        root = fs::path(GetActiveDocument().m_path).parent_path();
    if (root.empty())
    {
        MessageBoxW(GetHwnd(), L"Open a workspace folder or a saved source file.", L"Code Review", MB_OK);
        return false;
    }
    const fs::path editor = CPathUtils::GetModulePath();
    const auto helper = editor.parent_path() / L"RevPadReview.exe";
    std::wstring args = L"\"" + (root / L".").wstring() + L"\" " +
                              std::to_wstring(reinterpret_cast<UINT_PTR>(GetHwnd())) +
                              (CTheme::Instance().IsDarkTheme() ? L" dark" : L" light");
    if (id == cmdBuildProject || inferProject)
    {
        args += id == cmdBuildProject ? L" build" : L" review";
        if (inferProject) args += L"-file";
        if (HasActiveDocument() && !GetActiveDocument().m_path.empty())
            args += L" \"" + GetActiveDocument().m_path + L"\"";
    }
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(GetHwnd(), L"open", helper.c_str(), args.c_str(), editor.parent_path().c_str(), SW_SHOWNORMAL)) > 32)
        return true;
    MessageBoxW(GetHwnd(), L"RevPad could not start RevPadReview.exe from its installation folder.", L"Code Review", MB_ICONERROR);
    return false;
}

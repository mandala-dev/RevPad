// Part of RevPad, derived from BowPad.
//
// Copyright (C) 2021-2022, 2024 - Stefan Kueng
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// See <http://www.gnu.org/licenses/> for a copy of the full license text
//
#include "stdafx.h"
#include "SettingsDlg.h"
#include "RevPad.h"
#include "RevPadUI.h"
#include "CommandHandler.h"
#include "Theme.h"
#include "ResString.h"
#include <algorithm>
#include <shlwapi.h>

static bool checked(const SettingData& setting)
{
    if (!setting.command)
        return CIniSettings::Instance().GetInt64(setting.section, setting.key, 1) != 0;
    auto* command = CCommandHandler::Instance().GetCommand(setting.command);
    PROPVARIANT value{};
    return command && SUCCEEDED(command->IUICommandHandlerUpdateProperty(UI_PKEY_BooleanValue, nullptr, &value))
        && value.vt == VT_BOOL && value.boolVal == VARIANT_TRUE;
}

LRESULT CSettingsDlg::DlgFunc(HWND hwndDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
        case WM_INITDIALOG:
        {
            InitDialog(hwndDlg, IDI_BOWPAD);
            auto list = GetDlgItem(hwndDlg, IDC_SETTINGSLIST);
            SetWindowTheme(list, L"Explorer", nullptr);
            CTheme::Instance().SetThemeForDialog(hwndDlg, CTheme::Instance().IsDarkTheme());
            m_resizer.Init(hwndDlg);
            m_resizer.AddControl(hwndDlg, IDC_FILTER, RESIZER_TOPLEFTRIGHT);
            m_resizer.AddControl(hwndDlg, IDC_SETTINGSLIST, RESIZER_TOPLEFTBOTTOMRIGHT);
            m_resizer.AddControl(hwndDlg, IDC_LABEL, RESIZER_BOTTOMLEFTRIGHT);
            m_resizer.AddControl(hwndDlg, IDCANCEL, RESIZER_BOTTOMRIGHT);
            m_settings = {
                {ResString(g_hRes, IDS_CHECKFORUPDATES), ResString(g_hRes, IDS_CHECKFORUPDATES_DESC), L"updatecheck", L"auto"},
                {ResString(g_hRes, IDS_SETTINGS_SCROLLSTYLE), ResString(g_hRes, IDS_SETTINGS_SCROLLSTYLE_DESC), L"view", L"scrollstyle"},
                {ResString(g_hRes, IDS_SETTING_D2D), ResString(g_hRes, IDS_SETTING_D2D_DESC), L"view", L"d2d"},
                {ResString(g_hRes, IDS_SETTING_CARETLINEFRAME), ResString(g_hRes, IDS_SETTING_CARETLINEFRAME_DESC), L"view", L"caretlineframe"},
                {ResString(g_hRes, IDS_SETTING_BRACEHIGHLIGHT), ResString(g_hRes, IDS_SETTING_BRACEHIGHLIGHT_DESC), L"view", L"bracehighlightbkgnd"},
            };
            auto addCommand = [&](UINT command, UINT label) {
                m_settings.push_back({ResString(g_hRes, label), {}, nullptr, nullptr, command});
            };
            addCommand(cmdAutoBraces, cmdAutoBraces_LabelTitle_RESID);
            addCommand(cmdLineWrap, cmdLineWrap_LabelTitle_RESID);
            addCommand(cmdLineWrapIndent, cmdLineWrapIndent_LabelTitle_RESID);
            addCommand(cmdWhiteSpace, cmdWhiteSpace_LabelTitle_RESID);
            addCommand(cmdLinenumbers, cmdLinenumbers_LabelTitle_RESID);
            addCommand(cmdSaveAuto, cmdSaveAuto_LabelTitle_RESID);
            addCommand(cmdSessionAutoLoad, cmdSessionAutoLoad_LabelTitle_RESID);
            addCommand(cmdSessionAutoSave, cmdSessionAutoSave_LabelTitle_RESID);
            addCommand(cmdSpellCheck, cmdSpellCheck_LabelTitle_RESID);
            addCommand(cmdSpellCheckAll, cmdSpellCheckAll_LabelTitle_RESID);
            addCommand(cmdSpellCheckUpper, cmdSpellCheckUpper_LabelTitle_RESID);
            std::sort(m_settings.begin(), m_settings.end(), [](const auto& a, const auto& b) {
                return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
            });
            ListView_SetExtendedListViewStyle(list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            LVCOLUMN column{};
            column.mask = LVCF_WIDTH;
            column.cx = 300;
            ListView_InsertColumn(list, 0, &column);
            InitSettingsList();
            auto filter = GetDlgItem(hwndDlg, IDC_FILTER);
            SendMessage(filter, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Find a setting"));
            SetFocus(filter);
            return FALSE;
        }
        case WM_SIZE:
            m_resizer.DoResize(LOWORD(lParam), HIWORD(lParam));
            break;
        case WM_GETMINMAXINFO:
        {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
            limits->ptMinTrackSize.x = m_resizer.GetDlgRectScreen()->right;
            limits->ptMinTrackSize.y = m_resizer.GetDlgRectScreen()->bottom;
            break;
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == IDC_FILTER && HIWORD(wParam) == EN_CHANGE)
                InitSettingsList();
            else if (LOWORD(wParam) == IDCANCEL)
                EndDialog(hwndDlg, IDCANCEL);
            break;
        case WM_NOTIFY:
        {
            auto* change = reinterpret_cast<NMLISTVIEW*>(lParam);
            if (m_populating || change->hdr.idFrom != IDC_SETTINGSLIST || change->hdr.code != LVN_ITEMCHANGED ||
                change->iItem < 0 || !(change->uChanged & LVIF_STATE))
                break;
            auto& setting = m_settings.at(static_cast<size_t>(change->lParam));
            if (change->uNewState & LVIS_SELECTED)
                SetDlgItemText(hwndDlg, IDC_LABEL, setting.description.c_str());
            if ((change->uOldState ^ change->uNewState) & LVIS_STATEIMAGEMASK)
            {
                bool enabled = ListView_GetCheckState(change->hdr.hwndFrom, change->iItem) != FALSE;
                if (setting.command)
                {
                    if (enabled != checked(setting))
                        SendMessage(GetParent(hwndDlg), WM_COMMAND, setting.command, 0);
                    m_populating = true;
                    ListView_SetCheckState(change->hdr.hwndFrom, change->iItem, checked(setting));
                    m_populating = false;
                }
                else
                {
                    CIniSettings::Instance().SetInt64(setting.section, setting.key, enabled);
                    CIniSettings::Instance().Save();
                }
            }
            break;
        }
    }
    return FALSE;
}

void CSettingsDlg::InitSettingsList()
{
    auto list = GetDlgItem(*this, IDC_SETTINGSLIST);
    auto filter = GetDlgItemText(IDC_FILTER);
    m_populating = true;
    ListView_DeleteAllItems(list);
    SetDlgItemText(*this, IDC_LABEL, L"");
    for (size_t i = 0; i < m_settings.size(); ++i)
    {
        auto& setting = m_settings[i];
        if (*filter.get() && !StrStrIW(setting.name.c_str(), filter.get()) && !StrStrIW(setting.description.c_str(), filter.get()))
            continue;
        LVITEM item{};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = ListView_GetItemCount(list);
        item.pszText = setting.name.data();
        item.lParam = static_cast<LPARAM>(i);
        int row = ListView_InsertItem(list, &item);
        ListView_SetCheckState(list, row, checked(setting));
    }
    ListView_SetColumnWidth(list, 0, LVSCW_AUTOSIZE_USEHEADER);
    m_populating = false;
}

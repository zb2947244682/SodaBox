#include "base.h"
#include <shobjidl.h>
#include <UIAutomation.h>
#include <set>

namespace notes {
namespace {
using Element = ComPtr<IUIAutomationElement>;
constexpr auto editorName = L"汽水盒子文本编辑器";
constexpr auto prefix = L"SystemSettings_DefaultApps_App_User_汽水盒子文本编辑器";
constexpr auto listId = L"SystemSettings_DefaultApps_DefaultApplicationAssociations_ListView";

bool systemProcess(DWORD pid, const wchar_t* file) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return false;
    Finally close{[&] { CloseHandle(process); }};
    wchar_t path[MAX_PATH]{}, windows[MAX_PATH]{};
    DWORD size = MAX_PATH;
    return GetWindowsDirectoryW(windows, MAX_PATH) && QueryFullProcessImageNameW(process, 0, path, &size) &&
           !_wcsicmp(path, (fs::path(windows) / file).c_str());
}
wstring property(const Element& e, bool id = false) {
    BSTR b{};
    if (id)
        e->get_CurrentAutomationId(&b);
    else
        e->get_CurrentName(&b);
    Finally release{[&] { SysFreeString(b); }};
    return b ? b : L"";
}
template <class T> ComPtr<T> pattern(const Element& e, PATTERNID id) {
    ComPtr<T> p;
    check(e->GetCurrentPatternAs(id, IID_PPV_ARGS(&p)));
    need(p != nullptr);
    return p;
}
void invoke(const Element& e) {
    check(pattern<IUIAutomationInvokePattern>(e, UIA_InvokePatternId)->Invoke());
}
struct Batch {
    ComPtr<IUIAutomation> ui;
    ComPtr<IUIAutomationTreeWalker> walker;
    HWND settings{};
    Element list, scroller;
    const std::atomic_bool& cancel;
    explicit Batch(const std::atomic_bool& stop) : cancel(stop) {
        check(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ui)));
        check(ui->get_RawViewWalker(&walker));
    }
    void pause(int ms) {
        Sleep(ms);
        need(!cancel && !(GetAsyncKeyState(VK_ESCAPE) & 0x8000));
    }
    Element find(const Element& parent, const wchar_t* id) {
        VARIANT v{};
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(id);
        Finally release{[&] { SysFreeString(v.bstrVal); }};
        ComPtr<IUIAutomationCondition> cond;
        check(ui->CreatePropertyCondition(UIA_AutomationIdPropertyId, v, &cond));
        Element result;
        parent->FindFirst(TreeScope_Descendants, cond.Get(), &result);
        return result;
    }
    vector<Element> controls(const Element& parent, int type) {
        VARIANT v{};
        v.vt = VT_I4;
        v.lVal = type;
        ComPtr<IUIAutomationCondition> cond;
        check(ui->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond));
        ComPtr<IUIAutomationElementArray> result;
        check(parent->FindAll(TreeScope_Descendants, cond.Get(), &result));
        int n = 0;
        check(result->get_Length(&n));
        vector<Element> rows(n);
        for (int i = 0; i < n; i++)
            check(result->GetElement(i, &rows[i]));
        return rows;
    }
    void connect() {
        for (int i = 0; i < 50; i++) {
            pause(100);
            settings = FindWindowW(L"ApplicationFrameWindow", L"设置");
            if (!settings)
                settings = FindWindowW(L"ApplicationFrameWindow", L"Settings");
            if (!settings)
                settings = GetForegroundWindow();
            DWORD pid{};
            GetWindowThreadProcessId(settings, &pid);
            if (!systemProcess(pid, L"System32\\ApplicationFrameHost.exe") &&
                !systemProcess(pid, L"ImmersiveControlPanel\\SystemSettings.exe"))
                continue;
            Element frame;
            if (FAILED(ui->ElementFromHandle(settings, &frame)) || !frame)
                continue;
            list = find(frame, listId);
            scroller = find(frame, L"ItemsControlScrollViewer");
            if (!list || !scroller)
                continue;
            for (auto& group : controls(list, UIA_GroupControlTypeId))
                if (property(group, true).starts_with(prefix))
                    return;
        }
        throw std::runtime_error("Settings page unavailable");
    }

    // Only confirm the system picker for this exact extension and this app.
    bool choose(const wstring& ext) {
        for (int i = 0; i < 55; i++) {
            pause(60);
            HWND dialog = GetForegroundWindow();
            DWORD pid{};
            GetWindowThreadProcessId(dialog, &pid);
            if (!systemProcess(pid, L"System32\\OpenWith.exe"))
                continue;
            Element node;
            if (FAILED(ui->GetFocusedElement(&node)))
                continue;
            for (int j = 0; node && j < 5; j++) {
                int process = 0;
                node->get_CurrentProcessId(&process);
                if (DWORD(process) != pid)
                    break;
                if (property(node).contains(L" " + ext + L" ")) {
                    auto header = find(node, L"HeaderTextBlock");
                    auto apps = find(node, L"OpenWith_GroupedAppList");
                    auto confirm = find(node, L"OpenWith_SingleButton");
                    if (!apps || !confirm || !header || !property(header).contains(L" " + ext + L" "))
                        break;
                    for (auto& app : controls(apps, UIA_ListItemControlTypeId)) {
                        auto name = property(app);
                        if (name != editorName && name != wstring(editorName) + L"，新标记" &&
                            name != wstring(editorName) + L", New")
                            continue;
                        auto selection =
                            pattern<IUIAutomationSelectionItemPattern>(app, UIA_SelectionItemPatternId);
                        check(selection->Select());
                        pause(75);
                        BOOL selected = FALSE;
                        check(selection->get_CurrentIsSelected(&selected));
                        need(selected && dialog == GetForegroundWindow() &&
                             property(header).contains(L" " + ext + L" "));
                        invoke(confirm);
                        for (int k = 0; k < 40; k++) {
                            pause(50);
                            if (!IsWindowVisible(dialog))
                                return true;
                        }
                        return false;
                    }
                    break;
                }
                Element parent;
                walker->GetParentElement(node.Get(), &parent);
                node = parent;
            }
        }
        return false;
    }
    void run(const std::set<wstring>& pending) {
        connect();
        auto scroll = pattern<IUIAutomationScrollPattern>(scroller, UIA_ScrollPatternId);
        check(scroll->SetScrollPercent(-1, 0));
        std::set<wstring> attempted;
        for (int i = 0; i < 180; i++) {
            pause(160);
            need(IsWindowVisible(settings));
            bool changed = false;
            for (auto& group : controls(list, UIA_GroupControlTypeId)) {
                auto id = property(group, true);
                if (!id.starts_with(prefix))
                    continue;
                auto suffix = id.substr(wcslen(prefix));
                for (auto ending :
                     {L"ChooseDefault_ButtonEntityItem", L"DefaultAssociation_ButtonEntityItem"})
                    if (suffix.ends_with(ending))
                        suffix.resize(suffix.size() - wcslen(ending));
                if (!pending.contains(suffix) || attempted.contains(suffix))
                    continue;
                auto button = find(group, L"EntityItemButton");
                if (!button || !property(button).starts_with(suffix + L","))
                    continue;
                attempted.insert(suffix);
                if (property(button).starts_with(suffix + L", " + editorName + L","))
                    continue;
                need(property(group, true) == id);
                invoke(button);
                if (!choose(suffix))
                    return;
                changed = true;
                break;
            }
            if (attempted.size() == pending.size())
                return;
            if (changed)
                continue;
            double pct{};
            check(scroll->get_CurrentVerticalScrollPercent(&pct));
            if (pct >= 99.99 || pct < 0)
                return;
            check(scroll->Scroll(ScrollAmount_NoAmount, ScrollAmount_LargeIncrement));
        }
    }
};
} // namespace
vector<wstring> remaining(const vector<wstring>& types) {
    ComPtr<IApplicationAssociationRegistration> reg;
    check(CoCreateInstance(CLSID_ApplicationAssociationRegistration, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(&reg)));
    vector<wstring> result;
    for (auto& ext : types) {
        LPWSTR current{};
        auto hr = reg->QueryCurrentDefault(ext.c_str(), AT_FILEEXTENSION, AL_EFFECTIVE, &current);
        Finally release{[&] { CoTaskMemFree(current); }};
        if (FAILED(hr) || !current || _wcsicmp(current, L"LiteBox.Text"))
            result.push_back(ext);
    }
    return result;
}
vector<wstring> applyDefaults(const vector<wstring>& types, const std::atomic_bool& stop) {
    auto pending = remaining(types);
    // Settings virtualizes rows. Re-scan only while the effective associations
    // are changing, and never repeat a type that Windows has confirmed.
    for (int pass = 0; pass < 3 && !pending.empty() && !stop; ++pass) {
        try {
            Batch batch(stop);
            batch.run({pending.begin(), pending.end()});
            batch.pause(300);
        } catch (...) {
            break;
        }
        auto left = remaining(types);
        if (left.size() >= pending.size())
            break;
        pending = std::move(left);
    }
    return remaining(types);
}
} // namespace notes

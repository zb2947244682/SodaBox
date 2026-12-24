#include "base.h"
#include <taskschd.h>
#include <sddl.h>
struct StringArg {
    BSTR value;
    explicit StringArg(const wstring& s) : value(SysAllocString(s.c_str())) { need(value != nullptr); }
    operator BSTR() const { return value; }
    ~StringArg() { SysFreeString(value); }
    StringArg(const StringArg&) = delete;
};
static wstring userSid() {
    HANDLE token{};
    need(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != 0);
    Finally close{[&] { CloseHandle(token); }};
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    Bytes data(size);
    need(GetTokenInformation(token, TokenUser, data.data(), size, &size) != 0);
    LPWSTR sid{};
    need(ConvertSidToStringSid(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &sid) != 0);
    Finally freeSid{[&] { LocalFree(sid); }};
    return sid;
}
bool startup(int mode) {
    ComPtr<ITaskService> svc;
    check(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&svc)));
    VARIANT nil{};
    check(svc->Connect(nil, nil, nil, nil));
    ComPtr<ITaskFolder> root;
    check(svc->GetFolder(StringArg(L"\\"), &root));
    auto sid = userSid();
    StringArg name(L"LiteBox-" + sid), user(sid);
    if (mode < 0 || mode == 2) {
        ComPtr<IRegisteredTask> found;
        HRESULT hr = root->GetTask(name, &found);
        if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
            return false;
        check(hr);
        VARIANT_BOOL enabled{};
        check(found->get_Enabled(&enabled));
        if (mode < 0 || !enabled)
            return enabled != VARIANT_FALSE;
        // Upgrade only this executable's original, argument-free login task.
        ComPtr<ITaskDefinition> existing;
        ComPtr<IActionCollection> list;
        ComPtr<IAction> single;
        ComPtr<IExecAction> launch;
        check(found->get_Definition(&existing));
        check(existing->get_Actions(&list));
        LONG count{};
        check(list->get_Count(&count));
        if (count != 1)
            return false;
        check(list->get_Item(1, &single));
        check(single.As(&launch));
        BSTR target{}, args{};
        Finally freeStrings{[&] {
            SysFreeString(target);
            SysFreeString(args);
        }};
        check(launch->get_Path(&target));
        check(launch->get_Arguments(&args));
        wstring current(32768, 0);
        current.resize(GetModuleFileName(nullptr, current.data(), DWORD(current.size())));
        if (!target || current.empty() || _wcsicmp(target, current.c_str()) || SysStringLen(args))
            return false;
        check(launch->put_Arguments(StringArg(L"--tray")));
        VARIANT account{};
        account.vt = VT_BSTR;
        account.bstrVal = user;
        ComPtr<IRegisteredTask> updated;
        check(root->RegisterTaskDefinition(name, existing.Get(), TASK_UPDATE, account, nil,
                                           TASK_LOGON_INTERACTIVE_TOKEN, nil, &updated));
        return true;
    }
    if (!mode) {
        check(root->DeleteTask(name, 0));
        return false;
    }
    ComPtr<ITaskDefinition> task;
    check(svc->NewTask(0, &task));
    ComPtr<IPrincipal> principal;
    check(task->get_Principal(&principal));
    check(principal->put_UserId(user));
    check(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN));
    check(principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST));
    ComPtr<ITaskSettings> settings;
    check(task->get_Settings(&settings));
    check(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE));
    check(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE));
    check(settings->put_ExecutionTimeLimit(StringArg(L"PT0S")));
    check(settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW));
    ComPtr<ITriggerCollection> triggers;
    check(task->get_Triggers(&triggers));
    ComPtr<ITrigger> trigger;
    check(triggers->Create(TASK_TRIGGER_LOGON, &trigger));
    ComPtr<ILogonTrigger> login;
    check(trigger.As(&login));
    check(login->put_UserId(user));
    ComPtr<IActionCollection> actions;
    check(task->get_Actions(&actions));
    ComPtr<IAction> action;
    check(actions->Create(TASK_ACTION_EXEC, &action));
    ComPtr<IExecAction> exec;
    check(action.As(&exec));
    wstring path(32768, 0);
    path.resize(GetModuleFileName(nullptr, path.data(), DWORD(path.size())));
    need(!path.empty());
    check(exec->put_Path(StringArg(path)));
    check(exec->put_Arguments(StringArg(L"--tray")));
    VARIANT account{};
    account.vt = VT_BSTR;
    account.bstrVal = user;
    ComPtr<IRegisteredTask> result;
    check(root->RegisterTaskDefinition(name, task.Get(), TASK_CREATE_OR_UPDATE, account, nil,
                                       TASK_LOGON_INTERACTIVE_TOKEN, nil, &result));
    return true;
}

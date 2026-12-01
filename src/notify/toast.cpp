#include "notify/toast.h"

#include <windows.h>
#include <shobjidl_core.h>

#include <map>
#include <mutex>

#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Notifications.h>

namespace th::notify {

using namespace winrt;
using namespace winrt::Windows::UI::Notifications;
using winrt::Windows::Data::Xml::Dom::XmlDocument;

namespace {

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    std::wstring w(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
    return w;
}

std::string narrow(std::wstring_view w) {
    if (w.empty()) return {};
    std::string s(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr);
    return s;
}

std::wstring xml_escape(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        switch (c) {
            case L'&': o += L"&amp;"; break;
            case L'<': o += L"&lt;"; break;
            case L'>': o += L"&gt;"; break;
            case L'"': o += L"&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

bool set_reg(HKEY key, const wchar_t* name, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                          static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

}  // namespace

struct Toaster::Impl {
    std::wstring app_id;
    ToastNotifier notifier{nullptr};
    std::mutex mu;
    std::map<std::string, ToastNotification> live;  // kept alive so their events keep firing
};

Toaster::Toaster() : impl_(std::make_unique<Impl>()) {}
Toaster::~Toaster() = default;

bool Toaster::init(const std::wstring& app_id, const std::wstring& display_name, const std::wstring& icon_png, std::string& error) {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
        // Already initialised on this thread (Qt uses STA): fine, WinRT works from there too.
    }
    impl_->app_id = app_id;
    HKEY key = nullptr;
    const std::wstring path = L"Software\\Classes\\AppUserModelId\\" + app_id;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        set_reg(key, L"DisplayName", display_name);
        if (!icon_png.empty()) set_reg(key, L"IconUri", icon_png);
        set_reg(key, L"ShowInSettings", L"1");
        RegCloseKey(key);
    }
    SetCurrentProcessExplicitAppUserModelID(app_id.c_str());
    try {
        impl_->notifier = ToastNotificationManager::CreateToastNotifier(app_id);
    } catch (const winrt::hresult_error& e) {
        error = "toasts unavailable: " + narrow(e.message());
        return false;
    }
    return true;
}

bool Toaster::enabled() const {
    if (!impl_->notifier) return false;
    try {
        return impl_->notifier.Setting() == NotificationSetting::Enabled;
    } catch (...) {
        return false;
    }
}

int Toaster::shown_count() const {
    try {
        return static_cast<int>(ToastNotificationManager::History().GetHistory(impl_->app_id).Size());
    } catch (...) {
        return -1;
    }
}

bool Toaster::show(const ToastContent& c, std::string& error) {
    if (!impl_->notifier) {
        error = "toasts not initialised";
        return false;
    }
    const std::wstring tag = wide(c.tag);
    std::wstring x = L"<toast launch=\"open\" scenario=\"";
    x += c.insistent ? L"alarm" : L"reminder";
    x += L"\"><visual><binding template=\"ToastGeneric\"><text>" + xml_escape(wide(c.title)) + L"</text>";
    if (!c.body.empty()) x += L"<text>" + xml_escape(wide(c.body)) + L"</text>";
    x += L"</binding></visual>";
    if (c.insistent) x += L"<audio src=\"ms-winsoundevent:Notification.Looping.Alarm\" loop=\"true\"/>";
    if (c.buttons) {
        x += L"<actions>"
             L"<input id=\"snooze\" type=\"selection\" defaultInput=\"15\">"
             L"<selection id=\"5\" content=\"5 minutes\"/><selection id=\"15\" content=\"15 minutes\"/>"
             L"<selection id=\"60\" content=\"1 hour\"/><selection id=\"tonight\" content=\"Tonight (8 PM)\"/>"
             L"<selection id=\"tomorrow\" content=\"Tomorrow morning\"/></input>"
             L"<action content=\"Snooze\" arguments=\"snooze\" activationType=\"foreground\" hint-inputId=\"snooze\"/>"
             L"<action content=\"Done\" arguments=\"done\" activationType=\"foreground\"/>"
             L"</actions>";
    }
    x += L"</toast>";
    try {
        XmlDocument doc;
        doc.LoadXml(x);
        ToastNotification n(doc);
        n.Tag(tag.substr(0, 64));
        n.Group(L"TaskHearing");
        const std::string tag8 = c.tag;
        n.Activated([this, tag8](const ToastNotification&, const winrt::Windows::Foundation::IInspectable& args) {
            ToastAction a{tag8, "open", ""};
            if (auto t = args.try_as<ToastActivatedEventArgs>()) {
                a.action = narrow(t.Arguments());
                if (a.action == "snooze") {
                    try {
                        if (auto v = t.UserInput().TryLookup(L"snooze")) a.choice = narrow(winrt::unbox_value<winrt::hstring>(v));
                    } catch (...) {
                    }
                    if (a.choice.empty()) a.choice = "15";
                }
            }
            if (on_action) on_action(a);
            std::lock_guard lk(impl_->mu);
            impl_->live.erase(tag8);
        });
        n.Dismissed([this, tag8](const ToastNotification&, const ToastDismissedEventArgs& args) {
            // Timed out = moved to the Action Center, still actionable there; only a real dismissal counts.
            if (args.Reason() == ToastDismissalReason::UserCanceled && on_action) on_action({tag8, "dismissed", ""});
        });
        {
            std::lock_guard lk(impl_->mu);
            impl_->live.insert_or_assign(c.tag, n);
        }
        impl_->notifier.Show(n);
    } catch (const winrt::hresult_error& e) {
        error = narrow(e.message());
        return false;
    }
    return true;
}

void Toaster::remove(const std::string& tag) {
    try {
        ToastNotificationManager::History().Remove(wide(tag).substr(0, 64), L"TaskHearing", impl_->app_id);
    } catch (...) {
    }
    std::lock_guard lk(impl_->mu);
    impl_->live.erase(tag);
}

}  // namespace th::notify

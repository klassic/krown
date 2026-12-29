// WebView2 adapter for Klassic's Windows GUI. All calls and completions run
// on std.gui's COM STA. Queue events so Klassic never re-enters a UI handler.
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <wrl.h>
#include <WebView2.h>
#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
std::wstring wide(const char* text) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    if (!n) return {};
    std::wstring result(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, result.data(), n);
    result.pop_back();
    return result;
}

template<class T>
std::string readText(T* object, HRESULT (STDMETHODCALLTYPE T::*getter)(LPWSTR*)) {
    LPWSTR text = nullptr;
    std::string result;
    if (SUCCEEDED((object->*getter)(&text)) && text) {
        int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (n) {
            result.resize(n);
            WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), n, nullptr, nullptr);
            result.pop_back();
        }
    }
    CoTaskMemFree(text);
    return result;
}

bool isWeb(const std::string& uri) {
    return _strnicmp(uri.c_str(), "https://", 8) == 0 || _strnicmp(uri.c_str(), "http://", 7) == 0;
}

std::string homeUri;

struct Event {
    int id;
    const char* kind;
    std::string value;
};
std::deque<Event> events;
Event current{0, "", ""};

void fail(int id, const char* reason, HRESULT hr) {
    char code[16];
    sprintf_s(code, " (0x%08lX)", static_cast<unsigned long>(hr));
    events.push_back({id, "error", std::string(reason) + code});
}

// std/gui/win32.kl creates a KlassicArea for a canvas and marks its main
// HWND with widget.id * 4 + 1. Look only on this GUI thread, even before show().
HWND canvasWindow(int id) {
    struct Search { LONG_PTR mark; HWND result; } search{LONG_PTR(id) * 4 + 1, nullptr};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND root, LPARAM data) -> BOOL {
        EnumChildWindows(root, [](HWND child, LPARAM data) -> BOOL {
            auto& target = *reinterpret_cast<Search*>(data);
            wchar_t name[32];
            if (GetWindowLongPtrW(child, GWLP_USERDATA) == target.mark &&
                GetClassNameW(child, name, 32) && wcscmp(name, L"KlassicArea") == 0) {
                target.result = child;
                return FALSE;
            }
            return TRUE;
        }, data);
        return !reinterpret_cast<Search*>(data)->result;
    }, reinterpret_cast<LPARAM>(&search));
    return search.result;
}

const char* shortcut(UINT key) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    bool alt = GetKeyState(VK_MENU) < 0;
    bool shift = GetKeyState(VK_SHIFT) < 0;
    if (ctrl && !alt && key == VK_TAB) return shift ? "Ctrl+Shift+Tab" : "Ctrl+Tab";
    if (ctrl && !alt && shift && key == 'T') return "Ctrl+Shift+T";
    if (shift) return nullptr;
    if (ctrl && !alt) {
        switch (key) {
        case 'L': return "Ctrl+L";
        case 'T': return "Ctrl+T";
        case 'W': return "Ctrl+W";
        case 'D': return "Ctrl+D";
        case 'R': return "Ctrl+R";
        }
    } else if (alt && !ctrl) {
        switch (key) {
        case VK_LEFT: return "Alt+Left";
        case VK_RIGHT: return "Alt+Right";
        case VK_HOME: return "Alt+Home";
        }
    } else if (!ctrl && !alt && key == VK_F5) return "F5";
    return nullptr;
}

struct View : std::enable_shared_from_this<View> {
    int id;
    HWND host;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> page;
    UINT64 navigation = 0;
    HRESULT status = S_OK;

    View(int id, HWND host) : id(id), host(host) {}

    void emit(const char* kind, std::string value = {}) {
        events.push_back({id, kind, std::move(value)});
    }

    void resize() {
        RECT bounds{};
        if (controller && GetClientRect(host, &bounds)) controller->put_Bounds(bounds);
    }

    // Close() releases the controller's handlers. Capturing only a weak
    // reference also makes a completion after the user closed a tab harmless.
    template<class T, class H, class F>
    void watch(T* source, HRESULT (STDMETHODCALLTYPE T::*add)(H*, EventRegistrationToken*), F handle) {
        if (FAILED(status)) return;
        EventRegistrationToken token{};
        auto handler = Callback<H>([weak = weak_from_this(), handle](auto*, auto* args) -> HRESULT {
            if (auto view = weak.lock()) handle(*view, args);
            return S_OK;
        });
        status = (source->*add)(handler.Get(), &token);
    }

    HRESULT connect(ICoreWebView2Controller* created) {
        controller = created;
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(status = controller->get_CoreWebView2(&page)) ||
            FAILED(status = page->get_Settings(&settings)) ||
            FAILED(status = settings->put_AreHostObjectsAllowed(FALSE)) ||
            FAILED(status = settings->put_IsWebMessageEnabled(FALSE))) return status;

        watch(page.Get(), &ICoreWebView2::add_NavigationStarting, [](View& view, auto* args) {
            auto uri = readText(args, &ICoreWebView2NavigationStartingEventArgs::get_Uri);
            if (!isWeb(uri) && uri != "about:blank" && (uri.empty() || uri != homeUri)) {
                args->put_Cancel(TRUE);
                view.emit("blocked", uri.substr(0, uri.find(':')));
                return;
            }
            args->get_NavigationId(&view.navigation);
            view.emit("loading", "1");
        });
        watch(page.Get(), &ICoreWebView2::add_NavigationCompleted, [](View& view, auto* args) {
            UINT64 finished = 0;
            args->get_NavigationId(&finished);
            if (finished == view.navigation) view.emit("loading", "0");
        });
        watch(page.Get(), &ICoreWebView2::add_SourceChanged, [](View& view, auto*) {
            view.emit("source", readText(view.page.Get(), &ICoreWebView2::get_Source));
        });
        watch(page.Get(), &ICoreWebView2::add_DocumentTitleChanged, [](View& view, auto*) {
            view.emit("title", readText(view.page.Get(), &ICoreWebView2::get_DocumentTitle));
        });
        watch(page.Get(), &ICoreWebView2::add_HistoryChanged, [](View& view, auto*) {
            BOOL back = FALSE, forward = FALSE;
            view.page->get_CanGoBack(&back);
            view.page->get_CanGoForward(&forward);
            view.emit("back", back ? "1" : "0");
            view.emit("forward", forward ? "1" : "0");
        });
        watch(page.Get(), &ICoreWebView2::add_NewWindowRequested, [](View& view, auto* args) {
            args->put_Handled(TRUE);
            BOOL user = FALSE;
            args->get_IsUserInitiated(&user);
            auto uri = readText(args, &ICoreWebView2NewWindowRequestedEventArgs::get_Uri);
            if (user && isWeb(uri)) view.emit("popup", std::move(uri));
        });
        ComPtr<ICoreWebView2_18> external;
        if (SUCCEEDED(page.As(&external))) {
            watch(external.Get(), &ICoreWebView2_18::add_LaunchingExternalUriScheme,
                [](View&, auto* args) { args->put_Cancel(TRUE); });
        }
        watch(page.Get(), &ICoreWebView2::add_ProcessFailed, [](View& view, auto* args) {
            COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
            if (SUCCEEDED(args->get_ProcessFailedKind(&kind)) &&
                kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED)
                view.emit("error", "WebView2 browser process exited.");
        });
        watch(controller.Get(), &ICoreWebView2Controller::add_AcceleratorKeyPressed,
            [](View& view, auto* args) {
                COREWEBVIEW2_KEY_EVENT_KIND kind{};
                UINT key = 0;
                args->get_KeyEventKind(&kind);
                if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
                    kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) return;
                args->get_VirtualKey(&key);
                if (auto name = shortcut(key)) {
                    COREWEBVIEW2_PHYSICAL_KEY_STATUS state{};
                    args->get_PhysicalKeyStatus(&state);
                    args->put_Handled(TRUE);
                    if (!state.WasKeyDown) view.emit("key", name);
                }
            });
        if (FAILED(status)) return status;
        resize();
        return controller->put_IsVisible((GetWindowLongPtrW(host, GWL_STYLE) & WS_VISIBLE) != 0);
    }

    void create(ICoreWebView2Environment* environment) {
        auto callback = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [weak = weak_from_this()](HRESULT hr, ICoreWebView2Controller* created) -> HRESULT {
                auto view = weak.lock();
                if (!view) {
                    if (created) created->Close();
                    return S_OK;
                }
                if (SUCCEEDED(hr)) hr = created ? view->connect(created) : E_FAIL;
                if (FAILED(hr)) fail(view->id, "Cannot initialize WebView2 controller", hr);
                else view->emit("ready");
                return S_OK;
            });
        HRESULT hr = environment->CreateCoreWebView2Controller(host, callback.Get());
        if (FAILED(hr)) fail(id, "Cannot create WebView2 controller", hr);
    }
};

std::map<int, std::shared_ptr<View>> views;
ComPtr<ICoreWebView2Environment> environment;
unsigned generation = 0;

LRESULT CALLBACK canvasProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    auto it = views.find(static_cast<int>(id));
    if (it != views.end()) {
        auto view = it->second;
        if (view->controller) {
            if (msg == WM_SIZE) view->resize();
            if (msg == WM_MOVE) view->controller->NotifyParentWindowPositionChanged();
            if (msg == WM_SHOWWINDOW) view->controller->put_IsVisible(w != 0);
        }
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, canvasProc, id);
    return DefSubclassProc(hwnd, msg, w, l);
}
} // namespace

#define API extern "C" __declspec(dllexport)

API void webInit(const char* profile, const char* home) {
    homeUri = home;
    auto callback = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [session = ++generation](HRESULT hr, ICoreWebView2Environment* created) -> HRESULT {
            if (session != generation) return S_OK;
            if (FAILED(hr) || !created) {
                fail(-1, "Cannot initialize WebView2 environment", FAILED(hr) ? hr : E_FAIL);
            } else {
                environment = created;
                for (auto& item : views) item.second->create(created);
            }
            return S_OK;
        });
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, wide(profile).c_str(), nullptr, callback.Get());
    if (FAILED(hr)) fail(-1, "Cannot start Microsoft Edge WebView2 Runtime", hr);
}

API void webCreate(int id) {
    if (views.count(id)) return;
    HWND host = canvasWindow(id);
    if (!host || !SetWindowSubclass(host, canvasProc, id, 0)) {
        fail(id, "Cannot attach WebView2 to Klassic canvas", E_HANDLE);
        return;
    }
    SetWindowLongPtrW(host, GWL_STYLE, GetWindowLongPtrW(host, GWL_STYLE) | WS_CLIPCHILDREN);
    auto view = std::make_shared<View>(id, host);
    views.emplace(id, view);
    if (environment) view->create(environment.Get());
}

API void webClose(int id) {
    auto it = views.find(id);
    if (it != views.end()) {
        auto view = it->second;
        views.erase(it);
        RemoveWindowSubclass(view->host, canvasProc, id);
        if (view->controller) view->controller->Close();
    }
    events.erase(std::remove_if(events.begin(), events.end(), [id](const Event& e) {
        return e.id == id;
    }), events.end());
}

API void webShutdown() {
    ++generation;
    while (!views.empty()) webClose(views.begin()->first);
    environment.Reset();
    events.clear();
}

API int webEvent() {
    if (events.empty()) return 0;
    current = std::move(events.front());
    events.pop_front();
    return current.id;
}

API const char* webKind() { return current.kind; }
API const char* webValue() { return current.value.c_str(); }

API void webCommand(int id, const char* action, const char* value) {
    auto it = views.find(id);
    if (it == views.end() || !it->second->page) return;
    auto view = it->second;
    std::string_view cmd(action);
    if (cmd == "navigate") {
        if (!isWeb(value) || FAILED(view->page->Navigate(wide(value).c_str())))
            view->emit("rejected");
    } else if (cmd == "html") {
        if (FAILED(view->page->NavigateToString(wide(value).c_str())))
            view->emit("rejected");
    } else if (cmd == "back") view->page->GoBack();
    else if (cmd == "forward") view->page->GoForward();
    else if (cmd == "reload") view->page->Reload();
    else if (cmd == "stop") view->page->Stop();
    else if (cmd == "focus") view->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

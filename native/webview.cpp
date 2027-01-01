// WebView2 adapter for Klassic's Windows GUI. All calls and completions run
// on std.gui's COM STA. Queue events so Klassic never re-enters a UI handler.
#define NOMINMAX
#include <windows.h>
#include <wrl.h>
#include <WebView2.h>
#include <algorithm>
#include <cmath>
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

std::string utf8(LPCWSTR text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (!n) return {};
    std::string result(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), n, nullptr, nullptr);
    result.pop_back();
    return result;
}

template<class T>
std::string readText(T* object, HRESULT (STDMETHODCALLTYPE T::*getter)(LPWSTR*)) {
    LPWSTR text = nullptr;
    HRESULT hr = (object->*getter)(&text);
    std::string result = SUCCEEDED(hr) && text ? utf8(text) : "";
    CoTaskMemFree(text);
    return result;
}

bool isWeb(const std::string& uri) {
    return _strnicmp(uri.c_str(), "https://", 8) == 0 || _strnicmp(uri.c_str(), "http://", 7) == 0;
}

std::string homeUri;
ComPtr<ICoreWebView2Environment> environment;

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

const char* shortcut(UINT key) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    bool alt = GetKeyState(VK_MENU) < 0;
    bool shift = GetKeyState(VK_SHIFT) < 0;
    if (ctrl && !alt && key == VK_TAB) return shift ? "Ctrl+Shift+Tab" : "Ctrl+Tab";
    if (ctrl && !alt && shift && key == 'T') return "Ctrl+Shift+T";
    if (ctrl && !alt && shift && key == 'O') return "Ctrl+Shift+O";
    if (ctrl && !alt && (key == VK_OEM_PLUS || key == VK_ADD)) return "Ctrl++";
    if (!ctrl && !alt && key == VK_F3) return shift ? "Shift+F3" : "F3";
    if (shift) return nullptr;
    if (ctrl && !alt) {
        switch (key) {
        case 'L': return "Ctrl+L";
        case 'T': return "Ctrl+T";
        case 'W': return "Ctrl+W";
        case 'D': return "Ctrl+D";
        case 'R': return "Ctrl+R";
        case 'F': return "Ctrl+F";
        case 'H': return "Ctrl+H";
        case 'J': return "Ctrl+J";
        case '0': case VK_NUMPAD0: return "Ctrl+0";
        case VK_OEM_MINUS: case VK_SUBTRACT: return "Ctrl+-";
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
    ComPtr<ICoreWebView2Find> finder;
    std::string target;
    std::wstring smokeDownload;
    ComPtr<ICoreWebView2DownloadOperation> latest;
    UINT64 navigation = 0;
    bool stopped = false;
    HRESULT status = S_OK;

    View(int id, HWND host) : id(id), host(host) {}

    void emit(const char* kind, std::string value = {}) {
        events.push_back({id, kind, std::move(value)});
    }

    void countMatches() {
        int active = -1, count = 0;
        finder->get_ActiveMatchIndex(&active);
        finder->get_MatchCount(&count);
        // WebView2 numbers matches from 1 and uses -1 for no active match.
        emit("matches", std::to_string(std::max(0, active)) + " / " + std::to_string(count));
    }

    void find(const char* term) {
        ComPtr<ICoreWebView2Environment15> env;
        ComPtr<ICoreWebView2FindOptions> options;
        if (!finder || FAILED(environment.As(&env)) || FAILED(env->CreateFindOptions(&options))) {
            emit("unsupported", "find");
            return;
        }
        options->put_FindTerm(wide(term).c_str());
        options->put_ShouldHighlightAllMatches(TRUE);
        options->put_SuppressDefaultFindDialog(TRUE);
        auto done = Callback<ICoreWebView2FindStartCompletedHandler>(
            [weak = weak_from_this()](HRESULT hr) -> HRESULT {
                if (auto view = weak.lock(); view && SUCCEEDED(hr)) view->countMatches();
                return S_OK;
            });
        if (FAILED(finder->Start(options.Get(), done.Get()))) emit("unsupported", "find");
    }

    void zoom(int step) {
        double factor = 1;
        controller->get_ZoomFactor(&factor);
        int percent = std::clamp(static_cast<int>(std::round(factor * 100)) + step, 25, 500);
        // Programmatic changes need not raise ZoomFactorChanged.
        if (SUCCEEDED(controller->put_ZoomFactor(step == 0 ? 1 : percent / 100.0))) showZoom();
    }

    void showZoom() {
        double factor = 1;
        controller->get_ZoomFactor(&factor);
        emit("zoom", std::to_string(std::lround(factor * 100)) + "%");
    }

    void download(ICoreWebView2DownloadStartingEventArgs* args) {
        // Leave WebView2's download UI and its safety checks enabled. Tests
        // redirect the loopback fixture into the disposable test profile.
        if (!smokeDownload.empty() && FAILED(args->put_ResultFilePath(smokeDownload.c_str()))) {
            args->put_Cancel(TRUE);
            return;
        }
        ComPtr<ICoreWebView2DownloadOperation> op;
        if (FAILED(args->get_DownloadOperation(&op))) return;
        latest = op;
        auto path = readText(args, &ICoreWebView2DownloadStartingEventArgs::get_ResultFilePath);
        emit("filename", path.substr(path.find_last_of("\\/") + 1));
        emit("download", "started");
        auto progress = Callback<ICoreWebView2BytesReceivedChangedEventHandler>(
            [weak = weak_from_this()](ICoreWebView2DownloadOperation* op, IUnknown*) -> HRESULT {
                auto view = weak.lock();
                if (view && view->latest.Get() == op) {
                    INT64 bytes = 0, total = 0;
                    op->get_BytesReceived(&bytes);
                    op->get_TotalBytesToReceive(&total);
                    view->emit("progress", total > 0 ? std::to_string(std::lround(100.0 * bytes / total)) + "%"
                                                    : std::to_string(bytes / 1024) + " KiB");
                }
                return S_OK;
            });
        auto changed = Callback<ICoreWebView2StateChangedEventHandler>(
            [weak = weak_from_this()](ICoreWebView2DownloadOperation* op, IUnknown*) -> HRESULT {
                auto view = weak.lock();
                COREWEBVIEW2_DOWNLOAD_STATE state{};
                if (view && view->latest.Get() == op && SUCCEEDED(op->get_State(&state))) {
                    if (state == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) {
                        view->emit("download", "completed");
                        view->latest.Reset();
                    } else if (state == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED) {
                        COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON reason{};
                        op->get_InterruptReason(&reason);
                        view->emit("download", reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_CANCELED
                            ? "canceled" : "interrupted");
                    } else view->emit("download", "started");
                }
                return S_OK;
            });
        EventRegistrationToken token{};
        op->add_BytesReceivedChanged(progress.Get(), &token);
        op->add_StateChanged(changed.Get(), &token);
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
            view.target = isWeb(uri) ? uri : "";
            view.stopped = false;
            args->get_NavigationId(&view.navigation);
            view.emit("loading", "1");
        });
        watch(page.Get(), &ICoreWebView2::add_NavigationCompleted, [](View& view, auto* args) {
            UINT64 finished = 0;
            args->get_NavigationId(&finished);
            if (finished != view.navigation) return;
            BOOL success = FALSE;
            COREWEBVIEW2_WEB_ERROR_STATUS reason{};
            args->get_IsSuccess(&success);
            args->get_WebErrorStatus(&reason);
            // A normal download can cancel navigation without failing.
            if (!success && view.stopped) view.emit("stopped", view.target);
            else if (!success && reason != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED)
                view.emit("failed", view.target);
            else if (success) view.emit("visited");
            view.emit("loading", "0");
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
            if (FAILED(args->get_ProcessFailedKind(&kind))) return;
            if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED)
                view.emit("renderer");
            if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED)
                view.emit("error", "WebView2 browser process exited.");
        });
        ComPtr<ICoreWebView2_28> searchable;
        if (SUCCEEDED(page.As(&searchable)) && SUCCEEDED(searchable->get_Find(&finder))) {
            watch(finder.Get(), &ICoreWebView2Find::add_ActiveMatchIndexChanged,
                [](View& view, auto*) { view.countMatches(); });
            watch(finder.Get(), &ICoreWebView2Find::add_MatchCountChanged,
                [](View& view, auto*) { view.countMatches(); });
        }
        ComPtr<ICoreWebView2_4> downloads;
        if (SUCCEEDED(page.As(&downloads))) {
            watch(downloads.Get(), &ICoreWebView2_4::add_DownloadStarting,
                [](View& view, auto* args) { view.download(args); });
        }
        watch(controller.Get(), &ICoreWebView2Controller::add_ZoomFactorChanged,
            [](View& view, auto*) { view.showZoom(); });
        watch(controller.Get(), &ICoreWebView2Controller::add_AcceleratorKeyPressed,
            [](View& view, auto* args) {
                COREWEBVIEW2_KEY_EVENT_KIND kind{};
                UINT key = 0;
                args->get_KeyEventKind(&kind);
                if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
                    kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) return;
                args->get_VirtualKey(&key);
                if (auto name = shortcut(key)) {
                    // Older runtimes can still use their built-in Find dialog.
                    if (!view.finder && (key == 'F' || key == VK_F3)) return;
                    COREWEBVIEW2_PHYSICAL_KEY_STATUS state{};
                    args->get_PhysicalKeyStatus(&state);
                    args->put_Handled(TRUE);
                    if (!state.WasKeyDown) view.emit("key", name);
                }
            });
        if (FAILED(status)) return status;
        // The initial canvas notification may precede asynchronous creation.
        RECT bounds{};
        if (GetClientRect(host, &bounds)) controller->put_Bounds(bounds);
        return controller->put_IsVisible(IsWindowVisible(host));
    }

    void create() {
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
unsigned generation = 0;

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
                for (auto& item : views) item.second->create();
            }
            return S_OK;
        });
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, wide(profile).c_str(), nullptr, callback.Get());
    if (FAILED(hr)) fail(-1, "Cannot start Microsoft Edge WebView2 Runtime", hr);
}

API void webCreate(int id, HWND host) {
    if (views.count(id)) return;
    if (!host || GetWindowThreadProcessId(host, nullptr) != GetCurrentThreadId()) {
        fail(id, "Cannot attach WebView2 to Klassic canvas", E_HANDLE);
        return;
    }
    auto view = std::make_shared<View>(id, host);
    views.emplace(id, view);
    if (environment) view->create();
}

API void webBounds(int id, int width, int height, int visible) {
    auto it = views.find(id);
    if (it == views.end() || !it->second->controller) return;
    auto controller = it->second->controller;
    controller->put_Bounds({0, 0, width, height});
    controller->put_IsVisible(visible);
    controller->NotifyParentWindowPositionChanged();
}

API void webClose(int id) {
    auto it = views.find(id);
    if (it != views.end()) {
        auto view = it->second;
        views.erase(it);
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
    else if (cmd == "stop") {
        view->stopped = true;
        view->page->Stop();
    }
    else if (cmd == "homeSearch" && readText(view->page.Get(), &ICoreWebView2::get_Source) == "about:blank") {
        auto done = Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [weak = view->weak_from_this()](HRESULT hr, LPCWSTR json) -> HRESULT {
                if (auto tab = weak.lock(); tab && SUCCEEDED(hr) && json)
                    tab->emit("homeSearch", utf8(json));
                return S_OK;
            });
        view->page->ExecuteScript(wide(value).c_str(), done.Get());
    }
    else if (cmd == "find") view->find(value);
    else if (cmd == "findNext" && view->finder) view->finder->FindNext();
    else if (cmd == "findPrev" && view->finder) view->finder->FindPrevious();
    else if (cmd == "findStop" && view->finder) view->finder->Stop();
    else if (cmd == "zoomIn") view->zoom(10);
    else if (cmd == "zoomOut") view->zoom(-10);
    else if (cmd == "zoomReset") view->zoom(0);
    else if (cmd == "testDownload") view->smokeDownload = wide(value);
    else if (cmd == "cancelDownload" && view->latest) view->latest->Cancel();
    else if (cmd == "downloads") {
        ComPtr<ICoreWebView2_9> downloads;
        if (FAILED(view->page.As(&downloads)) || FAILED(downloads->OpenDefaultDownloadDialog()))
            view->emit("unsupported", "downloads");
        else view->emit("downloads");
    }
    else if (cmd == "focus") view->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

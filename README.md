# Krown

<table>
  <tr>
    <td align="center" width="100"><strong>English</strong></td>
    <td align="center" width="100"><a href="./README-ja.md">日本語</a></td>
  </tr>
</table>

Krown is a tabbed web browser for Windows x64 written in [Klassic](https://github.com/klassic/klassic). It uses Klassic’s `std.gui` for the tabs, address bar, history and bookmarks, and embeds Microsoft Edge WebView2 in each tab. The browser interface is in Japanese.

![Krown’s new tab page with a mountain lake at sunset](docs/Krown.jpg)

## Run Krown

Extract `Krown-Windows-x64.zip` and launch `Krown.exe`. Keep `KrownWeb.dll` in the same folder as the executable. Krown requires the [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/).

Type `example.org` in the address bar and press Enter to open it over HTTPS. Krown uses HTTP for loopback addresses such as `localhost:8080` and `127.0.0.1:3000`. Enter search terms to search DuckDuckGo. You can also pass a URL or search terms on the command line.

```powershell
.\Krown.exe https://klassic.github.io/klassic/
```

## Controls

| Shortcut | Action |
| --- | --- |
| Ctrl+L | Select the text in the address bar |
| Esc | Cancel edits to the address bar |
| Ctrl+T / Ctrl+W | Open or close a tab |
| Ctrl+Shift+T | Reopen the last closed web page’s URL in a new tab |
| Ctrl+Tab / Ctrl+Shift+Tab | Switch to the next or previous tab |
| Alt+← / Alt+→ | Go back or forward |
| Alt+Home | Open the home page |
| Ctrl+R / F5 | Reload the page |
| Ctrl+D | Add or remove a bookmark for the current page |

Drag tabs to reorder them. Middle-click a link to open it in a new tab. While a page loads, the reload button becomes a stop button.

Click the star to add or remove a bookmark. Click the folder to open a saved page. The clock shows up to 100 recently visited URLs from the current session. Krown also remembers up to 20 closed tab URLs until you quit.

## Local data and limitations

- Krown saves bookmarks in `%LOCALAPPDATA%\Krown\bookmarks.json`.
- WebView2 stores Krown’s profile in `%LOCALAPPDATA%\Krown\WebView2`. Cookies and cached data persist across sessions.
- The executable includes the home page and its artwork. Krown opens HTTP and HTTPS links. It blocks links to local files and external applications.
- When you click a link that requests a new window, Krown opens the URL in a new tab. Sign-in flows that rely on communication between windows and pop-ups opened automatically by scripts may fail.

## Build from source

On Windows x64, install [Klassic 0.14.0](https://github.com/klassic/klassic/releases/tag/v0.14.0), Visual Studio Build Tools with the **Desktop development with C++** workload, and the Windows SDK. Run these commands in PowerShell from the repository root.

```powershell
.\build.ps1 -Test -Package
.\build\Krown.exe
```

Pass the compiler path with `-Compiler` or set `KLASSIC_EXE`. If neither is set, the script checks `..\klassic\target\release\klassic.exe` before looking for `klassic` on PATH. On the first build it downloads the WebView2 SDK from NuGet and verifies its SHA-256 checksum. The `-Package` option creates `build\Krown-Windows-x64.zip`.

The `-Test` option runs unit tests for address handling and bookmarks, then launches Krown with a temporary profile. A local HTTP server written in Klassic serves test pages on `127.0.0.1`. The GUI test checks JavaScript changes to the page title and URL, back and forward navigation, reloading, the home page, tab management and bookmark persistence.

## Implementation

- [src/main.kl](https://github.com/klassic/krown/blob/main/src/main.kl) manages the window and each tab’s state. It routes events by canvas ID so they reach the right tab after you reorder tabs.
- [src/address.kl](https://github.com/klassic/krown/blob/main/src/address.kl) distinguishes URLs from search terms. [src/bookmarks.kl](https://github.com/klassic/krown/blob/main/src/bookmarks.kl) reads and writes bookmarks as JSON.
- [src/engine.kl](https://github.com/klassic/krown/blob/main/src/engine.kl) declares the foreign functions that Klassic calls. [native/webview.cpp](https://github.com/klassic/krown/blob/main/native/webview.cpp) manages WebView2 COM objects and queues events for Klassic.
- [src/assets/start.html](https://github.com/klassic/krown/blob/main/src/assets/start.html) defines the home page. Run `klassic tools/icon.kl` to regenerate the app icon.

The Win32 integration relies on two Klassic implementation details, `KlassicArea` and `GWLP_USERDATA`, to find the window handle (HWND) for each canvas. Run the GUI test after upgrading Klassic. The upstream issues cover [a proposed API for embedding native controls](https://github.com/klassic/klassic/issues/964) and [keyboard input in native child windows](https://github.com/klassic/klassic/issues/963).

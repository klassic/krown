# <img src="assets/pico/pico.png" width="52" height="52" align="center" alt="Pico"> Krown

<table>
  <tr>
    <td align="center" width="100"><strong>English</strong></td>
    <td align="center" width="100"><a href="./README-ja.md">日本語</a></td>
  </tr>
</table>

**Latest downloads for Windows x64** · [GUI + CLI (ZIP)](https://github.com/klassic/krown/releases/latest/download/Krown-Windows-x64.zip) · [CLI only (ZIP)](https://github.com/klassic/krown/releases/latest/download/Krown-CLI-Windows-x64.zip)

Krown is a Windows x64 browser written in [Klassic](https://github.com/klassic/klassic). Use `krown-cli.exe` to search and read sources from an agent or script. Open `Krown.exe` for a tabbed Japanese interface built with `std.gui` and Microsoft Edge WebView2.

## Search without a GUI

Extract either `Krown-Windows-x64.zip` or `Krown-CLI-Windows-x64.zip` and run these commands from that folder. The CLI uses Windows' system `curl.exe`. It works by itself, without WebView2, browser cookies or an API key for the default engine.

```powershell
.\krown-cli.exe search "Klassic プログラミング言語" --limit 10 --read 3
.\krown-cli.exe search Klassic --engine github --limit 3 --read 2
.\krown-cli.exe search "富士山" --engine wikipedia --limit 3 --read 3 --find 山頂
.\krown-cli.exe read "https://klassic.github.io/klassic/" --headings --links --find Klassic
```

`search` returns ranked links and snippets. `--read 3` also retrieves the first three pages and preserves each source in `results[].page.finalUrl`. The default FreeSerp search can return broad results for uncommon terms. Use GitHub to find repositories, Wikipedia for encyclopedia entries, Qiita for articles, or Brave with `BRAVE_SEARCH_API_KEY`.

Read one UTF-8 JSON response from stdout. Diagnostics go to stderr. Check `status` for `ok`, `empty`, `partial` or `error` and retain successful pages on exit 3. Run `krown-cli.exe jsonl` for repeated queries over a pipe. The reader extracts static text from public HTTP(S) pages. Treat remote content as untrusted data.

See the [CLI reference](docs/cli.md) for pagination, quoting sources, streaming input, limits and exit codes. The [live log](docs/cli-live-ja.md) includes actual failures and successful reads.

![Krown’s new tab page with a mountain lake at sunset](docs/Krown.jpg)

## Browse with the GUI

Extract `Krown-Windows-x64.zip` and launch `Krown.exe`. Keep `KrownWeb.dll` alongside it. Use an up-to-date [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/) for page search and downloads.

Type `example.org` in the address bar and press Enter to open it over HTTPS. Krown uses HTTP for loopback addresses such as `localhost:8080`. The gear button selects DuckDuckGo (default), Google or Bing for the address bar, home page and startup queries. You can also run `.\Krown.exe https://klassic.github.io/klassic/`.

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
| Ctrl+Shift+O / Ctrl+H | Search, open, edit or delete bookmarks / history entries |
| Ctrl+F / Esc | Open / close the page search bar |
| Enter in search or F3 / Shift+F3 | Next / previous match |
| Ctrl+plus / Ctrl+minus / Ctrl+0 | Zoom in / out / reset |
| Ctrl+J | Open the downloads list |

Drag tabs to reorder them. Middle-click a link to open a new tab. During navigation the reload button stops loading. Use the percentage menu for zoom and the arrows to move between matches. The latest download in each tab has a progress bar and a cancel button. A failed load or renderer exit offers a retry for that tab.

## Local data and limitations

- Under `%LOCALAPPDATA%\Krown`, `bookmarks.json` stores bookmarks and `settings.json` stores preferences. The clock shows up to 100 recent URLs. Ctrl+Shift+T remembers up to 20 recently closed URLs until exit.
- History persistence and session restoration are independent, off by default. Turning either off deletes `history.json` or `session.json` respectively. After a normal exit, starting with no arguments restores up to 100 tabs in order and the selected tab. Invalid session data opens a fresh tab.
- WebView2 separately persists cookies and cache under `%LOCALAPPDATA%\Krown\WebView2`. The CLI never opens that profile.
- Krown opens HTTP(S) links. Links to local files or external applications are blocked. Pop-ups requiring direct communication with the opener may fail. A browser-process failure can affect all tabs.

## Build from source

Run PowerShell from the repository root. The CLI build needs no Visual Studio, WebView2 SDK or C++ compiler. For both programs, install Visual Studio Build Tools with **Desktop development with C++** and the Windows SDK.

```powershell
.\build.ps1 -CliOnly -Test -Package
.\build.ps1 -Test -Package
```

The ZIPs appear in `build\`. Supply `-Compiler` or set `KLASSIC_EXE` to select a compiler. Otherwise the script looks for Klassic 0.17 or newer in `..\klassic\target\release` and on PATH. If needed it downloads [Klassic 0.17.0](https://github.com/klassic/klassic/releases/tag/v0.17.0) into `build\`. The GUI build downloads the WebView2 SDK from NuGet. Both downloads are SHA-256 checked.

`-Test` uses fixed responses and separate CLI processes. The full build also tests WebView2 against local HTTP pages in a temporary profile. The test simulates a renderer-exit event. To exercise a real public search separately, close the GUI and run `.\tools\check-live.ps1` from the source tree.

## Publishing a release

Push a new version tag such as `v0.2.1` to start the [Release workflow](https://github.com/klassic/krown/actions/workflows/release.yml). It builds and tests both Windows x64 ZIPs, then publishes them together on GitHub Releases. Tags such as `v0.2.1-rc.1` publish a prerelease and leave the latest stable downloads unchanged. **Run workflow** tests both packages and previews the notes without publishing.

## Implementation

- [console.kl](https://github.com/klassic/krown/blob/main/src/console.kl) handles CLI arguments and JSON Lines. [retrieve.kl](https://github.com/klassic/krown/blob/main/src/retrieve.kl) combines provider results, public HTTP requests and static text extraction.
- [main.kl](https://github.com/klassic/krown/blob/main/src/main.kl) manages tabs, navigation, settings and dialogs. [webview.cpp](https://github.com/klassic/krown/blob/main/native/webview.cpp) connects WebView2 to Klassic’s public `nativeCanvas` API. [start.html](https://github.com/klassic/krown/blob/main/src/assets/start.html) and its artwork are embedded.
- Krown uses a Windows pipe reader pending [incremental stdin support](https://github.com/klassic/klassic/issues/1039) and builds with `--no-cache` to work around [Klassic #1040](https://github.com/klassic/klassic/issues/1040).

# Krown

<table>
  <tr>
    <td align="center" width="100"><a href="./README.md">English</a></td>
    <td align="center" width="100"><strong>日本語</strong></td>
  </tr>
</table>

[Klassic](https://github.com/klassic/klassic) で作った Windows x64 向けのタブブラウザです。画面の表示言語は日本語です。タブ、アドレスバー、履歴、ブックマークは Klassic の `std.gui` で実装し、各タブに Microsoft Edge WebView2 を埋め込んでいます。

![山と湖を描いた Krown の新しいタブ](docs/Krown.jpg)

## 起動

`Krown-Windows-x64.zip` を展開し、`Krown.exe` を起動します。`KrownWeb.dll` は実行ファイルと同じフォルダーに置いてください。実行には [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/) が必要です。

アドレスバーに `example.org` と入力して Enter を押すと、HTTPS で開きます。`localhost:8080` や `127.0.0.1:3000` には HTTP を使います。検索語を入力すると DuckDuckGo で検索します。コマンドラインからも URL や検索語を渡せます。

```powershell
.\Krown.exe https://klassic.github.io/klassic/
```

## 操作

| キー | 動作 |
| --- | --- |
| Ctrl+L | アドレスバーの内容を選択 |
| Esc | アドレスバーの編集を取り消す |
| Ctrl+T / Ctrl+W | タブを開く / 閉じる |
| Ctrl+Shift+T | 最後に閉じた Web ページの URL を新しいタブで開く |
| Ctrl+Tab / Ctrl+Shift+Tab | 次 / 前のタブに切り替える |
| Alt+← / Alt+→ | 戻る / 進む |
| Alt+Home | ホームを開く |
| Ctrl+R / F5 | 再読み込み |
| Ctrl+D | 表示中のページをブックマークに追加、または削除 |

タブはドラッグで並べ替えられます。リンクを中クリックすると別タブで開きます。読み込み中は再読み込みボタンが中止ボタンに変わります。

星ボタンでブックマークを切り替え、フォルダーボタンから保存したページを開けます。時計ボタンを押すと、今回の起動中に開いた直近 100 件までの URL が表示されます。閉じたタブの URL は、アプリを終了するまで最大 20 件記憶します。

## 保存場所と制限

- `%LOCALAPPDATA%\Krown\bookmarks.json` にブックマークを保存します。
- `%LOCALAPPDATA%\Krown\WebView2` は Krown 専用の WebView2 プロファイルです。Cookie、キャッシュなどは終了後も残ります。
- 起動ページの HTML と風景画は実行ファイルに入っています。ページの移動先は HTTP と HTTPS に限定しています。ローカルファイルや外部アプリを開くリンクには対応していません。
- ユーザーが操作した別ウィンドウへのリンクは URL を新しいタブで開きます。元のページとのウィンドウ間通信が必要なログインや、スクリプトが自動で開くポップアップは動作しないことがあります。

## ソースからビルド

Windows x64 で [Klassic 0.14.0](https://github.com/klassic/klassic/releases/tag/v0.14.0)、Visual Studio Build Tools の「C++ によるデスクトップ開発」と Windows SDK を用意します。PowerShell でリポジトリのルートから実行してください。

```powershell
.\build.ps1 -Test -Package
.\build\Krown.exe
```

コンパイラは `-Compiler`、環境変数 `KLASSIC_EXE`、隣の `..\klassic\target\release\klassic.exe`、PATH 上の `klassic` の順に探します。初回に NuGet から WebView2 SDK を取得し、SHA-256 を照合します。配布用の ZIP は `build\Krown-Windows-x64.zip` に作られます。

`-Test` は URL 判定とブックマークの単体テストを実行し、続いて実際の Krown を一時プロファイルで起動します。Klassic で 127.0.0.1 上にテスト用 HTTP サーバーを立て、JavaScript によるタイトルと URL の変更、戻る・進む、再読み込み、ホーム、タブ操作、保存を検証します。

## 実装

- [src/main.kl](https://github.com/klassic/krown/blob/main/src/main.kl) がウィンドウとタブごとの状態を管理します。タブを並べ替えてもイベントの宛先が変わらないように、キャンバスの ID を使います。
- [src/address.kl](https://github.com/klassic/krown/blob/main/src/address.kl) が URL と検索語を判別し、[src/bookmarks.kl](https://github.com/klassic/krown/blob/main/src/bookmarks.kl) が JSON ファイルを読み書きします。
- [src/engine.kl](https://github.com/klassic/krown/blob/main/src/engine.kl) が Klassic の FFI を宣言します。[native/webview.cpp](https://github.com/klassic/krown/blob/main/native/webview.cpp) は WebView2 の COM オブジェクトを管理し、イベントをキューで Klassic に返します。
- [src/assets/start.html](https://github.com/klassic/krown/blob/main/src/assets/start.html) が起動ページです。アプリアイコンは `klassic tools/icon.kl` で再生成できます。

現在の Win32 連携は、Klassic のキャンバスに対応する HWND を特定する際に `KlassicArea` と `GWLP_USERDATA` の内部仕様に依存します。Klassic の更新時には GUI テストを実行してください。本家に [ネイティブ部品を埋め込む API の提案](https://github.com/klassic/klassic/issues/964) と [外部の子ウィンドウにキーを送った際の不具合](https://github.com/klassic/klassic/issues/963) を報告しています。

# Krown CLI の実検索記録

2027 年 1 月 1 日、Windows 11 Pro x64 で確認した。時刻は日本時間。検索順位や取得可否は実行時に変わる。ここに挙げた検索とページ取得はすべて外部サービスへの実通信で、テスト用の応答は使っていない。

## 最優先の確認

Klassic 0.17.0 で作った `krown-cli.exe` を、Krown の GUI が動いていない状態で別プロセスから呼び出した。標準出力を UTF-8 として厳密にデコードし、JSON 一件として読んだ。

```powershell
.\build\krown-cli.exe search "Klassic プログラミング言語" --limit 10 --read 3
```

14:46:36–37 に FreeSerp から 10 件返り、上位 3 件の本文取得はすべて HTTP 200、`status=ok`、`readCount=3`、`failedCount=0`、終了コード 0 だった。残り 7 件は検索結果だけを返した。

| 順位と取得先 | 抽出した文字数 | 今回返した文字数 |
| --- | ---: | ---: |
| 1. [Python.jp](https://www.python.jp/) | 2,708 | 2,708 |
| 2. [日本語版 Wikipedia の「プログラミング言語」](https://ja.wikipedia.org/wiki/プログラミング言語) | 21,847 | 12,000 |
| 3. [INTERNET Watch の記事](https://internet.watch.impress.co.jp/docs/yajiuma/1623237.html) | 668 | 668 |

2 位は `truncated=true`、`nextOffset=12000`。各項目に検索時の `snippet` と取得した `page.text` が別々にあり、`page.finalUrl` で出典を確認できた。上位は言語一般を扱っており、Klassic 自体を調べる場合には次のリポジトリ検索が役立った。

```powershell
.\build\krown-cli.exe search Klassic --engine github --limit 3 --read 2 --max-chars 300 --find Klassic
```

14:46:02 に公式 0.17.0 のコンパイラから同じ CLI ソースを実行し、3 件中 2 件を取得した。1 位は [klassic/klassic](https://github.com/klassic/klassic)（10,788 文字）、2 位は [GHGHGHKO/klassic-quote-api](https://github.com/GHGHGHKO/klassic-quote-api)（1,984 文字）。2 件とも HTTP 200 で、終了コードは 0。2 位は別のプロジェクトなので、名前の一致だけで出典を選ばないこと。

## 他の実行結果

以下には開発途中の Klassic 0.15.0 での検証も含む。`search` と `read` はそれぞれ `krown-cli.exe` のサブコマンド。

| 時刻 | 問い合わせ | 結果 |
| --- | --- | --- |
| 14:39:23 | 最優先のコマンド、修正前 | 10 件、本文 2 件。3 位を `requires_javascript` と誤判定して `partial`、終了 3。`body` のクラス名で文書全体を除外する処理を修正した。 |
| 14:39:32 | `search "site:klassic.github.io std.gui" --limit 5` | `empty`、0 件、終了 0。 |
| 14:39:33–35 | `search "富士山" --engine wikipedia --limit 3 --read 3 --max-chars 1500` | 3 件すべて取得。出典は [富士山](https://ja.wikipedia.org/wiki/富士山)、[富士山本宮浅間大社](https://ja.wikipedia.org/wiki/富士山本宮浅間大社)、[富士市](https://ja.wikipedia.org/wiki/富士市)。 |
| 14:41:24 | `read https://klassic-lang.org/ --offset 300 --max-chars 180` | 300 文字目から続きを取得。全体は 3,528 文字。 |
| 14:41:25 | `search "富士山" --engine wikipedia --limit 3 --page 2` | 4～6 位を取得。本文取得 0 件、`nextPage=3`。 |
| 14:41:28 | `search "プログラミング言語" --domain python.jp --limit 5 --read 2 --headings --find Python` | 2 件。両方の本文を取得。 |
| 14:41:28 | `search Klassic --engine qiita --limit 5 --read 2 --max-chars 200` | 2 件。両方の本文を取得。 |
| 14:42:50、14:43:02 | FreeSerp で最優先の検索と `site:klassic.github.io std.gui` を再実行 | 2 回とも `timeout`、終了 5。HTTP 応答を受け取れなかった。 |
| 14:43:04 | `jsonl` に書籍の URL、不正な JSON、「富士山」の 2 ページ目の順で入力 | `調査1` のページ取得、`invalid_json`、`調査2` の検索 3 件と本文 1 件の順に応答した。 |
| 14:46:37 | `read https://klassic.github.io/klassic/ --headings --links --find Klassic --max-chars 300` | 0.17.0 で [転送先の書籍](https://klassic-lang.org/) を取得。本文 3,528 文字、見出し 10 件、リンク 17 件、抜粋 13 件、`nextOffset=300`。 |

14:49:30–33 に Windows PowerShell 5.1 から下記の Wikipedia 用スクリプトを実行し、Klassic 0.17.0 で作った配布用 CLI でも「富士山」の上位 3 件を取得した。順に 42,015、24,209、33,970 文字で、いずれも HTTP 200。失敗 0 件、終了コード 0。

調査時に DuckDuckGo の HTML 検索は人間確認を返したため、そこで利用を止めた。Brave は認証情報がなく、キー未設定時のエラーと固定応答の解析だけを確認した。CLI は障害時に他の検索先へ勝手に問い合わせない。

## 再検証

`.\build.ps1 -CliOnly -Test` では、固定データと外部通信を行わないプロセステストだけを実行する。実際の検索には次のスクリプトを明示的に実行する。1 回の検索と指定件数の本文取得を行い、件数・出典・取得時刻・各成否を出力する。期待件数に満たない場合も、自動で再試行しない。

```powershell
.\tools\check-live.ps1
.\tools\check-live.ps1 -Engine wikipedia -Query "富士山" -Limit 3 -Read 3
```

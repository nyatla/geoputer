# `fs.list`

`logs` は `log_points` または `files_read` 対応時、`export` は `files_read` 対応時に利用できる。現行形式の記録点数は、ヘッダー512バイトの後に収まる完全な32バイトレコードの数をファイルサイズから算出する。点の検証は `log.point` の読出し時に行う。現行のBLEモードでは既定件数と上限は3件。上限は `sys.info.limits.entries` で確認できる。

`logs` の `id` はファイル名。 `export` の `id` は `export/<ファイル名>` とし、`name` にはファイル名だけを返す。`export` は直下にあるASCIIの公開ファイルを名前の降順で列挙し、カーソルには同じディレクトリのファイル名を使う。ファイル名は最大51バイトで、英数字、ドット、ハイフン、アンダースコアを使える。先頭がドットの名前、連続したドットを含む名前、サブディレクトリは列挙しない。

FATは時差を保持しないため、`modified` の換算では書込み元と端末の設定時差が一致しているものとして扱う。不正な日時も `null` になる。

`id` と `version` は、後続要求の `file` と `version` に渡す。ファイルの版はファイルサイズとFAT更新日時から決まる。同じ名前・サイズ・FAT更新日時で置き換えたファイルは区別できない。ロガーが保持しているファイルは `readable: false` で一覧に含める。

`directory` にSD内の絶対パスを指定できる。`/`、`/geoputer`、`/geoputer/dataset`、`/geoputer/dataset/<識別名>`、`/geoputer/logs`、`/geoputer/export` が列挙対象。絶対パスを使った場合は `id` も絶対パスになり、`directory` でディレクトリかどうかを返す。従来の `logs` と `export` の指定も利用できる。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `directory` | 公開ディレクトリのパス。例 `/geoputer/dataset` |
| `cursor` | 続きから取得する際に直前の `continuation` を指定。初回は省略または `null` |
| `limit` | 取得する最大件数。省略時は端末の既定値 |

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `files` | ファイル情報の配列 |
| `continuation` | 次ページの取得に使う値。最終ページは `null` |
| `files[].id` | 後続のファイル操作に使用する識別子 |
| `files[].name` | 表示用のファイル名 |
| `files[].size` | ファイルサイズ。バイト |
| `files[].records` | 保存された測位点の件数。 `logs` のみ。算出できない場合は `null` |
| `files[].modified` | FATの更新日時を端末の設定時差で解釈したUTCのUnix時刻。ミリ秒。不明なら `null` |
| `files[].version` | ファイルの版。16桁の16進文字列 |
| `files[].readable` | 現在、内容を読み出せるか |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "fs.list",
  "params": {
    "directory": "logs",
    "limit": 3
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "files": [
      {
        "id": "20260617_090000_0.gps.dat",
        "name": "20260617_090000_0.gps.dat",
        "size": 10485760,
        "records": 327664,
        "modified": 1781654400000,
        "version": "00a000005cd14800",
        "readable": true
      }
    ],
    "continuation": null
  }
}
```

## 主なエラー

SDを利用できない場合は `unavailable`。指定した公開先に対応していない場合は `unsupported`。

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "error": {
    "code": -32010,
    "message": "unavailable",
    "data": {
      "reason": "unavailable"
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

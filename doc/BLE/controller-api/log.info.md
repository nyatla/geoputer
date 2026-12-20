# `log.info`

`log_records` 対応時に利用できる。`fs.list` の `logs` 一覧の `id` と `version` を `file` と `version` に渡す。DATヘッダーを検証し、形式、件数、記録開始時刻を返す。件数はファイルサイズから完全なレコードだけを数える。

| 応答項目 | 意味・単位 |
| --- | --- |
| `format` | DATの形式番号。現行は `1` |
| `records` | 完全なレコードの件数 |
| `started` | ヘッダーの記録開始時刻。UTCのUnix時刻をミリ秒で表す。旧ファイルで不明な場合は `null` |

`started` は記録を開始したときのシステムクロックの値。各点のGPS時刻はレコードに格納する。ファイルの版とDATの形式番号は別の値として扱う。

## 送信・応答例

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "log.info",
  "params": {
    "file": "20260617_090000_0.gps.dat",
    "version": "00a000005cd14800"
  }
}
```

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "format": 1,
    "records": 327664,
    "started": 1781654400000
  }
}
```

SDを利用できない場合は `unavailable`、ロガーが保持中の場合は `busy`、存在しない場合は `not_found`、版が異なる場合は `stale_state`、ヘッダーや読出しに問題がある場合は `io_error`。

[コマンド一覧](README.md) · [DATファイル仕様](../../dev/07_測位記録ファイル仕様.md)

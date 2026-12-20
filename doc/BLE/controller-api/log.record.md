# `log.record`

`log_records` 対応時に利用できる。保存済みDATから番号順に生レコードを送る。ファイルヘッダーと末尾の不完全なレコードを除く。レコードの形式は [`log.info`](log.info.md) で取得できる。DAT形式1のレコードは32バイト。

| 要求項目 | 意味・単位 |
| --- | --- |
| `file` | `fs.list` の `logs` 一覧にある `id` |
| `version` | 一覧にある `version` |
| `index` | 0始まりのレコード番号。符号なし32ビット整数 |
| `count` | 要求件数。1以上の符号なし32ビット整数 |

末尾にかかる要求は残りの完全なレコードを送る。`index` が総件数と等しければ、バイナリ電文を省略して0件で完了する。総件数を超える場合は `invalid_params`。

データがある場合は、途中結果の `params.binary.mode` を `single` とし、既定の `chunk_u16le;record` で最大8192バイトずつ送る。最終応答の `count` は送信したレコード件数、`eof` は最後の完全なレコードまで取得したかを表す。続きの番号は要求の `index` に応答の `count` を足して求める。

## 送信・応答例

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "method": "log.record",
  "params": {
    "file": "20260617_090000_0.gps.dat",
    "version": "00a000005cd14800",
    "index": 42,
    "count": 2
  }
}
```

```json
{
  "id": 2,
  "params": {
    "index": 0,
    "binary": {
      "mode": "single"
    }
  }
}
```

```text
[40 00][レコード42と43の64バイト][00 00]
```

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "result": {
    "count": 2,
    "eof": false
  }
}
```

転送を始める前のエラーは [`log.info`](log.info.md) と同じ。転送中の読出しや送信に失敗した場合はNUSのバイナリ転送規則に従って接続を閉じる。

[コマンド一覧](README.md) · [DATファイル仕様](../../dev/07_測位記録ファイル仕様.md)

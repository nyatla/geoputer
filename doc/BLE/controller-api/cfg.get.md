# `cfg.get`

引数なし。公開対象の設定の現在値を `values` に返す。設定の操作は読み出し専用とする。以下の項目のうち機器が提供できるものを返す。

| キー | 値 |
| --- | --- |
| `logging` | 測位点の記録間隔。ミリ秒 |
| `flush` | SDカードへのまとめ書き間隔。ミリ秒 |
| `sync` | `gps` または `manual` |
| `timezone` | UTCから現地時刻への差。分 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "cfg.get"
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "values": {
      "logging": 10000,
      "flush": 10000,
      "sync": "gps",
      "timezone": 540
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

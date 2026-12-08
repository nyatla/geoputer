# `log.get`

引数なし。`logger` トピックの現在値と `revision` を返す。`live.get` に `topics: ["logger"]` を渡した場合と同じ読み出し処理を使う別名とする。診断では引数なしの `/log.get` でも呼び出せる。単発の取得に用いる。購読中の状態は `live.sub` の初期応答とNotifyで更新される。GPS受信と測位は `gps` トピックで取得する。

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `revision` | 状態更新番号 |
| `state` | 現在の記録状態を `state.logger` に返す。[記録の項目](../controller-api.md#記録-logger)を参照 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "log.get"
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "revision": 84,
    "state": {
      "logger": {
        "state": "recording",
        "session": 19,
        "started": 1781654400000,
        "elapsed": 9000,
        "saved": 8,
        "buffered": 1,
        "capacity": 64,
        "dropped": 0,
        "filename": "20260617_090000_0.gps.dat",
        "fault": null,
        "actions": [
          "pause",
          "stop"
        ]
      }
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

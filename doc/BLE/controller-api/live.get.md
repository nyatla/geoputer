# `live.get`

`topics` は `gps`、`place`、`logger`、`system` の配列。省略時は利用可能な全トピックを取得する。各トピックの状態を同じ `revision` で返す。単発の取得に用いる。購読中の状態は `live.sub` の初期応答とNotifyで更新される。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `topics` | 取得対象の配列。 `gps`、`place`、`logger`、`system` から選ぶ。省略時は利用可能な全トピック |

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `revision` | 状態更新番号 |
| `state` | 指定トピックの状態。[状態の項目](../controller-api.md#状態の項目)を参照 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "live.get",
  "params": {
    "topics": [
      "gps"
    ]
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "revision": 82,
    "state": {
      "gps": {
        "fix": true,
        "sequence": 402,
        "lat": 356800000,
        "lon": 1400200000,
        "timestamp": 1781654400000,
        "speed": 1200,
        "heading": 14200,
        "altitude": 12300,
        "satellites": 9,
        "reception": "fix",
        "age": 20,
        "hdop": 85
      }
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

# `live.sub`

`topics` は1件以上を指定する。`interval` の省略時は機器の既定値を使い、設定が機器の最小周期を下回る場合は最小周期を適用して応答に返す。`gps` を指定すると、初期状態とNotifyの両方に緯度・経度の項目が含まれる。購読中の状態は初期応答とNotifyで更新する。記録操作への最終応答は、その操作の結果を示す。初期状態の最終応答後にNotifyを配信する。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `topics` | 購読対象の配列。 `gps`、`place`、`logger`、`system` から1件以上を指定 |
| `interval` | 要求する通知間隔。ミリ秒。最小値と省略時の値は `sys.info` で取得 |

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `subscription` | 新しい購読番号 |
| `interval` | 適用した通知間隔。ミリ秒 |
| `revision` | 状態更新番号 |
| `state` | 指定トピックの状態。[状態の項目](../controller-api.md#状態の項目)を参照 |

## 通知の項目

| 項目 | 意味・単位 |
| --- | --- |
| `event` | イベント名 |
| `subscription` | 通知元の購読番号 |
| `data` | 状態更新番号 `revision` と更新したトピックの状態 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "live.sub",
  "params": {
    "topics": [
      "gps"
    ],
    "interval": 1000
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "subscription": 3,
    "revision": 82,
    "interval": 1000,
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

**通知**

```json
{
  "event": "live.gps",
  "subscription": 3,
  "data": {
    "revision": 83,
    "gps": {
      "fix": true,
      "sequence": 403,
      "lat": 356800010,
      "lon": 1400200010,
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
```

### 記録の停止

`logger` を購読中のやり取り。応答は停止処理の受付を示し、保存と終了の完了は `stopped` で伝える。

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "method": "log.set",
  "params": {
    "state": "stopped",
    "session": 19
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "result": {
    "accepted": true,
    "session": 19
  }
}
```

**通知**

```json
{
  "event": "live.state",
  "subscription": 4,
  "data": {
    "revision": 85,
    "logger": {
      "state": "stopping",
      "session": 19,
      "started": 1781654400000,
      "elapsed": 9000,
      "saved": 8,
      "buffered": 1,
      "capacity": 64,
      "dropped": 0,
      "filename": "20260617_090000_0.gps.dat",
      "fault": null,
      "actions": []
    }
  }
}
```

**通知**

```json
{
  "event": "live.state",
  "subscription": 4,
  "data": {
    "revision": 86,
    "logger": {
      "state": "stopped",
      "session": 19,
      "started": 1781654400000,
      "elapsed": 9000,
      "saved": 9,
      "buffered": 0,
      "capacity": 64,
      "dropped": 0,
      "filename": "20260617_090000_0.gps.dat",
      "fault": null,
      "actions": [
        "start"
      ]
    }
  }
}
```

### SD抜去を検出した場合

`system`、`place`、`gps` を購読中のやり取り。SDと地名の無効化は同じ版番号で通知でき、以降も測位の通知が届く。

**通知**

```json
{
  "event": "live.state",
  "subscription": 5,
  "data": {
    "revision": 90,
    "system": {
      "mode": "ble_remote",
      "clock": 1781654400000,
      "timezone": 540,
      "sd": "no_card",
      "battery": 74,
      "charging": false,
      "dataset": null
    }
  }
}
```

**通知**

```json
{
  "event": "live.place",
  "subscription": 5,
  "data": {
    "revision": 90,
    "place": {
      "status": "unavailable",
      "reason": "dataset_unavailable",
      "sequence": null
    }
  }
}
```

**通知**

```json
{
  "event": "live.gps",
  "subscription": 5,
  "data": {
    "revision": 91,
    "gps": {
      "fix": true,
      "sequence": 404,
      "lat": 356816410,
      "lon": 1400271940,
      "timestamp": 1781654401000,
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
```

## 主なエラー

購読は1接続につき最大1件。既に購読がある場合は `busy` を返し、既存の購読を継続する。`live.unsub` の応答を受けてから再要求できる。

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "error": {
    "code": -32010,
    "message": "busy",
    "data": {
      "reason": "busy"
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

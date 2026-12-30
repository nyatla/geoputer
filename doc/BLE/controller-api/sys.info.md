# `sys.info`

引数なし。スラッシュ形式は `/sys.info`。APIの版は4.3で、ファームの版とは独立している。

## 応答の項目

| 項目 | 意味 |
| --- | --- |
| `major` | APIのメジャー版 |
| `minor` | APIのマイナー版 |
| `firmware` | ファームウェアの版 |
| `mode` | 動作モード。 `ble_remote` |
| `capabilities` | 提供する[機能名](../controller-api.md#接続と状態購読)の配列 |
| `limits` | 要求・転送の上限 |
| `ble` | BLE接続の情報。取得できる場合に返す |
| `map` | 地図転送の対応情報。対応する方式のみ返す |

### 要求・転送の上限 `limits`

| 項目 | 意味・単位 |
| --- | --- |
| `request` | テキスト要求の本文の最大バイト数 |
| `interval` | 通知の最小・既定間隔。ミリ秒 |
| `entries` | `fs.list` の1ページの最大件数 |
| `lookups` | `geo.batch` と `geo.names` で1要求あたりに検索できる最大件数 |
| `range` | `fs.read` で1回に要求できる最大バイト数 |
| `segment` | 単一バイナリ転送で端末が送る1チャンクのデータ部の最大バイト数 |
| `upload` | `fs.write` の1要求で受け取れるバイナリデータの最大バイト数。チャンクヘッダと終端は含まない |

### BLE接続情報 `ble`

| 項目 | 意味・単位 |
| --- | --- |
| `mtu` | 有効なATT MTU。バイト |
| `payload` | ATT MTUと送信バッファを考慮したNUS通知1回のデータ部の上限。バイト |
| `period` | 接続間隔。マイクロ秒 |
| `latency` | 省略できる接続イベントの回数 |
| `timeout` | リンク監視タイムアウト。ミリ秒 |
| `txphy` | 本体の送信PHY。1はLE 1M、2はLE 2M、3はLE Coded。取得できる場合に返す |
| `rxphy` | 本体の受信PHY。値は `txphy` と共通 |

### 地図転送の対応情報 `map`

| 項目 | 意味・単位 |
| --- | --- |
| `rect` | `geo_rect` の対応情報 |
| `rect.columns` | 矩形の幅の上限。セル数 |
| `rect.rows` | 矩形の高さの上限。セル数 |
| `rect.area` | 矩形全体の上限。セル数 |
| `rect.encodings` | 指定可能な圧縮方式の配列。既定値の `rle` を含む |
| `block` | `geo_block` の対応情報 |
| `block.maximum` | 1ブロックの最大長。バイト |
| `block.available` | 対象データセットでの利用可否。事前に判定できる場合に返せる |

矩形の要求は実際に返された幅・高さ・面積の上限すべてに従う。仕様上の上限は各辺512セル。

`files_write` はデータセットのファイル操作を示す。API 4.3から、`fs.write` は単一バイナリモードでデータを受け取る。

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "sys.info"
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "major": 4,
    "minor": 3,
    "firmware": "0.4.0",
    "mode": "ble_remote",
    "ble": {
      "mtu": 247,
      "payload": 244,
      "period": 30000,
      "latency": 0,
      "timeout": 4000
    },
    "capabilities": [
      "live",
      "settings_read",
      "logger",
      "log_points",
      "log_records",
      "files_read",
      "files_write",
      "geo_lookup",
      "geo_names",
      "reboot",
      "geo_rect",
      "geo_block"
    ],
    "limits": {
      "request": 8192,
      "interval": 1000,
      "upload": 2048,
      "lookups": 16,
      "entries": 3,
      "range": 4294967295,
      "segment": 8192
    },
    "map": {
      "rect": {
        "columns": 512,
        "rows": 512,
        "area": 262144,
        "encodings": [
          "raw",
          "rle"
        ]
      },
      "block": {
        "maximum": 4294967295
      }
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

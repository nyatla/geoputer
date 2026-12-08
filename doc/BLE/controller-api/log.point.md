# `log.point`

`log_points` 対応時に利用できる。`fs.list` の `logs` 一覧の項目から得た `id` と `version` を `file` と `version` に渡す。0始まりの `index` を指定する。対象ファイルのヘッダーを確認し、指定した1点のレコードを検証して `point` を返す。ログ全体の走査やバイナリモードへの切替は不要。

`point.time` はその測位点のUTC時刻。座標、標高、速度、進行方位、HDOP、衛星数はライブ測位と同じ単位で返す。ログの有効フラグが落ちている項目は `null` とする。地名を表示する場合は、受け取った座標を `geo.lookup` に渡せる。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `file` | `fs.list` の一覧項目にある `id` |
| `version` | `fs.list` の一覧項目にある `version` |
| `index` | 取得する点の番号。0始まり |

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `point` | 測位点。座標・標高などの単位は[GPSの項目](../controller-api.md#gps-gps)と共通 |
| `point.time` | ログに保存したUTCのUnix時刻。ミリ秒 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "log.point",
  "params": {
    "file": "20260617_090000_0.gps.dat",
    "version": "00a000005cd14800",
    "index": 42
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "point": {
      "time": 1781654400000,
      "lat": 356800000,
      "lon": 1400200000,
      "altitude": 12300,
      "speed": 1200,
      "heading": 14200,
      "hdop": 85,
      "satellites": 9
    }
  }
}
```

## 主なエラー

SDを利用できない場合は `unavailable`。範囲外の点番号は `invalid_params`、ファイルが存在しない場合は `not_found`、ファイル版の不一致は `stale_state`。ロガーが対象ファイルを保持している間は、一時停止中や終了処理中も `busy` を返す。読出しや検証に失敗した場合は `io_error`。

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "error": {
    "code": -32010,
    "message": "stale state",
    "data": {
      "reason": "stale_state"
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md) · [測位記録ファイル仕様](../../dev/07_測位記録ファイル仕様.md)

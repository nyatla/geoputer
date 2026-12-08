# `log.set`

`state` に目標状態を指定する。本体の `G` と同じ記録処理を使用する。

| 目標状態 | 操作 |
| --- | --- |
| `recording` | 停止中は新規記録を開始。一時停止中は同じセッションを再開 |
| `paused` | 新しい測位点の記録を一時停止し、未保存分の書込みを要求 |
| `stopped` | 記録を停止し、未保存分の書込みとファイルの終了を要求 |

開始・再開後は、操作の確定後に新しく到着した有効な測位点から記録する。新規記録の開始では `session` を省略する。稼働中の記録を操作する場合は、`log.get` またはNotifyで得た `session` を付ける。すでに目標状態にある場合はその状態を維持する。記録を開始していない状態で停止を指定したときのセッションIDは `null`。

成功応答は受付を示す。実際の状態は `log.get` または `logger` を購読した `live.state` で確認する。保存に失敗した場合はバッファを保持して再試行し、ログを閉じるまで `stopping` を維持する。別の記録を指すIDには `stale_state`、処理待ちや終了中は `busy`、時刻やSDが利用できない場合は `unavailable` を返す。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `state` | 目標とする記録状態。上の目標状態の表を参照 |
| `session` | 操作対象の記録セッション番号。新規開始時は省略 |

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `accepted` | 操作を受け付けた場合は `true` |
| `session` | 対象の記録セッション番号。未発行なら `null` |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "log.set",
  "params": {
    "state": "recording"
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "accepted": true,
    "session": 19
  }
}
```

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "method": "log.set",
  "params": {
    "state": "paused",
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

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 3,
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
  "id": 3,
  "result": {
    "accepted": true,
    "session": 19
  }
}
```

[コマンド一覧](README.md) · [共通規則と状態遷移](../controller-api.md)

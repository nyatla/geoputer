# `live.unsub`

`subscription` を指定して購読を解除する。今回解除できた場合は `unsubscribed: true`。解除済みの同一IDには `false` を返す。クライアントは解除要求を送った時点で同じIDのNotifyを破棄する。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `subscription` | 解除する購読番号。 `live.sub` の応答で取得 |

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `unsubscribed` | この要求で解除した場合は `true`。解除済みなら `false` |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "live.unsub",
  "params": {
    "subscription": 3
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "unsubscribed": true
  }
}
```

## 主なエラー

この接続で発行されていない購読IDを指定した場合。

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "error": {
    "code": -32010,
    "message": "invalid params",
    "data": {
      "reason": "invalid_params"
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

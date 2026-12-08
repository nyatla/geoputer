# `sys.reboot`

引数なし。現在の起動モードのまま再起動する。成功応答の `accepted` は受付を示す。送信を完了してから再起動し、クライアントは再接続後に `sys.info` からやり直す。

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `accepted` | 再起動を受け付けた場合は `true` |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "sys.reboot"
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "accepted": true
  }
}
```

## 主なエラー

ロガーが動作中、または記録の保存やファイル転送が進行中の場合は受付不可。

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

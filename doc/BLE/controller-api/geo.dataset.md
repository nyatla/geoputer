# `geo.dataset`

引数なし。選択中の地図セットIDと版、表示タイトル、選択中の辞書ID、利用可能な辞書IDの一覧を返す。タイトルは本体の表示言語を優先する。`rev` は検証済みの地図索引に記録された地図の識別情報から算出する。辞書の選択は `wordbook` で区別する。未選択、データセット不良、SDの利用不能の場合は `dataset_unavailable` を返す。

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `id` | 選択中のデータセットの識別名 |
| `rev` | データセットの版 |
| `title` | データセットの表示名 |
| `wordbook` | 選択中の辞書の識別名 |
| `wordbooks` | 選択可能な辞書の識別名の配列 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "geo.dataset"
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "id": "jp-n03-y2026-1",
    "rev": 3,
    "wordbook": "ja",
    "title": "日本・市区町村",
    "wordbooks": [
      "ja",
      "en"
    ]
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)

# `geo.batch`

`points` に `geo.lookup` と同じ座標の配列を指定する。各点の `place` を入力順に途中結果で返す。最終応答は `count` と `wordbook`。範囲外の点も1件に数える。空配列は受け付けない。1要求の上限は `sys.info` の `lookups` で通知する。現行実装は最大16点。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `points` | 検索点の配列。各点は `lat`・`lon` を指定。入力順に処理する |
| `lat` | 緯度。度の1千万倍の整数。−900000000〜900000000 |
| `lon` | 経度。度の1千万倍の整数。−1800000000〜1800000000 |

## 途中結果の項目

| 項目 | 意味・単位 |
| --- | --- |
| `index` | 入力配列内の点の番号。0始まり |
| `place` | 検索した点の[地名情報](../controller-api.md#地名-place)。地図参照と辞書名は項目ごとには返さない |

## 最終応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `count` | 処理した点数 |
| `wordbook` | 使用した辞書の識別名 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "geo.batch",
  "params": {
    "points": [
      {
        "lat": 356800000,
        "lon": 1400200000
      },
      {
        "lat": 356810000,
        "lon": 1400200000
      }
    ]
  }
}
```

**途中結果**

```json
{
  "id": 1,
  "params": {
    "index": 0,
    "place": {
      "status": "ok",
      "sequence": null,
      "names": [
        "千葉県",
        "習志野市"
      ],
      "lines": [
        "千葉県",
        "習志野市"
      ],
      "code": 183
    }
  }
}
```

**途中結果**

```json
{
  "id": 1,
  "params": {
    "index": 1,
    "place": {
      "status": "ok",
      "sequence": null,
      "names": [
        "千葉県",
        "習志野市"
      ],
      "lines": [
        "千葉県",
        "習志野市"
      ],
      "code": 183
    }
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "count": 2,
    "wordbook": "ja"
  }
}
```

## 主なエラー

利用可能な別のデータセットや辞書へ切り替わった場合は、残りを中止して `stale_state` を返す。SD抜去などで利用不能になった場合は `dataset_unavailable`。いずれの場合も、途中結果だけでは一括検索の成功としない。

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

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)
